#pragma once

#include <opencv2/core.hpp>
#include <optional>

struct SpinReading
{
    cv::Point2f tip; // In ball radii, right and up are positive.
    double timestamp;
    int key() const;
};

// Position of the persistent dial on the recorded portrait table layout.
std::optional<SpinReading> readTableSpinIndicator(const cv::Mat& frame,
    const cv::Rect& table, double timestamp);

// Approximate lateral offset for an explicitly selected keypad region.
float keypadSideSpin(int key);

// Region uses fractions of the capture dimensions.
std::optional<SpinReading> readSpinIndicator(const cv::Mat& frame,
    const cv::Rect2d& region, double timestamp);
