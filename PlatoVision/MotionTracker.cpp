#include "MotionTracker.h"
#include "TableGeometry.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <span>

namespace
{
    struct LocalMotion
    {
        cv::Point2f position;
        cv::Point2f velocity;
        double residual = 0.0;
        cv::Point2f center;
        cv::Point2f direction;
    };

    LocalMotion fitMotion(std::span<const MotionSample> points, double origin)
    {
        double meanTime = 0.0;
        cv::Point2f meanPosition{};
        for (const auto& point : points)
        {
            meanTime += point.timestamp - origin;
            meanPosition += point.position;
        }
        meanTime /= points.size();
        meanPosition *= 1.0f / static_cast<float>(points.size());

        double variance = 0.0;
        cv::Point2f covariance{};
        double xx = 0.0, xy = 0.0, yy = 0.0;
        for (const auto& point : points)
        {
            const double dt = (point.timestamp - origin) - meanTime;
            variance += dt * dt;
            const auto delta = point.position - meanPosition;
            covariance += delta * static_cast<float>(dt);
            xx += delta.x * delta.x;
            xy += delta.x * delta.y;
            yy += delta.y * delta.y;
        }
        if (variance <= 1e-12)
            return {meanPosition, {}, std::numeric_limits<double>::infinity(), meanPosition, {}};

        const double angle = 0.5 * std::atan2(2.0 * xy, xx - yy);
        cv::Point2f direction(static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle)));
        if (direction.dot(covariance) < 0.0f)
            direction *= -1.0f;
        const auto velocity = direction * static_cast<float>(direction.dot(covariance) / variance);
        const auto position = meanPosition - velocity * static_cast<float>(meanTime);
        double errors = 0.0;
        for (const auto& point : points)
        {
            const auto delta = point.position - meanPosition;
            const double error = delta.x * direction.y - delta.y * direction.x;
            errors += error * error;
        }
        return {position, velocity, std::sqrt(errors / points.size()), meanPosition, direction};
    }

    float cross(const cv::Point2f& a, const cv::Point2f& b)
    {
        return a.x * b.y - a.y * b.x;
    }

    bool plausibleVelocity(const cv::Point2f& velocity, const TableModel& table)
    {
        // Leave headroom above the fastest recorded shot. Larger jumps are
        // cue placement or tracking changes, and cannot supply shot speed.
        return table.bounds.height <= 0.0f || cv::norm(velocity) <= 4.0 * table.bounds.height;
    }

    std::optional<ObservedCushionContact> observeContact(
        std::span<const MotionSample> before, std::span<const MotionSample> after,
        const TableModel& table)
    {
        if (!table.valid)
            return std::nullopt;

        const double origin = before.back().timestamp;
        const double gap = after.front().timestamp - origin;
        const auto incoming = fitMotion(before, origin);
        const auto outgoing = fitMotion(after, origin);
        const float radius = table.ballRadius;
        if (incoming.residual > 0.25 * radius || outgoing.residual > 0.25 * radius ||
            !plausibleVelocity(incoming.velocity, table) || !plausibleVelocity(outgoing.velocity, table))
            return std::nullopt;

        std::optional<ObservedCushionContact> best;
        double bestDistance = 0.75 * radius;
        for (const auto& rail : table.cushions)
        {
            const float approach = incoming.velocity.dot(rail.normal);
            const float departure = outgoing.velocity.dot(rail.normal);
            if (approach * (origin - before.front().timestamp) > -0.5 * radius ||
                departure * (after.back().timestamp - after.front().timestamp) < 0.5 * radius)
                continue;

            // First bracket the contact using the capture-time fits. The
            // spatial intersection then removes sensitivity to speed changes.
            const double sharedTime = (outgoing.position - incoming.position).dot(rail.normal) /
                (approach - departure);

            const auto a = incoming.position + incoming.velocity * static_cast<float>(sharedTime);
            const auto b = outgoing.position + outgoing.velocity * static_cast<float>(sharedTime);
            auto impact = (a + b) * 0.5f;
            const float determinant = cross(incoming.direction, outgoing.direction);
            if (std::abs(determinant) >= 0.08f)
                impact = incoming.center + incoming.direction *
                    (cross(outgoing.center - incoming.center, outgoing.direction) / determinant);
            const double arrival = (impact - incoming.position).dot(rail.normal) / approach;
            const double departureTime = (impact - outgoing.position).dot(rail.normal) / departure;
            const double dt = 0.5 * (arrival + departureTime);
            if (dt < -0.5 * gap || dt > 1.5 * gap || std::abs(arrival - departureTime) > gap)
                continue;

            const auto edge = rail.end - rail.start;
            const auto offset = impact - rail.start;
            const float extent = offset.dot(edge);
            const double distance = std::abs(offset.dot(rail.normal));
            if (distance >= bestDistance ||
                extent < 0.0f || extent > edge.dot(edge))
                continue;

            // Six physical segments, including the two pieces on each long side.
            const float middleY = table.bounds.y + table.bounds.height * 0.5f;
            const bool lower = (rail.start.y + rail.end.y) * 0.5f > middleY;
            const int segment = rail.normal.y != 0.0f ? (rail.normal.y > 0.0f ? 0 : 1)
                : (rail.normal.x > 0.0f ? 2 : 4) + static_cast<int>(lower);
            bestDistance = distance;
            best = ObservedCushionContact{origin + dt,
                {incoming.velocity, outgoing.velocity, rail.normal, impact}, segment};
        }
        return best;
    }
}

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
    lastCueTimestamp.reset();
    lastCushionTimestamp.reset();
}

