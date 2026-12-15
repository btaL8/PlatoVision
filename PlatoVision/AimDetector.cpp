#include "AimDetector.h"
#include "FastHough.h"
#include "TableGeometry.h"
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <future>

namespace
{
    // OpenCV's 8-bit HSV saturation, from the largest and smallest channel:
    // round(255 * (max - min) / max) in its 12-bit fixed point.
    int hsvSaturation(int high, int low)
    {
        constexpr int shift = 12;
        const int divisor = high ? cv::saturate_cast<int>((255 << shift) / (1.0 * high)) : 0;
        return ((high - low) * divisor + (1 << (shift - 1))) >> shift;
    }

    // For each largest channel, the smallest least channel that keeps the
    // saturation at most 65 (saturation falls as the least channel rises);
    // 256 where the color is too dark (value under 170) or nothing qualifies.
    const std::array<int, 256>& guideMinimums()
    {
        static const auto table = []
        {
            std::array<int, 256> t{};
            for (int high = 0; high < 256; ++high)
            {
                t[high] = 256;
                if (high < 170)
                    continue;
                for (int low = 0; low <= high; ++low)
                    if (hsvSaturation(high, low) <= 65)
                    {
                        t[high] = low;
                        break;
                    }
            }
            return t;
        }();
        return table;
    }

    bool woodColor(const cv::Vec3b& color)
    {
        return color[2] >= 130 && color[2] - color[1] >= 8 && color[2] - color[0] >= 18;
    }

    bool looksLikeCueShaft(
        const cv::Mat& bgr,
        const cv::Point2f& start,
        const cv::Point2f& direction,
        float length,
        float ballRadius)
    {
        // The shaft's pale edge can pass the HSV guide mask just before impact.
        // Check the surrounding pixels for continuous wood color along the line.
        const cv::Point2f across(-direction.y, direction.x);
        const float step = (std::max)(1.0f, 0.25f * ballRadius);
        const float sampleLength = (std::min)(length + 2.0f * ballRadius, 12.0f * ballRadius);
        float warmRun = 0.0f;

        for (float distance = 0.0f; distance < sampleLength; distance += step)
        {
            const cv::Point2f center = start + direction * distance;
            bool warm = false;
            for (int side = -2; side <= 2; ++side)
            {
                const cv::Point2f point = center + across * (0.5f * step * side);
                const int x = cvRound(point.x);
                const int y = cvRound(point.y);
                if (x < 0 || x >= bgr.cols || y < 0 || y >= bgr.rows)
                    continue;

                const auto& color = bgr.ptr<cv::Vec3b>(y)[x];
                if (woodColor(color))
                {
                    warm = true;
                    break;
                }
            }

            warmRun = warm ? warmRun + step : 0.0f;
            // Require a span longer than a ball, so a colored ball near the
            // end of a guide cannot be mistaken for a shaft on its own.
            if (warmRun >= 2.5f * ballRadius)
                return true;
        }

        return false;
    }

    int neutralLevel(const cv::Vec3b& color)
    {
        return (std::min)({color[0], color[1], color[2]});
    }

    bool sampleColor(const cv::Mat& bgr, const cv::Point2f& point, cv::Vec3b& color)
    {
        const int x = cvRound(point.x);
        const int y = cvRound(point.y);
        if (x < 0 || x >= bgr.cols || y < 0 || y >= bgr.rows)
            return false;

        color = bgr.ptr<cv::Vec3b>(y)[x];
        return true;
    }

