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

    struct WhiteCentroid
    {
        cv::Point2f center;
        cv::Point2f core;
        int support = 0;
        int coreSupport = 0;
        bool valid = false;
    };

    // The brightness centroid of the white pixels within 1.05 radii of
    // around and, with withCore, of the visible white core.
    WhiteCentroid whiteCentroid(const cv::Mat& frame, cv::Point2f around, float radius, bool withCore)
    {
        WhiteCentroid result;
        const float aperture = 1.05f * radius;
        if (around.x - aperture < 1.0f || around.x + aperture >= frame.cols - 1.0f ||
            around.y - aperture < 1.0f || around.y + aperture >= frame.rows - 1.0f)
            return result;

        const int half = cvCeil(aperture);
        const int centerX = cvRound(around.x);
        const int centerY = cvRound(around.y);
        if (centerX - half < 0 || centerX + half >= frame.cols ||
            centerY - half < 0 || centerY + half >= frame.rows)
            return result;

        double mass = 0.0, momentX = 0.0, momentY = 0.0;
        double coreMass = 0.0, coreX = 0.0, coreY = 0.0;
        for (int y = centerY - half; y <= centerY + half; ++y)
        {
            const auto* row = frame.ptr<cv::Vec3b>(y);
            const float dy = y - around.y;
            for (int x = centerX - half; x <= centerX + half; ++x)
            {
                const float dx = x - around.x;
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
                ++result.support;

                if (withCore && neutral > 185)
                {
                    // Flatten brightness inside the visible white core so a
                    // highlight has less leverage over the center estimate.
                    const double coreWeight = std::sqrt(neutral - 185.0);
                    coreMass += coreWeight;
                    coreX += coreWeight * x;
                    coreY += coreWeight * y;
                    ++result.coreSupport;
                }
            }
        }

        if (mass == 0.0 || result.support < 0.30f * radius * radius)
            return result;

        result.center = cv::Point2f(static_cast<float>(momentX / mass),
            static_cast<float>(momentY / mass));
        if (coreMass > 0.0)
            result.core = cv::Point2f(static_cast<float>(coreX / coreMass),
                static_cast<float>(coreY / coreMass));
        result.valid = true;
        return result;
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

    const auto detected = cue.center;
    auto measured = whiteCentroid(frame, detected, cue.radius, motionCenter != nullptr);
    if (!measured.valid)
        return;

    bool onBall = cv::norm(measured.center - detected) <= 0.33f * cue.radius;
    bool recentered = false;
    if (!onBall)
    {
        // In recorded games a full-frame detection that took in the shadow
        // below the ball sat a third of a radius off it, near the rail after
        // a bounce. The aperture around it cut off the far side of the ball,
        // the centroid moved just past the limit above, and the detection
        // was used instead. Measured again around that first centroid, the
        // aperture holds the whole ball. Those centers lay 0.33-0.39 radii
        // from the detection and within 0.10 radii of the ball in the video.
        // A detection more than half a radius off is kept, as before.
        const auto again = whiteCentroid(frame, measured.center, cue.radius, motionCenter != nullptr);
        if (again.valid && cv::norm(again.center - detected) <= 0.5f * cue.radius)
        {
            measured = again;
            onBall = recentered = true;
        }
    }
    if (onBall)
        cue.center = measured.center;
    if (!motionCenter)
        return;

    *motionCenter = cue.center;
    if (measured.coreSupport >= 0.55f * measured.support &&
        cv::norm(measured.core - measured.center) <= 0.12f * cue.radius &&
        (recentered || cv::norm(measured.core - detected) <= 0.33f * cue.radius))
        *motionCenter = measured.core;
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