TimedCueMotion MotionTracker::observeCue(
    const cv::Point2f& position, double timestamp, const TableModel& table)
{
    TimedCueMotion result;
    if (!std::isfinite(timestamp) || !std::isfinite(position.x) ||
        !std::isfinite(position.y) || (lastCueTimestamp && timestamp <= *lastCueTimestamp))
        return result;

    constexpr double motionWindow = 0.12;
    constexpr double historyWindow = 0.55;
    if (lastCueTimestamp && timestamp - *lastCueTimestamp > 0.18)
        reset();
    lastCueTimestamp = timestamp;

    if (samples.empty() || cv::norm(samples.back().position - position) > 0.04 * table.ballRadius)
        update(position, timestamp);
    std::erase_if(samples, [&](const MotionSample& point)
        { return timestamp - point.timestamp > historyWindow; });

    auto points = std::span<const MotionSample>(samples);
    if (points.size() >= 6 && points.back().timestamp == timestamp)
    {
        // Keep the physical observation span at higher FPS. Use the extra
        // samples for each local fit instead of making the window shorter.
        constexpr double minContactSpan = 0.094;
        constexpr double preferredContactSpan = 0.12;
        for (std::size_t split = points.size() - 3; split >= 3; --split)
        {
            const auto after = points.subspan(split);
            const double afterSpan = timestamp - after.front().timestamp;
            if (afterSpan < minContactSpan)
                continue;
            if (afterSpan > 0.19 && after.size() > 3)
                break;

            const auto fitBefore = [&](std::size_t count)
            {
                auto before = points.first(count);
                while (before.size() > 3 &&
                    before.back().timestamp - before.front().timestamp > preferredContactSpan)
                    before = before.subspan(1);
                if (before.back().timestamp - before.front().timestamp < minContactSpan)
                    return std::optional<ObservedCushionContact>{};
                return observeContact(before, after, table);
            };
            auto candidate = fitBefore(split);
            if (!candidate && split > 3)
                candidate = fitBefore(split - 1);
            if (!candidate || (lastCushionTimestamp && candidate->timestamp <= *lastCushionTimestamp))
                continue;

            result.contact = candidate;
            lastCushionTimestamp = candidate->timestamp;
            const double firstAfter = after.front().timestamp;
            std::erase_if(samples, [=](const MotionSample& point)
                { return point.timestamp < firstAfter; });
            points = std::span<const MotionSample>(samples);
            break;
        }
    }

    // Preserve stationary aiming across repeated content. A stale position
    // cannot supply a fresh velocity observation.
    if (points.size() < 2 || timestamp - points.back().timestamp > motionWindow)
        return result;

    auto recent = points.last((std::min)(points.size(), std::size_t{8}));
    while (recent.size() > 2 && timestamp - recent.front().timestamp > motionWindow)
        recent = recent.subspan(1);
    if (timestamp - recent.front().timestamp > 0.18)
        return result;

    const auto fit = fitMotion(recent, timestamp);
    const auto elapsed = recent.back().timestamp - recent.front().timestamp;
    if (fit.residual <= 0.30 * table.ballRadius &&
        cv::norm(fit.velocity) * elapsed > 0.20 * table.ballRadius)
    {
        result.moving = true;
        if (plausibleVelocity(fit.velocity, table))
            result.velocity = fit.velocity;
    }
    return result;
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
