
#pragma once

#include <opencv2/opencv.hpp>
#include <optional>
#include <vector>

struct TableModel;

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

struct ObservedCushionContact
{
    double timestamp = 0.0;
    BounceSample sample;
    int cushionSegment = -1;
};

struct TimedCueMotion
{
    std::optional<cv::Point2f> velocity;
    std::optional<ObservedCushionContact> contact;
    bool moving = false;
};

class MotionTracker
{
public:
    void update(
        const cv::Point2f& position,
        double timestamp
    );

    void reset();

    TimedCueMotion observeCue(
        const cv::Point2f& position, double timestamp, const TableModel& table);

    bool hasVelocity() const;

    cv::Point2f getVelocity() const;

    const std::vector<MotionSample>&
        getSamples() const;

private:
    std::vector<MotionSample> samples;

    cv::Point2f velocity{};

    bool velocityValid = false;
    std::optional<double> lastCueTimestamp;
    std::optional<double> lastCushionTimestamp;
};
