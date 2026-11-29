#include "MotionTracker.h"

#include <cmath>
#include <limits>

void MotionTracker::update(const cv::Point2f& position, double timestamp)
{
    if (!std::isfinite(position.x) || !std::isfinite(position.y) ||
        !std::isfinite(timestamp))
    {
        return;
    }

    if (!samples.empty())
    {
        const MotionSample& last = samples.back();
        const double elapsed = timestamp - last.timestamp;
        if (!std::isfinite(elapsed) || elapsed <= 0.0)
            return;

        const double x = (static_cast<double>(position.x) - last.position.x) / elapsed;
        const double y = (static_cast<double>(position.y) - last.position.y) / elapsed;
        constexpr double maxVelocity = std::numeric_limits<float>::max();
        velocityValid = std::abs(x) <= maxVelocity && std::abs(y) <= maxVelocity;
        velocity = velocityValid
            ? cv::Point2f(static_cast<float>(x), static_cast<float>(y))
            : cv::Point2f{};
    }

    samples.push_back({ position, timestamp });
}

void MotionTracker::reset()
{
    samples.clear();
    velocity = {};
    velocityValid = false;
}

bool MotionTracker::hasVelocity() const
{
    return velocityValid;
}

cv::Point2f MotionTracker::getVelocity() const
{
    return velocity;
}

const std::vector<MotionSample>& MotionTracker::getSamples() const
{
    return samples;
}
