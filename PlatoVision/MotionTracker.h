
#pragma once

#include <opencv2/opencv.hpp>
#include <vector>
#include "PhysicsCalibrator.h"

class MotionTracker
{
public:
    void update(
        const cv::Point2f& position,
        double timestamp
    );

    void reset();

    bool hasVelocity() const;

    cv::Point2f getVelocity() const;

    const std::vector<MotionSample>&
        getSamples() const;

private:
    std::vector<MotionSample> samples;

    cv::Point2f velocity{};

    bool velocityValid = false;
};