    // `aimHint`, when given, limits the look to 6 degrees either side of the
    // line behind the ball along it, in half-degree steps.
    DetectedAim aimFromRailSideShaft(const cv::Mat& frame, cv::Point2f center, float radius,
        std::optional<cv::Point2f> aimHint = std::nullopt)
    {
        // The native guide can be shorter than a ball diameter at a cushion.
        // Look behind the ball, including outside the felt, for a narrow shaft.
        // While the shot is charged the stick draws back until its tip is
        // about 14 radii from the ball, so look up to 28 radii out.
        const int reach = cvCeil(29.0f * radius);
        const cv::Rect window = cv::Rect(cvRound(center.x) - reach, cvRound(center.y) - reach,
            2 * reach + 1, 2 * reach + 1) & cv::Rect({}, frame.size());
        if (window.empty())
            return {};
        cv::Mat bgr = frame(window);
        if (bgr.channels() == 4)
            cv::cvtColor(frame(window), bgr, cv::COLOR_BGRA2BGR);
        const auto local = center - cv::Point2f(window.tl());
        auto woodAt = [&](cv::Point2f p)
        {
            cv::Vec3b color;
            return sampleColor(bgr, p, color) && woodColor(color);
        };

        std::vector<cv::Point2f> best, run;
        const double hinted = aimHint ? std::atan2(-aimHint->y, -aimHint->x) : 0.0;
        const int looks = aimHint ? 25 : 360;
        for (int look = 0; look < looks; ++look)
        {
            const double a = aimHint ? hinted + (look - 12) * 0.5 * CV_PI / 180.0 : look * CV_PI / 180.0;
            const cv::Point2f back(static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a)));
            const cv::Point2f across(-back.y, back.x);
            run.clear();
            for (float d = 1.25f; d <= 28.0f; d += 0.5f)
            {
                const auto p = local + back * (d * radius);
                // Both shoulders must be clear. A wide wooden rail fails this test.
                if (!woodAt(p) || woodAt(p + across * (0.70f * radius)) ||
                    woodAt(p - across * (0.70f * radius)))
                    run.clear();
                else
                {
                    float lo = 0.0f, hi = 0.0f;
                    while (lo > -0.6f && woodAt(p + across * ((lo - 0.1f) * radius))) lo -= 0.1f;
                    while (hi < 0.6f && woodAt(p + across * ((hi + 0.1f) * radius))) hi += 0.1f;
                    run.push_back(p + across * ((lo + hi) * 0.5f * radius));
                    if (run.size() >= 9 && run.size() > best.size() &&
                        cv::norm(run.front() - local) <= 16.0f * radius)
                        best = run;
                }
            }
        }
        if (best.empty())
            return {};
        cv::Vec4f fit;
        cv::fitLine(best, fit, cv::DIST_HUBER, 0, 0.01, 0.001);
        cv::Point2f axis(fit[0], fit[1]);
        const cv::Point2f towardBall = local - cv::Point2f(fit[2], fit[3]);
        if (std::abs(towardBall.cross(axis)) > 0.45f * radius)
            return {};
        if (towardBall.dot(axis) < 0.0f)
            axis *= -1.0f;
        return {center, center + axis * radius, axis,
            static_cast<float>(std::atan2(axis.y, axis.x) * 180.0 / CV_PI), 0.65f, true};
    }

    // The game's ghost ring marks where the cue ball's center meets the first
    // rail or ball: a white band 0.77-0.97 drawn radii from its center (15.7-
    // 19.7 px on a 20.4 px ball in the recorded games). Aimed into a near
    // cushion it touches or covers the cue ball and leaves no room for a
    // guide, so the direction from the ball to the ring's center is the aim.
    // `white` is the guide color mask with the cue ball's disc cleared.
    DetectedAim aimFromGhostRing(const cv::Mat& white, cv::Point2f center, float radius)
    {
        // A guide of 3 radii, enough for the guide search, fits between the
        // ball and a ring more than about 5 radii out; nearer rings are kept.
        const float farthest = 5.5f * radius;
        const int reach = cvCeil(farthest + 1.1f * radius);
        const cv::Rect window = cv::Rect(cvRound(center.x) - reach, cvRound(center.y) - reach,
            2 * reach + 1, 2 * reach + 1) & cv::Rect({}, white.size());
        if (window.empty())
            return {};
        cv::Mat local = white(window).clone();
        const cv::Point2f ball = center - cv::Point2f(window.tl());
        cv::circle(local, cv::Point(cvRound(ball.x), cvRound(ball.y)), cvRound(1.05f * radius), cv::Scalar(0), cv::FILLED);
        const float bandArea = static_cast<float>(CV_PI) * (0.97f * 0.97f - 0.77f * 0.77f) * radius * radius;
        // Most frames that reach here show no ring at all.
        if (cv::countNonZero(local) < 0.3f * bandArea)
            return {};
        cv::Mat labels, stats, centroids;
        const int count = cv::connectedComponentsWithStats(local, labels, stats, centroids, 8, CV_32S);

        int bestArea = 0;
        cv::Point2f bestCenter;
        std::vector<cv::Point2f> pixels;
        for (int i = 1; i < count; ++i)
        {
            const int area = stats.at<int>(i, cv::CC_STAT_AREA);
            const int left = stats.at<int>(i, cv::CC_STAT_LEFT), top = stats.at<int>(i, cv::CC_STAT_TOP);
            const int width = stats.at<int>(i, cv::CC_STAT_WIDTH), height = stats.at<int>(i, cv::CC_STAT_HEIGHT);
            if (area < 0.3f * bandArea || area > 1.6f * bandArea || area <= bestArea ||
                width > 2.2f * radius || height > 2.2f * radius)
                continue;

            // A circle through the band's pixels, about the box's center so
            // the sums stay small.
            const cv::Point2f origin(left + 0.5f * width, top + 0.5f * height);
            pixels.clear();
            cv::Mat rows(area, 3, CV_64F), sums(area, 1, CV_64F);
            for (int y = top; y < top + height; ++y)
            {
                const int* label = labels.ptr<int>(y);
                for (int x = left; x < left + width; ++x)
                {
                    if (label[x] != i)
                        continue;
                    const cv::Point2f p = cv::Point2f(static_cast<float>(x), static_cast<float>(y)) - origin;
                    const int k = static_cast<int>(pixels.size());
                    rows.at<double>(k, 0) = 2.0 * p.x;
                    rows.at<double>(k, 1) = 2.0 * p.y;
                    rows.at<double>(k, 2) = 1.0;
                    sums.at<double>(k, 0) = p.x * p.x + p.y * p.y;
                    pixels.push_back(p);
                }
            }
            cv::Mat fit;
            if (!cv::solve(rows, sums, fit, cv::DECOMP_SVD))
                continue;
            const cv::Point2f fitted(static_cast<float>(fit.at<double>(0)), static_cast<float>(fit.at<double>(1)));
            const double squared = fit.at<double>(2) + fitted.dot(fitted);
            if (!(squared > 0.0))
                continue;
            const float ringRadius = static_cast<float>(std::sqrt(squared));
            if (ringRadius < 0.72f * radius || ringRadius > 1.0f * radius)
                continue;

            // A thin band that goes at least partly around: not a ball, a
            // highlight or a pocket's rim.
            int onBand = 0;
            std::array<int, 16> sectors{};
            for (const auto& p : pixels)
            {
                const auto offset = p - fitted;
                const float distance = static_cast<float>(cv::norm(offset));
                onBand += distance >= 0.65f * radius && distance <= 1.1f * radius;
                const double angle = std::atan2(offset.y, offset.x) + CV_PI;
                ++sectors[(std::min)(15, static_cast<int>(angle / (2.0 * CV_PI) * 16.0))];
            }
            const auto covered = std::count_if(sectors.begin(), sectors.end(), [](int n) { return n >= 2; });
            if (onBand < 0.95f * pixels.size() || covered < 7)
                continue;

            const cv::Point2f ring = fitted + origin;
            const float distance = static_cast<float>(cv::norm(ring - ball));
            if (distance < 0.4f * radius || distance > farthest)
                continue;

            // Hollow: felt, or the cleared ball, inside the band.
            const float hollow = 0.5f * radius;
            int inside = 0, filled = 0;
            const cv::Rect core = cv::Rect(cvFloor(ring.x - hollow), cvFloor(ring.y - hollow),
                cvCeil(2.0f * hollow) + 2, cvCeil(2.0f * hollow) + 2) & cv::Rect({}, local.size());
            for (int y = core.y; y < core.y + core.height; ++y)
                for (int x = core.x; x < core.x + core.width; ++x)
                {
                    const cv::Point2f p(static_cast<float>(x) - ring.x, static_cast<float>(y) - ring.y);
                    if (p.dot(p) > hollow * hollow)
                        continue;
                    ++inside;
                    filled += local.at<uchar>(y, x) != 0;
                }
            if (inside == 0 || filled > 0.05f * inside)
                continue;

            bestArea = area;
            bestCenter = ring;
        }
        if (bestArea == 0)
            return {};
        const cv::Point2f toRing = bestCenter - ball;
        const cv::Point2f direction = toRing * (1.0f / static_cast<float>(cv::norm(toRing)));
        return {center, center + toRing, direction,
            static_cast<float>(std::atan2(direction.y, direction.x) * 180.0 / CV_PI), 0.6f, true};
    }

    bool isGreenFelt(const cv::Vec3b& color)
    {
        return color[1] - color[2] >= 25 && color[1] - color[0] >= 25;
    }

    bool hasFeltContrast(
        const cv::Mat& bgr,
        const cv::Point2f& start,
        const cv::Point2f& direction,
        float length,
        float radius)
    {
        const cv::Point2f across(-direction.y, direction.x);
        const float step = (std::max)(1.0f, 0.25f * radius);
        const float shoulder = (std::max)(3.0f, 0.625f * radius);
        int tested = 0;
        int supported = 0;

        for (float distance = step; distance < length - step; distance += step)
        {
            ++tested;
            const cv::Point2f center = start + direction * distance;
            cv::Vec3b left, right;
            if (!sampleColor(bgr, center - across * shoulder, left) ||
                !sampleColor(bgr, center + across * shoulder, right) ||
                !isGreenFelt(left) || !isGreenFelt(right))
                continue;

            // The guide may be antialiased and the Hough segment can lie on its edge.
            cv::Vec3b peak{};
            for (int i = -2; i <= 2; ++i)
            {
                cv::Vec3b color;
                if (sampleColor(bgr, center + across * (i * 0.5f * step), color) &&
                    neutralLevel(color) > neutralLevel(peak))
                    peak = color;
            }

            const int background = (std::max)(neutralLevel(left), neutralLevel(right));
            if (neutralLevel(peak) >= background + 10 &&
                peak[1] - peak[2] >= 10 && peak[2] - peak[0] <= 22)
                ++supported;
        }

        return tested > 0 && supported >= 0.70f * tested;
    }

    // The game's guide runs only ahead of the cue ball. While the ball is
    // placed (ball in hand) it draws a line through the ball across the table
    // (قيم-0042, 324 s), which read as a guide flipping between 0 and 180
    // degrees. Its line, through `linePoint`, passed 0.19 radii from the
    // ball's center. A line found 1.3-6 radii behind the ball on at least 60%
    // of the samples is that line, not an aim.
    bool continuesBehindBall(const cv::Mat& bgr, const cv::Mat& mask, const cv::Point2f& center,
        const cv::Point2f& linePoint, const cv::Point2f& direction, float radius)
    {
        const cv::Point2f across(-direction.y, direction.x);
        const cv::Point2f abreast = linePoint - direction * (linePoint - center).dot(direction);
        // The table's line is 3 px wide: 0.3 radii to either side of it is
        // the felt a radius out. The see-through stick behind the ball on the
        // opponent's turn (قيم-0040, 318.8 s) is a band 10-12 px wide with a
        // dark edge, so it is not the line.
        const auto hairline = [&](const cv::Point2f& p)
        {
            for (const float side : {-1.0f, 1.0f})
            {
                const cv::Point inner = p + across * (side * 0.3f * radius), outer = p + across * (side * radius);
                if (inner.x < 0 || inner.y < 0 || inner.x >= bgr.cols || inner.y >= bgr.rows ||
                    outer.x < 0 || outer.y < 0 || outer.x >= bgr.cols || outer.y >= bgr.rows)
                    return false;
                const auto& a = bgr.at<cv::Vec3b>(inner);
                const auto& b = bgr.at<cv::Vec3b>(outer);
                if (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2]) >= 45)
                    return false;
            }
            return true;
        };
        int tested = 0, marked = 0;
        for (float distance = 1.3f * radius; distance <= 6.0f * radius; distance += 1.0f)
        {
            const cv::Point2f base = abreast - direction * distance;
            bool found = false, inside = false;
            for (const float side : {-1.5f, -0.75f, 0.0f, 0.75f, 1.5f})
            {
                const cv::Point2f p = base + across * side;
                const int x = cvRound(p.x), y = cvRound(p.y);
                if (x < 0 || y < 0 || x >= mask.cols || y >= mask.rows)
                    continue;
                inside = true;
                if (mask.ptr<uchar>(y)[x] != 0 && hairline(p))
                {
                    found = true;
                    break;
                }
            }
            if (!inside)
                continue;
            ++tested;
            marked += found ? 1 : 0;
        }
        return tested >= 10 && marked >= 0.6f * tested;
    }

    cv::Mat faintGuideMask(const cv::Mat& bgr, float radius, const std::atomic<bool>* stop = nullptr)
    {
        cv::Mat neutral(bgr.size(), CV_8UC1);
        if (stop && stop->load())
            return neutral;
        for (int y = 0; y < bgr.rows; ++y)
        {
            const auto* colors = bgr.ptr<cv::Vec3b>(y);
            auto* row = neutral.ptr<uchar>(y);
            for (int x = 0; x < bgr.cols; ++x)
                row[x] = static_cast<uchar>(neutralLevel(colors[x]));
        }

        // Remove the felt's slowly varying brightness and retain thin bright details.
        const int kernelSize = (std::max)(3, 2 * cvRound(radius * 0.25f) + 1);
        const auto kernel = cv::getStructuringElement(cv::MORPH_RECT, {kernelSize, kernelSize});
        cv::Mat contrast;
        cv::morphologyEx(neutral, contrast, cv::MORPH_TOPHAT, kernel);

        for (int y = 0; y < bgr.rows; ++y)
        {
            const auto* colors = bgr.ptr<cv::Vec3b>(y);
            auto* row = contrast.ptr<uchar>(y);
            for (int x = 0; x < bgr.cols; ++x)
            {
                const auto& pixel = colors[x];
                const int blue = pixel[0], green = pixel[1], red = pixel[2];
                const bool tintedByFelt = blue >= 45 && green - red >= 12 && green - blue <= 110;
                row[x] = row[x] >= 24 && tintedByFelt ? 255 : 0;
            }
        }

        return contrast;
    }

    DetectedAim detectGuide(
        const cv::Mat& bgr,
        cv::Mat& mask,
        const cv::Point2f& localCenter,
        float ballRadius,
        bool faint,
        const std::atomic<bool>* stop = nullptr)
    {
        DetectedAim result{};
        const float minimumLength = ballRadius * (faint ? 4.0f : 3.0f);
        const float maximumGap = ballRadius * (faint ? 1.5f : 2.0f);
        const float maximumAlignmentError = ballRadius * (faint ? 0.45f : 0.65f);
        const float maximumStartDistance = ballRadius * (faint ? 3.0f : 4.0f);
        cv::circle(mask, localCenter, cvRound(ballRadius * 1.15f), cv::Scalar(0), -1);

        std::vector<cv::Vec4i> lines;
        fastHoughLinesP(mask, lines, 1, CV_PI / 720.0, 12, minimumLength, maximumGap, stop);
        if (stop && stop->load())
            return result;

        float bestScore = 0.55f;
        cv::Point2f bestA, bestB;

        for (const auto& line : lines)
        {
            cv::Point2f a(static_cast<float>(line[0]), static_cast<float>(line[1]));
            cv::Point2f b(static_cast<float>(line[2]), static_cast<float>(line[3]));
            float startDistance = static_cast<float>(cv::norm(a - localCenter));
            const float endDistance = static_cast<float>(cv::norm(b - localCenter));
            if (startDistance > endDistance)
            {
                std::swap(a, b);
                startDistance = endDistance;
            }

            cv::Point2f direction = b - a;
            const float length = static_cast<float>(cv::norm(direction));
            if (length < minimumLength || startDistance > maximumStartDistance)
                continue;

            direction *= 1.0f / length;
            const cv::Point2f delta = a - localCenter;
            const float error = std::abs(delta.x * direction.y - delta.y * direction.x);
            if (error > maximumAlignmentError || delta.dot(direction) <= 0.0f)
                continue;

            // Use the same confidence scale for both passes.
            const float alignment = 1.0f - error / (0.65f * ballRadius);
            const float proximity = 1.0f - startDistance / (4.0f * ballRadius);
            const float lengthScore = (std::min)(1.0f, length / (15.0f * ballRadius));
            const float score = alignment * 0.50f + proximity * 0.25f + lengthScore * 0.25f;
            if (score <= bestScore ||
                (faint && !hasFeltContrast(bgr, a, direction, length, ballRadius)) ||
                looksLikeCueShaft(bgr, a, direction, length, ballRadius) ||
                continuesBehindBall(bgr, mask, localCenter, a, direction, ballRadius))
                continue;

            bestScore = score;
            bestA = a;
            bestB = b;
            result.start = localCenter;
            result.direction = direction;
            result.confidence = score;
            result.valid = true;
        }

        if (!result.valid)
            return result;

        // Refine the initial Hough direction.

        cv::Point2f a = bestA;
        cv::Point2f b = bestB;

        cv::Point2f direction = result.direction;

        float length = static_cast<float>(
            cv::norm(b - a)
            );

        float stripWidth = (std::max)(
            2.0f,
            ballRadius * 0.18f
            );

        int padding = cvRound(stripWidth) + 2;

        int left = cvFloor(
            (std::min)(a.x, b.x)
        ) - padding;

        int top = cvFloor(
            (std::min)(a.y, b.y)
        ) - padding;

        int right = cvCeil(
            (std::max)(a.x, b.x)
        ) + padding;

        int bottom = cvCeil(
            (std::max)(a.y, b.y)
        ) + padding;

        cv::Rect searchRect(
            left,
            top,
            right - left + 1,
            bottom - top + 1
        );

        searchRect &= cv::Rect(
            0, 0, mask.cols, mask.rows
        );

        std::vector<cv::Point2f> support;

        for (int y = searchRect.y;
            y < searchRect.y + searchRect.height;
            ++y)
        {
            const uchar* row = mask.ptr<uchar>(y);

            for (int x = searchRect.x;
                x < searchRect.x + searchRect.width;
                ++x)
            {
                if (row[x] == 0)
                    continue;

                cv::Point2f p(
                    static_cast<float>(x),
                    static_cast<float>(y)
                );

                cv::Point2f delta = p - a;

                float along = delta.dot(direction);

                if (along < length * 0.08f ||
                    along > length * 0.92f)
                    continue;

                float perpendicular = std::abs(
                    delta.x * direction.y -
                    delta.y * direction.x
                );

                if (perpendicular > stripWidth)
                    continue;

                support.push_back(p);
            }
        }

        if (support.size() >= 12)
        {
            cv::Vec4f fitted;

            cv::fitLine(
                support,
                fitted,
                cv::DIST_HUBER,
                0,
                0.01,
                0.001
            );

            cv::Point2f refined(
                fitted[0],
                fitted[1]
            );

            float magnitude = static_cast<float>(
                cv::norm(refined)
                );

            if (std::isfinite(magnitude) &&
                magnitude > 0.0001f)
            {
                refined *= 1.0f / magnitude;

                if (refined.dot(direction) < 0.0f)
                    refined *= -1.0f;

                cv::Point2f fitCenter(
                    fitted[2],
                    fitted[3]
                );

                cv::Point2f offset =
                    localCenter - fitCenter;

                float centerError = std::abs(
                    offset.x * refined.y -
                    offset.y * refined.x
                );

                float agreement =
                    refined.dot(direction);

                float minAgreement =
                    static_cast<float>(
                        std::cos(3.0 * CV_PI / 180.0)
                        );

                if (agreement >= minAgreement &&
                    centerError <= ballRadius * 0.65f)
                {
                    result.direction = refined;

                    // On a long, bright guide use its intensity distribution
                    // to reduce binary-mask pixel quantization.
                    if (!faint && length >= 6.0f * ballRadius)
                    {
                        const cv::Point2f across(-refined.y, refined.x);
                        double sw = 0.0, su = 0.0, sv = 0.0, suu = 0.0, suv = 0.0;
                        for (const auto& p : support)
                        {
                            const auto delta = p - fitCenter;
                            const double u = delta.dot(refined), v = delta.dot(across);
                            const auto& color = bgr.ptr<cv::Vec3b>(cvRound(p.y))[cvRound(p.x)];
                            const double weight = (std::max)(0, neutralLevel(color) - 165);
                            sw += weight;
                            su += weight * u;
                            sv += weight * v;
                            suu += weight * u * u;
                            suv += weight * u * v;
                        }
                        const double spread = sw * suu - su * su;
                        if (spread > 0.0)
                        {
                            const double slope = (sw * suv - su * sv) / spread;
                            constexpr double maximumSubpixelSlope = 0.00139626; // tan(0.08 degrees)
                            if (std::abs(slope) <= maximumSubpixelSlope)
                                result.direction = (refined + across * static_cast<float>(slope)) *
                                    static_cast<float>(1.0 / std::sqrt(1.0 + slope * slope));
                        }
                    }
                }
            }
        }

        // Draw the same ray that the physics engine receives.
        const float endDistance = (bestB - localCenter).dot(result.direction);
        result.end = localCenter + result.direction * endDistance;
        result.angle = static_cast<float>(
            std::atan2(result.direction.y, result.direction.x) * 180.0 / CV_PI);
        return result;
    }

    void translateAim(DetectedAim& aim, const cv::Point2f& offset)
    {
        if (aim.valid)
        {
            aim.start += offset;
            aim.end += offset;
        }
    }
}

