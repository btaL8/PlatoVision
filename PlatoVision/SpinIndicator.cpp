#include "SpinIndicator.h"
#include <opencv2/imgproc.hpp>
#include <algorithm>
#include <array>
#include <cmath>

int SpinReading::key() const
{
    const auto direction = [](float value) { return (value > 0.20f) - (value < -0.20f); };
    return 5 + direction(tip.x) + 3 * direction(tip.y);
}

bool SpinIndicatorHistory::observe(const std::optional<SpinReading>& reading)
{
    bool confirmed = false;
    if (reading)
    {
        displayed_ = reading;
        if (previousRaw_ && reading->key() == previousRaw_->key())
        {
            const double elapsed = reading->timestamp - previousRaw_->timestamp;
            const double shift = cv::norm(reading->tip - previousRaw_->tip);
            confirmed = elapsed > 0.0 && elapsed <= 0.20 && shift <= 0.08;
            // Average adjacent raw samples only within roughly a marker pixel
            // on the reference dial. Larger adjustments take effect immediately.
            if (confirmed && elapsed <= 0.10 && shift <= 0.04)
                displayed_->tip = (reading->tip + previousRaw_->tip) * 0.5f;
        }
    }
    previousRaw_ = reading;
    return confirmed;
}

std::optional<SpinReading> SpinIndicatorHistory::latest(double timestamp) const
{
    if (displayed_ && timestamp >= displayed_->timestamp && timestamp - displayed_->timestamp <= dialFreshSeconds)
        return displayed_;
    return std::nullopt;
}

namespace
{
    // The cue shaft is pale wood. The dial is grey to white and its marker
    // is saturated red, so neither matches.
    cv::Mat shaftMask(const cv::Mat& bgr)
    {
        cv::Mat mask(bgr.size(), CV_8U, cv::Scalar(0));
        for (int y = 0; y < bgr.rows; ++y)
        {
            const auto* row = bgr.ptr<cv::Vec3b>(y);
            auto* out = mask.ptr<uchar>(y);
            for (int x = 0; x < bgr.cols; ++x)
            {
                const int b = row[x][0], g = row[x][1], r = row[x][2];
                out[x] = r >= 120 && r - g >= 12 && r - b >= 35 && 100 * g >= 55 * r && g > b ? 255 : 0;
            }
        }
        // Include the shaft's dark outline and its blended edge.
        cv::dilate(mask, mask, cv::getStructuringElement(cv::MORPH_ELLIPSE, {5, 5}));
        return mask;
    }

    // Algebraic least-squares circle through the points.
    bool fitCircle(const std::vector<cv::Point2f>& points, cv::Point2f& center, float& radius)
    {
        if (points.size() < 8)
            return false;
        cv::Mat a(static_cast<int>(points.size()), 3, CV_64F), b(static_cast<int>(points.size()), 1, CV_64F);
        for (int i = 0; i < a.rows; ++i)
        {
            const auto& p = points[i];
            a.at<double>(i, 0) = p.x;
            a.at<double>(i, 1) = p.y;
            a.at<double>(i, 2) = 1.0;
            b.at<double>(i) = -(p.x * p.x + p.y * p.y);
        }
        cv::Mat solution;
        if (!cv::solve(a, b, solution, cv::DECOMP_SVD))
            return false;
        const double cx = -solution.at<double>(0) / 2.0, cy = -solution.at<double>(1) / 2.0;
        const double squared = cx * cx + cy * cy - solution.at<double>(2);
        if (!(squared > 0.0))
            return false;
        center = {static_cast<float>(cx), static_cast<float>(cy)};
        radius = static_cast<float>(std::sqrt(squared));
        return true;
    }

    // Boundary points of the contours that are not next to the shaft.
    std::vector<cv::Point2f> visibleEdge(const std::vector<std::vector<cv::Point>>& contours,
        const cv::Mat& shaftEdge)
    {
        std::vector<cv::Point2f> points;
        for (const auto& contour : contours)
            for (const auto& p : contour)
                if (!shaftEdge.at<uchar>(p))
                    points.emplace_back(static_cast<float>(p.x), static_cast<float>(p.y));
        return points;
    }

