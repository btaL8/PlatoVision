#pragma once

#include <opencv2/core.hpp>
#include <optional>

struct SpinReading
{
    cv::Point2f tip; // In ball radii, right and up are positive.
    double timestamp;
    int key() const;
};

// Region uses fractions of the capture dimensions.
std::optional<SpinReading> readSpinIndicator(const cv::Mat& frame,
    const cv::Rect2d& region, double timestamp);
