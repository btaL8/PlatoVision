#include "SpinIndicator.h"
#include <opencv2/imgproc.hpp>
#include <algorithm>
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
    if (displayed_ && timestamp >= displayed_->timestamp && timestamp - displayed_->timestamp <= 0.20)
        return displayed_;
    return std::nullopt;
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
    // Use the shaded rim for geometry and the bright interior for verification.
    // The compressed red ring can have much lower saturation than a solid dot.
    const auto kernel = cv::getStructuringElement(cv::MORPH_ELLIPSE, {3, 3});
    cv::Mat disk;
    cv::inRange(hsv, cv::Scalar(0, 0, 83), cv::Scalar(180, 105, 255), disk);
    cv::morphologyEx(disk, disk, cv::MORPH_OPEN, kernel);
    std::vector<std::vector<cv::Point>> outlines;
    cv::findContours(disk, outlines, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
    if (outlines.empty())
        return std::nullopt;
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
        return std::nullopt;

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
            return std::nullopt;
        reading = SpinReading{tip, timestamp};
    }
    return reading;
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