    // Fraction of 30-degree sectors around the center that hold points.
    double angularCoverage(const std::vector<cv::Point2f>& points, cv::Point2f center)
    {
        std::array<bool, 12> sectors{};
        for (const auto& p : points)
        {
            const double angle = std::atan2(p.y - center.y, p.x - center.x) + CV_PI;
            sectors[std::min(11, static_cast<int>(angle / (CV_PI / 6.0)))] = true;
        }
        return std::count(sectors.begin(), sectors.end(), true) / 12.0;
    }

    // The cue shaft can cross the dial while aiming. Fit the dial and the
    // marker to their visible edges instead of their whole areas.
    std::optional<SpinReading> readBehindShaft(const cv::Mat& icon, const cv::Mat& hsv,
        const cv::Mat& white, const cv::Mat& redMask, double timestamp)
    {
        const cv::Mat shaft = shaftMask(icon);
        const int side = std::min(icon.cols, icon.rows);
        const cv::Point2f middle((icon.cols - 1) * 0.5f, (icon.rows - 1) * 0.5f);
        cv::Mat expected = cv::Mat::zeros(icon.size(), CV_8U);
        cv::circle(expected, middle, cvRound(0.5 * side), cv::Scalar(255), -1);
        const int covered = cv::countNonZero(shaft & expected);
        const int dialArea = cv::countNonZero(expected);
        if (covered < 0.03 * dialArea || covered > 0.45 * dialArea)
            return std::nullopt;
        // The opened dial mask can stand back from the shaft by two pixels,
        // the marker mask by one. Points that close to the shaft lie on the
        // cut, not on the true outline.
        cv::Mat shaftEdge, markCut;
        cv::dilate(shaft, shaftEdge, cv::getStructuringElement(cv::MORPH_ELLIPSE, {5, 5}));
        cv::dilate(shaft, markCut, cv::getStructuringElement(cv::MORPH_RECT, {3, 3}));

        const auto kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, {3, 3});
        cv::Mat disk;
        cv::inRange(hsv, cv::Scalar(0, 0, 83), cv::Scalar(180, 105, 255), disk);
        disk &= ~shaft;
        cv::morphologyEx(disk, disk, cv::MORPH_OPEN, kernel);
        std::vector<std::vector<cv::Point>> outlines;
        cv::findContours(disk, outlines, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);
        std::erase_if(outlines, [&](const auto& c) { return cv::contourArea(c) < 0.05 * dialArea; });
        // A marker next to the shaft opens into the dial outline. Its edge is
        // not the rim either.
        cv::Mat excluded;
        cv::dilate(redMask, excluded, cv::getStructuringElement(cv::MORPH_ELLIPSE, {5, 5}));
        excluded |= shaftEdge;
        auto rim = visibleEdge(outlines, excluded);
        cv::Point2f center;
        float radius = 0.0f;
        if (fitCircle(rim, center, radius))
        {
            // Refit without points that do not lie on the circle. The outline
            // of a cue tip resting inside the dial (its white ferrule and dark
            // tip are not wood) pulls the first fit far off, and a single cut
            // at 1.5 px then drops the true rim with it (قيم-0008, 986-991 s).
            // So the worst points go first, a few at a time.
            for (int pass = 0; pass < 10; ++pass)
            {
                double worst = 0.0;
                for (const auto& p : rim)
                    worst = (std::max)(worst, std::abs(cv::norm(p - center) - radius));
                if (worst <= 1.5)
                    break;
                const double cut = (std::max)(1.5, 0.5 * worst);
                std::erase_if(rim, [&](const cv::Point2f& p)
                    { return std::abs(cv::norm(p - center) - radius) > cut; });
                if (!fitCircle(rim, center, radius))
                    break;
            }
        }
        if (rim.size() < 8 ||
            radius < 0.37 * side || radius > 0.56 * side ||
            cv::norm(center - middle) > 0.14 * radius ||
            angularCoverage(rim, center) < 0.5)
            return std::nullopt;

