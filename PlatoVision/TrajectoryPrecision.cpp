#include "TrajectoryPrecision.h"

#include "TrajectoryValidator.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <vector>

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

namespace
{
    // Bilinear color at (x, y); the caller keeps (x + 1, y + 1) inside the frame.
    cv::Vec3f colorAt(const cv::Mat& frame, float x, float y)
    {
        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        const float fx = x - x0, fy = y - y0;
        const auto* top = frame.ptr<cv::Vec3b>(y0);
        const auto* bottom = frame.ptr<cv::Vec3b>(y0 + 1);
        cv::Vec3f color;
        for (int c = 0; c < 3; ++c)
            color[c] = (1.0f - fy) * ((1.0f - fx) * top[x0][c] + fx * top[x0 + 1][c]) +
                fy * ((1.0f - fx) * bottom[x0][c] + fx * bottom[x0 + 1][c]);
        return color;
    }
}

std::optional<cv::Point2f> TrajectoryPrecision::outlineCenter(const cv::Mat& frame, cv::Point2f around, float radius)
{
    if (frame.type() != CV_8UC3 || frame.empty() || !std::isfinite(radius) || radius <= 0.0f ||
        !std::isfinite(around.x) || !std::isfinite(around.y))
        return std::nullopt;
    const float reach = 2.2f * radius;
    if (around.x - reach < 0.0f || around.y - reach < 0.0f ||
        around.x + reach >= frame.cols - 2.0f || around.y + reach >= frame.rows - 2.0f)
        return std::nullopt;

    // The felt: the median color on two circles clear of the ball.
    std::array<std::vector<float>, 3> ring;
    for (const float distance : { 1.8f * radius, 2.1f * radius })
        for (int i = 0; i < 36; ++i)
        {
            const float angle = static_cast<float>(i * CV_PI / 18.0);
            const auto color = colorAt(frame, around.x + distance * std::cos(angle),
                around.y + distance * std::sin(angle));
            for (int c = 0; c < 3; ++c)
                ring[c].push_back(color[c]);
        }
    cv::Vec3f felt;
    for (int c = 0; c < 3; ++c)
    {
        auto& values = ring[c];
        std::nth_element(values.begin(), values.begin() + values.size() / 2, values.end());
        felt[c] = values[values.size() / 2];
    }

    // Along each ray, the outermost point where the color falls back to
    // half way between the ball's outline and the felt.
    constexpr int rays = 120;
    constexpr float step = 0.25f;
    const float inner = 0.6f * radius, outer = 1.5f * radius;
    const int samples = static_cast<int>((outer - inner) / step) + 1;
    std::vector<float> difference(samples);
    std::vector<cv::Point2f> edge;
    edge.reserve(rays);
    for (int k = 0; k < rays; ++k)
    {
        const double angle = k * 2.0 * CV_PI / rays;
        const cv::Point2f way(static_cast<float>(std::cos(angle)), static_cast<float>(std::sin(angle)));
        float peak = 0.0f;
        for (int i = 0; i < samples; ++i)
        {
            const float r = inner + i * step;
            const auto color = colorAt(frame, around.x + r * way.x, around.y + r * way.y);
            difference[i] = static_cast<float>(cv::norm(color - felt));
            if (r >= 0.8f * radius && r <= 1.2f * radius)
                peak = (std::max)(peak, difference[i]);
        }
        if (peak < 60.0f)
            continue;
        const float threshold = 0.5f * peak;
        for (int i = samples - 1; i >= 1; --i)
            if (difference[i - 1] >= threshold && difference[i] < threshold)
            {
                const float r = inner + (i - 1) * step +
                    (difference[i - 1] - threshold) / (difference[i - 1] - difference[i]) * step;
                edge.push_back(way * r);
                break;
            }
    }
    if (edge.size() < rays / 2)
        return std::nullopt;

    // A circle through the outline points, fitted again without the points
    // a stick, a guide or another ball moved off it.
    std::vector<char> keep(edge.size(), 1);
    cv::Point2f center;
    float fitted = 0.0f;
    std::size_t kept = edge.size();
    for (int pass = 0; pass < 6; ++pass)
    {
        cv::Matx33d normal = cv::Matx33d::zeros();
        cv::Vec3d right(0, 0, 0);
        for (std::size_t i = 0; i < edge.size(); ++i)
        {
            if (!keep[i])
                continue;
            const cv::Vec3d row(2.0 * edge[i].x, 2.0 * edge[i].y, 1.0);
            const double target = edge[i].dot(edge[i]);
            normal += row * row.t();
            right += row * target;
        }
        cv::Vec3d solution;
        if (!cv::solve(normal, right, solution, cv::DECOMP_CHOLESKY))
            return std::nullopt;
        center = cv::Point2f(static_cast<float>(solution[0]), static_cast<float>(solution[1]));
        const double squared = solution[2] + solution[0] * solution[0] + solution[1] * solution[1];
        if (!(squared > 0.0))
            return std::nullopt;
        fitted = static_cast<float>(std::sqrt(squared));
        kept = 0;
        for (std::size_t i = 0; i < edge.size(); ++i)
        {
            keep[i] = std::abs(static_cast<float>(cv::norm(edge[i] - center)) - fitted) < 0.8f;
            kept += keep[i];
        }
        if (kept < 3)
            return std::nullopt;
    }
    if (kept < 0.6 * edge.size() || std::abs(fitted - radius) > 0.15f * radius ||
        cv::norm(center) > 0.5f * radius)
        return std::nullopt;
    return around + center;
}

cv::Point2f TrajectoryPrecision::cueCenter(const cv::Mat& frame, cv::Point2f brightness, float radius)
{
    // The game lights its white ball from the upper left and shades it tan
    // toward the lower right inside a dark outline, so the brightness center
    // (refineCueCenter) sits above and left of the ball. On recorded owner
    // strokes (20.4 px balls) it was 3.25 px above and 1.0 px left of a circle
    // fitted to the outline on 1888 moving frames (126 strokes, 36
    // recordings), and 3.1 and 0.9 px off the line the ball then rolled on
    // when at rest (40 strokes), where the outline center was 0.09 px off it
    // (median; 0.33 at the 90th percentile).
    if (const auto outline = outlineCenter(frame, brightness, radius))
        return *outline;
    return brightness + cv::Point2f(0.048f, 0.156f) * radius;
}

cv::Point2f TrajectoryPrecision::trackedCueCenter(const cv::Mat& frame, DetectedBall tracked, float radius)
{
    tracked.radius = radius;
    cv::Point2f motion;
    refineCueCenter(frame, tracked, &motion);
    return cueCenter(frame, motion, radius);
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