namespace
{
    // Green excess over red and blue: high on felt, low on the stick, the
    // rails and the balls. Bilinear, so stick edges are found to a fraction
    // of a pixel.
    float feltness(const cv::Mat& bgr, cv::Point2f p)
    {
        const int x0 = cvFloor(p.x), y0 = cvFloor(p.y);
        if (x0 < 0 || y0 < 0 || x0 + 1 >= bgr.cols || y0 + 1 >= bgr.rows)
            return -255.0f;
        const float fx = p.x - x0, fy = p.y - y0;
        auto at = [&](int x, int y)
        {
            const auto& c = bgr.ptr<cv::Vec3b>(y)[x];
            return static_cast<float>(c[1]) - static_cast<float>((std::max)(c[0], c[2]));
        };
        return (at(x0, y0) * (1 - fx) + at(x0 + 1, y0) * fx) * (1 - fy) +
            (at(x0, y0 + 1) * (1 - fx) + at(x0 + 1, y0 + 1) * fx) * fy;
    }
}

CueStickAxis AimDetector::measureCueStick(const cv::Mat& bgr, cv::Point2f center, float radius,
    cv::Point2f direction, float minSpan)
{
    CueStickAxis result;
    const float length = static_cast<float>(cv::norm(direction));
    if (bgr.empty() || bgr.type() != CV_8UC3 || radius <= 0.0f || !(length > 0.0f))
        return result;
    direction *= 1.0f / length;
    const cv::Point2f back = -direction;
    const cv::Point2f across(-back.y, back.x);

    // Felt above this, stick below it. Edges are placed where the profile
    // crosses the midpoint.
    constexpr float feltLevel = 25.0f, stickLevel = 8.0f, edgeLevel = 16.5f;
    const float step = 0.5f;
    const float reach = 2.2f * radius;
    std::vector<cv::Point2f> midpoints;
    float offset = 0.0f;            // tracked axis offset across the search line
    float misses = 0.0f;
    std::vector<float> profile;
    for (float d = 1.6f * radius; d <= 90.0f * radius; d += 0.5f * radius)
    {
        const cv::Point2f base = center + back * d;
        const int count = static_cast<int>(2.0f * reach / step) + 1;
        profile.resize(count);
        for (int i = 0; i < count; ++i)
            profile[i] = feltness(bgr, base + across * (-reach + i * step));

        // The stick run nearest the tracked offset, with felt on both sides.
        const int middle = cvRound((offset + reach) / step);
        int bestLeft = -1, bestRight = -1;
        float bestDistance = 1e9f;
        for (int i = 0; i < count; )
        {
            if (profile[i] >= stickLevel)
            {
                ++i;
                continue;
            }
            int j = i;
            while (j + 1 < count && profile[j + 1] < feltLevel)
                ++j;
            int left = i;
            while (left > 0 && profile[left - 1] < feltLevel)
                --left;
            const bool bounded = left > 0 && j + 1 < count &&
                profile[left - 1] >= feltLevel && profile[j + 1] >= feltLevel;
            const float distance = std::abs(0.5f * (left + j) - middle) * step;
            if (bounded && distance < bestDistance)
            {
                bestDistance = distance;
                bestLeft = left;
                bestRight = j;
            }
            i = j + 1;
        }

        bool found = false;
        if (bestLeft > 0 && bestDistance <= 0.8f * radius)
        {
            // Sub-pixel edges from the midpoint crossings.
            auto crossing = [&](int felt, int stick)
            {
                const float a = profile[felt], b = profile[stick];
                const float t = a != b ? (a - edgeLevel) / (a - b) : 0.5f;
                return (felt + std::clamp(t, 0.0f, 1.0f) * (stick - felt)) * step - reach;
            };
            const float leftEdge = crossing(bestLeft - 1, bestLeft);
            const float rightEdge = crossing(bestRight + 1, bestRight);
            const float width = rightEdge - leftEdge;
            if (width >= 0.45f * radius && width <= 1.6f * radius)
            {
                offset = 0.5f * (leftEdge + rightEdge);
                midpoints.push_back(base + across * offset);
                found = true;
            }
        }
        if (found)
            misses = 0.0f;
        else if (!midpoints.empty() && (misses += 0.5f) > 8.0f)
            break;
    }
    if (midpoints.size() < 10)
        return result;

    // Fit, drop points off the axis (a ball or a highlight), fit again.
    cv::Vec4f fit;
    cv::fitLine(midpoints, fit, cv::DIST_L2, 0, 0.01, 0.01);
    for (int pass = 0; pass < 2; ++pass)
    {
        const cv::Point2f axis(fit[0], fit[1]), point(fit[2], fit[3]);
        std::vector<cv::Point2f> kept;
        for (const auto& p : midpoints)
            if (std::abs((p - point).cross(axis)) <= 0.15f * radius)
                kept.push_back(p);
        if (kept.size() < 10)
            return result;
        cv::fitLine(kept, fit, cv::DIST_L2, 0, 0.01, 0.01);
        if (pass == 1)
            midpoints = std::move(kept);
    }

    cv::Point2f axis(fit[0], fit[1]);
    const cv::Point2f point(fit[2], fit[3]);
    if (axis.dot(direction) < 0.0f)
        axis = -axis;
    float lo = 1e9f, hi = -1e9f;
    double squares = 0.0;
    for (const auto& p : midpoints)
    {
        const float along = (p - point).dot(axis);
        lo = (std::min)(lo, along);
        hi = (std::max)(hi, along);
        const float off = static_cast<float>((p - point).cross(axis));
        squares += off * off;
    }
    result.direction = axis;
    result.point = point;
    result.span = hi - lo;
    result.nearest = 1e9f;
    for (const auto& p : midpoints)
    {
        const float behind = (center - p).dot(axis);
        result.nearest = (std::min)(result.nearest, behind);
        result.farthest = (std::max)(result.farthest, behind);
    }
    result.samples = static_cast<int>(midpoints.size());
    result.residual = static_cast<float>(std::sqrt(squares / midpoints.size()));
    result.centerOffset = static_cast<float>(std::abs((center - point).cross(axis)));
    result.valid = result.span >= minSpan * radius && result.residual <= 0.12f * radius &&
        result.centerOffset <= 0.6f * radius && axis.dot(direction) >= std::cos(3.0 * CV_PI / 180.0);
    return result;
}