        // The visible part of the dial must be the bright disk.
        cv::Mat inside = cv::Mat::zeros(icon.size(), CV_8U);
        cv::circle(inside, center, cvRound(radius), cv::Scalar(255), -1);
        const cv::Mat visible = inside & ~shaft;
        if (cv::countNonZero(white & visible) < 0.66 * cv::countNonZero(visible))
            return std::nullopt;

        cv::Mat interior = cv::Mat::zeros(icon.size(), CV_8U);
        cv::circle(interior, center, cvRound(radius * 0.94), cv::Scalar(255), -1);
        cv::Mat red = redMask & interior & ~shaft;
        cv::morphologyEx(red, red, cv::MORPH_CLOSE, kernel);
        std::vector<std::vector<cv::Point>> marks;
        cv::findContours(red, marks, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_NONE);
        const double area = CV_PI * radius * radius;
        std::erase_if(marks, [&](const auto& m) { return cv::contourArea(m) < std::max(1.0, 0.001 * area); });
        if (marks.empty())
            return std::nullopt;

        // The shaft can split the marker in two. Every visible piece must
        // belong to one small marker.
        std::vector<cv::Point> all;
        for (const auto& m : marks)
            all.insert(all.end(), m.begin(), m.end());
        cv::Point2f spread;
        float extent = 0.0f;
        cv::minEnclosingCircle(all, spread, extent);
        if (extent > 0.30f * radius)
            return std::nullopt;

        cv::Point2f mark;
        float markRadius = 0.0f;
        const auto edge = visibleEdge(marks, markCut);
        if (edge.size() == all.size())
        {
            // Untouched by the shaft: use the area centroid, as for a clear dial.
            const auto m = cv::moments(red, true);
            if (m.m00 <= 0.0)
                return std::nullopt;
            mark = {static_cast<float>(m.m10 / m.m00), static_cast<float>(m.m01 / m.m00)};
        }
        else
        {
            // The marker is a ring. Every visible red pixel lies on it, so a
            // circle through those pixels finds its center without the bias
            // of the edge that the shaft cuts.
            std::vector<cv::Point> pixels;
            cv::findNonZero(red, pixels);
            std::vector<cv::Point2f> ring(pixels.begin(), pixels.end());
            // Most of the ring must be visible: at least 60% of its length.
            if (!fitCircle(ring, mark, markRadius) || markRadius < 0.05f * radius ||
                markRadius > 0.30f * radius || angularCoverage(ring, mark) < 0.4 ||
                ring.size() < 0.6 * 2.0 * CV_PI * markRadius)
                return std::nullopt;
            // Pixels spread across a filled dot would not lie on one circle.
            double spreadSquared = 0.0;
            for (const auto& p : ring)
            {
                const double d = cv::norm(p - mark) - markRadius;
                spreadSquared += d * d;
            }
            if (std::sqrt(spreadSquared / ring.size()) > 0.35 * markRadius)
                return std::nullopt;
        }

        cv::Point2f tip = (mark - center) / radius;
        tip.y = -tip.y;
        if (cv::norm(tip) > 0.99)
            return std::nullopt;
        return SpinReading{tip, timestamp, true};
    }
}

