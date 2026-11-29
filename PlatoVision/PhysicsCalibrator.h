
#pragma once

#include <opencv2/opencv.hpp>
#include <vector>

struct MotionSample
{
    cv::Point2f position{};
    double timestamp = 0.0;
};

struct BounceSample
{
    cv::Point2f incomingVelocity{};
    cv::Point2f outgoingVelocity{};
    cv::Point2f cushionNormal{};
    cv::Point2f impactPosition{};
};

struct CalibrationResult
{
    double normalRestitution = 1.0;
    double tangentialRetention = 1.0;
    double residualError = 0.0;

    int sampleCount = 0;
    bool valid = false;
};

class PhysicsCalibrator
{
public:
    void addSample(const BounceSample& sample);

    void clear();

    CalibrationResult calibrate() const;

    int sampleCount() const;

private:
    std::vector<BounceSample> samples;
};