bool AimDetector::isStickArtifact(const cv::Mat& bgr, const CueStickAxis& stick,
    cv::Point2f cueCenter, cv::Point2f ballCenter, float radius, const cv::Rect2f& contactBounds)
{
    if (bgr.empty() || bgr.type() != CV_8UC3 || radius <= 0.0f ||
        !stick.covers(cueCenter, ballCenter, 0.9f * radius, 1.5f * radius))
        return false;
    // Where the stick crosses the rail: no ball center can sit in the cushion.
    const float outside = (std::max)({contactBounds.x - ballCenter.x,
        ballCenter.x - (contactBounds.x + contactBounds.width),
        contactBounds.y - ballCenter.y, ballCenter.y - (contactBounds.y + contactBounds.height)});
    if (!contactBounds.empty() && outside > 0.4f * radius)
        return true;
    // The stick leaves the felt where it crosses the cushion nose, just inside
    // the contact lines; the edge of the felt and the rail there read as a
    // circle on the stick 1.5-2.5 radii before its measured end (161 of 167 kept
    // on-stick balls in a recorded game).
    const float behind = (cueCenter - ballCenter).dot(stick.direction);
    if (!contactBounds.empty() && outside > -radius && behind >= stick.farthest - 2.5f * radius)
        return true;
    // Felt within 0.8 radii of the center, matching the felt further out,
    // cannot be inside a ball of this size. A green ball is darker than
    // the felt around it, so the color match keeps it.
    const cv::Point2f across(-stick.direction.y, stick.direction.x);
    auto color = [&](cv::Point2f p)
    {
        const int x = cvRound(p.x), y = cvRound(p.y);
        return x < 0 || y < 0 || x >= bgr.cols || y >= bgr.rows
            ? cv::Vec3i(-999, -999, -999) : cv::Vec3i(bgr.at<cv::Vec3b>(y, x));
    };
    // Six points 0.78 radii from the center, three on each side of the stick,
    // so a table line or the stick's own edge under one does not decide.
    for (const float side : {-1.0f, 1.0f})
        for (const float along : {-0.35f, 0.0f, 0.35f})
        {
            const cv::Point2f base = ballCenter + stick.direction * (along * radius);
            const cv::Point2f near = base + across * (side * 0.7f * radius);
            const cv::Point2f far = base + across * (side * 2.0f * radius);
            if (feltness(bgr, near) < 25.0f || feltness(bgr, far) < 25.0f)
                continue;
            const auto difference = color(near) - color(far);
            if (std::abs(difference[0]) + std::abs(difference[1]) + std::abs(difference[2]) < 60)
                return true;
        }
    return false;
}