std::optional<SpinReading> readSpinIndicator(const cv::Mat& frame,
    const cv::Rect2d& region, double timestamp)
{
    if (frame.empty() || frame.type() != CV_8UC3)
        return std::nullopt;
    const cv::Rect roi(cvRound(region.x * frame.cols), cvRound(region.y * frame.rows),
        cvRound(region.width * frame.cols), cvRound(region.height * frame.rows));
    if (roi.width < 16 || roi.height < 16 || roi != (roi & cv::Rect({}, frame.size())) ||
        roi.width > 1.25 * roi.height || roi.height > 1.25 * roi.width)
        return std::nullopt;

    // Limit the work even if the expanded picker occupies most of the capture.
    const double scale = std::min(1.0, 128.0 / std::max(roi.width, roi.height));
    cv::Mat icon = frame(roi);
    if (scale < 1.0)
        cv::resize(frame(roi), icon, {}, scale, scale, cv::INTER_AREA);
    cv::Mat hsv, white, lowRed, highRed;
    cv::cvtColor(icon, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(0, 0, 135), cv::Scalar(180, 68, 255), white);
    cv::inRange(hsv, cv::Scalar(0, 44, 55), cv::Scalar(7, 255, 255), lowRed);
    cv::inRange(hsv, cv::Scalar(166, 44, 55), cv::Scalar(180, 255, 255), highRed);
    cv::Mat red = lowRed | highRed;
    const cv::Mat allRed = red.clone();
    // A clear dial is read from its whole area. If that fails, the cue shaft
    // may be crossing it.
    const auto behindShaft = [&] { return readBehindShaft(icon, hsv, white, allRed, timestamp); };
    // Use the shaded rim for geometry and the bright interior for verification.
    // The compressed red ring can have much lower saturation than a solid dot.
    const auto kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, {3, 3});
    cv::Mat disk;
    cv::inRange(hsv, cv::Scalar(0, 0, 83), cv::Scalar(180, 105, 255), disk);
    cv::morphologyEx(disk, disk, cv::MORPH_OPEN, kernel);
    std::vector<std::vector<cv::Point>> outlines;
    cv::findContours(disk, outlines, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    if (outlines.empty())
        return behindShaft();
    const auto largest = std::max_element(outlines.begin(), outlines.end(),
        [](const auto& a, const auto& b) { return cv::contourArea(a) < cv::contourArea(b); });
    cv::Point2f center;
    float radius;
    cv::minEnclosingCircle(*largest, center, radius);
    const cv::Point2f middle((icon.cols - 1) * 0.5f, (icon.rows - 1) * 0.5f);
    const double area = CV_PI * radius * radius;
    if (radius < 0.37 * std::min(icon.cols, icon.rows) ||
        radius > 0.56 * std::min(icon.cols, icon.rows) ||
        cv::norm(center - middle) > 0.14 * radius ||
        cv::contourArea(*largest) < 0.80 * area ||
        cv::countNonZero(white) < 0.66 * area)
        return behindShaft();

    cv::Mat interior = cv::Mat::zeros(red.size(), CV_8U);
    cv::circle(interior, center, cvRound(radius * 0.94), cv::Scalar(255), -1);
    cv::bitwise_and(red, interior, red);
    cv::morphologyEx(red, red, cv::MORPH_CLOSE, kernel);
    std::vector<std::vector<cv::Point>> marks;
    cv::findContours(red, marks, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    std::optional<SpinReading> reading;
    for (const auto& mark : marks)
    {
        const auto m = cv::moments(mark);
        const double boundary = cv::arcLength(mark, true);
        if (m.m00 < std::max(1.5, 0.002 * area) || m.m00 > 0.15 * area ||
            boundary * boundary > 23.0 * m.m00)
            continue;
        cv::Point2f tip(static_cast<float>(m.m10 / m.m00), static_cast<float>(m.m01 / m.m00));
        tip = (tip - center) / radius;
        tip.y = -tip.y;
        if (cv::norm(tip) > 0.99)
            continue;
        if (reading)
            return behindShaft();
        reading = SpinReading{tip, timestamp};
    }
    return reading ? reading : behindShaft();
}

float keypadSideSpin(int key)
{
    return key >= 1 && key <= 9 ? 0.6f * ((key - 1) % 3 - 1) : 0.0f;
}

std::optional<SpinReading> readTableSpinIndicator(const cv::Mat& frame,
    const cv::Rect& table, double timestamp)
{
    if (frame.empty() || table.empty() ||
        std::abs(double(table.height) / table.width - 1.94) > 0.10)
        return std::nullopt;

    // In the OBS capture the felt is 264 x 511 and the white dial is 42 px.
    const double side = table.width * (42.0 / 264.0);
    return readSpinIndicator(frame, {
        (table.x + table.width * (310.0 / 264.0) - side / 2) / frame.cols,
        (table.y + table.height * (270.0 / 511.0) - side / 2) / frame.rows,
        side / frame.cols, side / frame.rows}, timestamp);
}
