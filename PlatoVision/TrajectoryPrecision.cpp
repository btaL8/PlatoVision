#include "TrajectoryPrecision.h"

#include "TrajectoryValidator.h"

#include <algorithm>
#include <array>
#include <cmath>

namespace
{
    struct LateralEnvelope
    {
        float startInRadii;
        float growthPerPixel;
    };

    // Empirical 90th percentiles on recorded fit shots. Later legs already
    // include the accumulated errors from preceding contacts and directions.
    constexpr std::array<LateralEnvelope, 3> envelope{{
        {0.0797f, 0.0056f},
        {0.5304f, 0.0296f},
        {1.1485f, 0.1794f}
    }};

    bool hasRecordedLayout(const TableModel& table)
    {
        const auto& reference = table.powerReferenceBounds;
        if (reference.width <= 0.0f || reference.height <= 0.0f)
            return false;

        constexpr float portraitAspect = (1959.5f - 675.5f) / (849.0f - 226.5f);
        return std::abs(reference.height / reference.width - portraitAspect) <=
            0.05f * portraitAspect;
    }
}

void TrajectoryPrecision::refineCueCenter(const cv::Mat& frame, DetectedBall& cue,
    cv::Point2f* motionCenter)
{
    if (motionCenter)
        *motionCenter = cue.center;

    if (frame.type() != CV_8UC3 || frame.empty() || !cue.isCueBall ||
        !std::isfinite(cue.center.x) || !std::isfinite(cue.center.y) ||
        !std::isfinite(cue.radius) || cue.radius <= 0.0f)
        return;

    const float aperture = 1.05f * cue.radius;
    if (cue.center.x - aperture < 1.0f || cue.center.x + aperture >= frame.cols - 1.0f ||
        cue.center.y - aperture < 1.0f || cue.center.y + aperture >= frame.rows - 1.0f)
        return;

    const int half = cvCeil(aperture);
    const int centerX = cvRound(cue.center.x);
    const int centerY = cvRound(cue.center.y);
    if (centerX - half < 0 || centerX + half >= frame.cols ||
        centerY - half < 0 || centerY + half >= frame.rows)
        return;

    double mass = 0.0, momentX = 0.0, momentY = 0.0;
    int support = 0;
    double coreMass = 0.0, coreX = 0.0, coreY = 0.0;
    int coreSupport = 0;

    for (int y = centerY - half; y <= centerY + half; ++y)
    {
        const auto* row = frame.ptr<cv::Vec3b>(y);
        const float dy = y - cue.center.y;
        for (int x = centerX - half; x <= centerX + half; ++x)
        {
            const float dx = x - cue.center.x;
            if (dx * dx + dy * dy > aperture * aperture)
                continue;

            const auto& bgr = row[x];
            const int neutral = (std::min)({bgr[0], bgr[1], bgr[2]});
            const int weight = neutral - 164;
            if (weight <= 0)
                continue;

            momentX += static_cast<double>(weight) * x;
            momentY += static_cast<double>(weight) * y;
            mass += weight;
            ++support;

            if (motionCenter && neutral > 185)
            {
                // Flatten brightness inside the visible white core so a
                // highlight has less leverage over the center estimate.
                const double coreWeight = std::sqrt(neutral - 185.0);
                coreMass += coreWeight;
                coreX += coreWeight * x;
                coreY += coreWeight * y;
                ++coreSupport;
            }
        }
    }

    if (mass == 0.0 || support < 0.30f * cue.radius * cue.radius)
        return;

    const cv::Point2f refined(static_cast<float>(momentX / mass),
        static_cast<float>(momentY / mass));
    const auto detected = cue.center;
    if (cv::norm(refined - detected) <= 0.33f * cue.radius)
        cue.center = refined;
    if (!motionCenter)
        return;

    *motionCenter = cue.center;
    if (coreSupport >= 0.55f * support)
    {
        const cv::Point2f core(static_cast<float>(coreX / coreMass),
            static_cast<float>(coreY / coreMass));
        if (cv::norm(core - refined) <= 0.12f * cue.radius &&
            cv::norm(core - detected) <= 0.33f * cue.radius)
            *motionCenter = core;
    }
}

TrajectoryPrecision::VisibleCuePath TrajectoryPrecision::visibleCuePath(
    std::span<const TrajectorySegment> path,
    const TableModel& table)
{
    VisibleCuePath visible;
    const float radius = table.ballRadius;
    const std::size_t drawable = TrajectoryValidator::drawablePrefix(path, table, radius);
    if (drawable == 0)
        return visible;

    const auto limit = hasRecordedLayout(table)
        ? (std::min)(drawable, envelope.size())
        : std::size_t{1};

    for (std::size_t i = 0; i < limit; ++i)
    {
        const auto& leg = path[i];
        const auto& error = envelope[i];
        // A lateral uncertainty larger than the radius can put the rendered
        // center line outside the ball. Stop at that distance.
        const float available = radius * (1.0f - error.startInRadii);
        if (available <= 0.0f)
            break;

        const auto delta = leg.end - leg.start;
        const auto length = cv::norm(delta);
        const double allowed = available / error.growthPerPixel;
        if (allowed < length)
        {
            visible.partialLeg = TrajectorySegment{
                leg.start, leg.start + delta * static_cast<float>(allowed / length)};
            break;
        }

        ++visible.fullLegs;
        if (leg.endType != CollisionType::Cushion)
            break;
    }
    return visible;
}