bool AimDetector::isCueEdgeArtifact(const cv::Mat& bgr, cv::Point2f cueCenter, cv::Point2f ballCenter, float radius)
{
    if (bgr.empty() || bgr.type() != CV_8UC3 || radius <= 0.0f)
        return false;
    const cv::Point2f offset = ballCenter - cueCenter;
    const float distance = static_cast<float>(cv::norm(offset));
    if (distance >= 2.0f * radius || distance < 0.3f * radius)
        return false;
    const cv::Point2f out = offset * (1.0f / distance);
    auto color = [&](cv::Point2f p)
    {
        const int x = cvRound(p.x), y = cvRound(p.y);
        return cv::Vec3i(bgr.at<cv::Vec3b>(y, x));
    };
    // Points 0.45 and 0.75 radii from the center, away from the cue ball and
    // up to 60 degrees either side, each against the felt 2.2 radii out the
    // same way, beyond a real ball read up to 0.4 radii too near.
    int tested = 0, felt = 0;
    for (const float degrees : {-60.0f, -30.0f, 0.0f, 30.0f, 60.0f})
    {
        const float a = degrees * static_cast<float>(CV_PI / 180.0);
        const cv::Point2f way(out.x * std::cos(a) - out.y * std::sin(a), out.x * std::sin(a) + out.y * std::cos(a));
        const cv::Point2f reference = ballCenter + way * (2.2f * radius);
        for (const float reach : {0.45f, 0.75f})
        {
            const cv::Point2f p = ballCenter + way * (reach * radius);
            if (cv::norm(p - cueCenter) < 1.1f * radius)
                continue;
            const float here = feltness(bgr, p), there = feltness(bgr, reference);
            if (here <= -255.0f || there <= -255.0f)
                continue;
            ++tested;
            if (here < 25.0f || there < 25.0f)
                continue;
            const auto difference = color(p) - color(reference);
            felt += std::abs(difference[0]) + std::abs(difference[1]) + std::abs(difference[2]) < 60 ? 1 : 0;
        }
    }
    return tested >= 4 && 10 * felt >= 6 * tested;
}

