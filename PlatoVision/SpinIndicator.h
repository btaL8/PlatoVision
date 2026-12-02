#pragma once

#include <opencv2/core.hpp>
#include <optional>

struct SpinReading
{
    cv::Point2f tip; // In ball radii, right and up are positive.
    double timestamp;
    // Fitted to the visible part of a dial crossed by the cue shaft. Less
    // certain than a clear reading.
    bool partial = false;
    int key() const;
};

// Keep the raw pair for launch confirmation and the displayed tip for brief
// dial dropouts. Supply samples from just one layout and one time source.
class SpinIndicatorHistory
{
public:
    bool observe(const std::optional<SpinReading>& reading);
    std::optional<SpinReading> latest(double timestamp) const;

private:
    std::optional<SpinReading> previousRaw_;
    std::optional<SpinReading> displayed_;
};

// Position of the persistent dial on the recorded portrait table layout.
std::optional<SpinReading> readTableSpinIndicator(const cv::Mat& frame,
    const cv::Rect& table, double timestamp);

// Approximate lateral offset for an explicitly selected keypad region.
float keypadSideSpin(int key);

// Region uses fractions of the capture dimensions.
std::optional<SpinReading> readSpinIndicator(const cv::Mat& frame,
    const cv::Rect2d& region, double timestamp);
