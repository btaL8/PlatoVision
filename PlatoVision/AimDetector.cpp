#include "AimDetector.h"
#include <algorithm>
#include <cmath>

namespace
{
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

    DetectedAim aimFromRailSideShaft(const cv::Mat& frame, cv::Point2f center, float radius)
    {
        // The native guide can be shorter than a ball diameter at a cushion.
        // Look behind the ball, including outside the felt, for a narrow shaft.
        const int reach = cvCeil(13.0f * radius);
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
        for (int deg = 0; deg < 360; deg += 2)
        {
            const double a = deg * CV_PI / 180.0;
            const cv::Point2f back(static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a)));
            const cv::Point2f across(-back.y, back.x);
            run.clear();
            for (float d = 1.25f; d <= 12.0f; d += 0.5f)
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
                        cv::norm(run.front() - local) <= 5.0f * radius)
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

    cv::Mat faintGuideMask(const cv::Mat& bgr, float radius)
    {
        cv::Mat neutral(bgr.size(), CV_8UC1);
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
        bool faint)
    {
        DetectedAim result{};
        const float minimumLength = ballRadius * (faint ? 4.0f : 3.0f);
        const float maximumGap = ballRadius * (faint ? 1.5f : 2.0f);
        const float maximumAlignmentError = ballRadius * (faint ? 0.45f : 0.65f);
        const float maximumStartDistance = ballRadius * (faint ? 3.0f : 4.0f);
        cv::circle(mask, localCenter, cvRound(ballRadius * 1.15f), cv::Scalar(0), -1);

        std::vector<cv::Vec4i> lines;
        cv::HoughLinesP(mask, lines, 1, CV_PI / 720.0, 12, minimumLength, maximumGap);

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
                looksLikeCueShaft(bgr, a, direction, length, ballRadius))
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

DetectedAim AimDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect,
    const cv::Point2f& cueBallCenter,
    float ballRadius)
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

    cv::Mat hsv, mask;
    cv::cvtColor(bgr, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(0, 0, 170), cv::Scalar(180, 65, 255), mask);

    const cv::Point2f roiOffset(static_cast<float>(roi.x), static_cast<float>(roi.y));
    const cv::Point2f localCenter = cueBallCenter - roiOffset;
    auto result = detectGuide(bgr, mask, localCenter, ballRadius, false);
    if (result.valid)
    {
        translateAim(result, roiOffset);
        return result;
    }

    // A rail highlight can mimic a faint guide when the ball is near the table edge.
    // Search only the interior of the felt in a window around the cue ball.
    if (ballRadius * 4.0f >= (std::min)(bgr.cols, bgr.rows) ||
        localCenter.x < 0 || localCenter.x >= bgr.cols ||
        localCenter.y < 0 || localCenter.y >= bgr.rows)
        return {};

    const int margin = cvRound(1.75f * ballRadius);
    const int reach = cvRound(20.0f * ballRadius);
    const int x = cvRound(localCenter.x), y = cvRound(localCenter.y);
    const cv::Rect felt(margin, margin, bgr.cols - 2 * margin, bgr.rows - 2 * margin);
    const cv::Rect window = felt & cv::Rect(x - reach, y - reach, 2 * reach + 1, 2 * reach + 1);
    if (window.empty())
        return {};

    const cv::Point2f windowOffset(static_cast<float>(window.x), static_cast<float>(window.y));
    const cv::Mat feltPixels = bgr(window);
    auto faintMask = faintGuideMask(feltPixels, ballRadius);
    result = detectGuide(feltPixels, faintMask, localCenter - windowOffset, ballRadius, true);
    if (result.valid)
    {
        translateAim(result, roiOffset + windowOffset);
        return result;
    }
    const float edgeDistance = (std::min)({localCenter.x, localCenter.y,
        bgr.cols - localCenter.x, bgr.rows - localCenter.y});
    return edgeDistance <= 6.0f * ballRadius
        ? aimFromRailSideShaft(frame, cueBallCenter, ballRadius) : DetectedAim{};
}