void AimDetector::guideColorMask(const cv::Mat& bgr, cv::Mat& mask)
{
    CV_Assert(bgr.type() == CV_8UC3);
    mask.create(bgr.size(), CV_8UC1);
    const int* minimum = guideMinimums().data();
    cv::parallel_for_(cv::Range(0, bgr.rows), [&](const cv::Range& rows)
    {
        for (int y = rows.start; y < rows.end; ++y)
        {
            const uchar* pixel = bgr.ptr<uchar>(y);
            uchar* out = mask.ptr<uchar>(y);
            for (int x = 0; x < bgr.cols; ++x, pixel += 3)
            {
                const int b = pixel[0], g = pixel[1], r = pixel[2];
                const int bg = b > g ? b : g, high = bg > r ? bg : r;
                const int lg = b < g ? b : g, low = lg < r ? lg : r;
                out[x] = low >= minimum[high] ? 255 : 0;
            }
        }
    }, 4);
}

DetectedAim AimDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect,
    const cv::Point2f& cueBallCenter,
    float ballRadius,
    const std::atomic<bool>* stop)
{
    if (frame.empty() ||
        tableRect.empty() ||
        !std::isfinite(cueBallCenter.x) ||
        !std::isfinite(cueBallCenter.y) ||
        !std::isfinite(ballRadius) ||
        ballRadius <= 0.0f)
        return {};

    const cv::Rect roi = tableRect & cv::Rect(0, 0, frame.cols, frame.rows);
    if (roi.empty())
        return {};

    cv::Mat bgr;
    if (frame.type() == CV_8UC4)
        cv::cvtColor(frame(roi), bgr, cv::COLOR_BGRA2BGR);
    else if (frame.type() == CV_8UC3)
        bgr = frame(roi);
    else
        return {};

    cv::Mat mask;
    guideColorMask(bgr, mask);

    const cv::Point2f roiOffset(static_cast<float>(roi.x), static_cast<float>(roi.y));
    const cv::Point2f localCenter = cueBallCenter - roiOffset;
    // A short guide gives a noisy direction (0.8 degrees at the 90th percentile
    // under eight radii on recorded games); the stick behind the ball lies on
    // the same line within 0.03 degrees and is read to about 0.02. Weight the
    // two by the square of their measured lengths, so the stick decides on
    // short guides and a long guide keeps its say. A stick seen for only 6-12
    // radii (pulled back past the rail) is off the shot line by up to 0.4
    // degrees at the 90th percentile, so it is used only against a guide
    // shorter than 8 radii, which is worse.
    auto withCueStick = [&](DetectedAim aim)
    {
        if (!aim.valid || frame.type() != CV_8UC3)
            return aim;
        const float guideLength = static_cast<float>(cv::norm(aim.end - aim.start));
        const float minSpan = guideLength < 8.0f * ballRadius ? 6.0f : 12.0f;
        const auto stick = measureCueStick(frame, aim.start, ballRadius, aim.direction, minSpan);
        if (!stick.valid)
        {
            // A guide under 15 radii can be read several degrees off: on
            // قيم-0040 (333-340 s) a 5.6-radius guide to a ring at the rail
            // read -162.3 deg while the stick, 25 radii long, and the ring's
            // center lay at -166.7. Each look for the stick covers about 3
            // degrees, so it is looked for 5 degrees either side; a stick at
            // least 12 radii long found there sets the aim alone, as on the
            // ring.
            if (guideLength >= 15.0f * ballRadius)
                return aim;
            for (const float degrees : {-5.0f, 5.0f})
            {
                const float a = degrees * static_cast<float>(CV_PI / 180.0);
                const cv::Point2f hint(aim.direction.x * std::cos(a) - aim.direction.y * std::sin(a),
                    aim.direction.x * std::sin(a) + aim.direction.y * std::cos(a));
                const auto turned = measureCueStick(frame, aim.start, ballRadius, hint, 12.0f);
                if (!turned.valid)
                    continue;
                aim.direction = turned.direction;
                aim.end = aim.start + turned.direction * guideLength;
                aim.angle = static_cast<float>(std::atan2(turned.direction.y, turned.direction.x) * 180.0 / CV_PI);
                aim.stick = turned;
                return aim;
            }
            // قيم-0041 (602-604 s): the stick behind a ball 3 radii from the
            // rail lay over the rail and the frame, not the felt, and the
            // 9-radius guide alone jumped 1-4 degrees. The rail-side shaft
            // search, limited to the guide's line, reads it there, to about
            // half a degree (0.26-0.79 off the launch on three strokes where
            // the guide was within 0.4), so it only overrules a guide more
            // than a degree away. A guide under 8 radii read 10-140 degrees
            // off the stick on قيم-0041 (908.7 s, 1851-1855 s), so the stick
            // is looked for all round it. Where the stick lies on felt it is
            // then measured along that line.
            const bool shortGuide = guideLength < 8.0f * ballRadius;
            const float drawnRadius = TableGeometry::drawnBallRadius(tableRect);
            const auto shaft = shortGuide ? aimFromRailSideShaft(frame, aim.start, drawnRadius)
                : aimFromRailSideShaft(frame, aim.start, drawnRadius, aim.direction);
            if (shaft.valid && shaft.direction.dot(aim.direction) < std::cos(1.0 * CV_PI / 180.0))
            {
                const auto measured = measureCueStick(frame, aim.start, ballRadius, shaft.direction,
                    shortGuide ? 6.0f : 12.0f);
                const cv::Point2f way = measured.valid ? measured.direction : shaft.direction;
                aim.direction = way;
                aim.end = aim.start + way * guideLength;
                aim.angle = static_cast<float>(std::atan2(way.y, way.x) * 180.0 / CV_PI);
                if (measured.valid)
                    aim.stick = measured;
            }
            return aim;
        }
        const float guideWeight = guideLength * guideLength;
        const float stickWeight = 4.0f * stick.span * stick.span;
        auto combined = aim.direction * guideWeight + stick.direction * stickWeight;
        const float norm = static_cast<float>(cv::norm(combined));
        if (!(norm > 0.0f))
            return aim;
        combined *= 1.0f / norm;
        aim.direction = combined;
        aim.end = aim.start + combined * guideLength;
        aim.angle = static_cast<float>(std::atan2(combined.y, combined.x) * 180.0 / CV_PI);
        aim.stick = stick;
        return aim;
    };

    // A rail highlight can mimic a faint guide when the ball is near the table edge.
    // Search only the interior of the felt in a window around the cue ball.
    const bool faintPossible = !(ballRadius * 4.0f >= (std::min)(bgr.cols, bgr.rows) ||
        localCenter.x < 0 || localCenter.x >= bgr.cols ||
        localCenter.y < 0 || localCenter.y >= bgr.rows);
    cv::Rect window;
    if (faintPossible)
    {
        const int margin = cvRound(1.75f * ballRadius);
        const int reach = cvRound(20.0f * ballRadius);
        const int x = cvRound(localCenter.x), y = cvRound(localCenter.y);
        const cv::Rect felt(margin, margin, bgr.cols - 2 * margin, bgr.rows - 2 * margin);
        window = felt & cv::Rect(x - reach, y - reach, 2 * reach + 1, 2 * reach + 1);
    }
    const cv::Point2f windowOffset(static_cast<float>(window.x), static_cast<float>(window.y));

    // The faint search is used only when the main one finds nothing, which
    // is often. It only reads the frame, so it starts alongside the main
    // search and is stopped as soon as the main search succeeds.
    std::atomic<bool> stopFaint{false};
    std::future<DetectedAim> faint;
    if (!window.empty())
        faint = std::async(std::launch::async, [&]
        {
            const cv::Mat feltPixels = bgr(window);
            auto faintMask = faintGuideMask(feltPixels, ballRadius, &stopFaint);
            if (stopFaint.load())
                return DetectedAim{};
            return detectGuide(feltPixels, faintMask, localCenter - windowOffset, ballRadius, true, &stopFaint);
        });

    auto result = detectGuide(bgr, mask, localCenter, ballRadius, false, stop);
    if (stop && stop->load())
    {
        stopFaint = true;
        return {};
    }
    if (result.valid)
    {
        stopFaint = true;
        if (faint.valid())
            faint.wait();
        translateAim(result, roiOffset);
        return withCueStick(result);
    }
    if (!faint.valid())
        return {};
    result = faint.get();
    if (result.valid)
    {
        translateAim(result, roiOffset + windowOffset);
        return withCueStick(result);
    }
    result = aimFromGhostRing(mask, localCenter, TableGeometry::drawnBallRadius(tableRect));
    if (result.valid)
    {
        translateAim(result, roiOffset);
        // The cue center is read from the ball's lit face, 2-4 px off the
        // drawn disc, which turns the short way to the ring by up to 6
        // degrees on recorded games. The stick is looked for at it and 5
        // degrees either side (each look covers about 3) and, when found,
        // sets the aim alone.
        if (frame.type() == CV_8UC3)
        {
            const float ringLength = static_cast<float>(cv::norm(result.end - result.start));
            for (const float degrees : {0.0f, -5.0f, 5.0f})
            {
                const float a = degrees * static_cast<float>(CV_PI / 180.0);
                const cv::Point2f hint(result.direction.x * std::cos(a) - result.direction.y * std::sin(a),
                    result.direction.x * std::sin(a) + result.direction.y * std::cos(a));
                const auto stick = measureCueStick(frame, result.start, ballRadius, hint, 6.0f);
                if (!stick.valid)
                    continue;
                result.direction = stick.direction;
                result.end = result.start + stick.direction * ringLength;
                result.angle = static_cast<float>(std::atan2(stick.direction.y, stick.direction.x) * 180.0 / CV_PI);
                result.stick = stick;
                break;
            }
        }
        if (result.stick.valid)
            return result;
    }
    // The stick's reach is counted in the radius the balls are drawn at: the
    // circle fit reads 17.2-22.3 px on a 20.4 px ball, and at full charge the
    // stick's wood starts 15.75 drawn radii out (MatchLogs قيم-0013). Its
    // line does not depend on the cue center, so it is kept over the ring's.
    // Away from the rails too: on قيم-0041 (1558-1563 s) the guide was too
    // short to read and the ring joined to its lines, and with the stick in
    // plain view in mid-table no line was drawn for five seconds. On felt the
    // stick is then measured along the line found.
    // Within 6 radii of a rail the shaft is kept over the ring, as before;
    // elsewhere a valid ring is only refined by a shaft within 10 degrees of
    // it, about the most the cue center turns the ring's direction.
    const float edgeDistance = (std::min)({localCenter.x, localCenter.y,
        bgr.cols - localCenter.x, bgr.rows - localCenter.y});
    auto shaft = aimFromRailSideShaft(frame, cueBallCenter, TableGeometry::drawnBallRadius(tableRect));
    if (shaft.valid && result.valid && edgeDistance > 6.0f * ballRadius &&
        shaft.direction.dot(result.direction) < std::cos(10.0 * CV_PI / 180.0))
        return result;
    if (shaft.valid)
    {
        if (frame.type() == CV_8UC3)
        {
            const auto measured = measureCueStick(frame, shaft.start, ballRadius, shaft.direction, 6.0f);
            if (measured.valid)
            {
                shaft.direction = measured.direction;
                shaft.end = shaft.start + measured.direction * ballRadius;
                shaft.angle = static_cast<float>(std::atan2(measured.direction.y, measured.direction.x) * 180.0 / CV_PI);
                shaft.stick = measured;
            }
        }
        return shaft;
    }
    return result;
}
