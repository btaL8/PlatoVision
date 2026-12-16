#include "TableGeometry.h"
#include "LivePhysicsCalibrator.h"
#include "ReboundCalibration.h"
#include <algorithm>
#include <cmath>
#include <array>

namespace
{
    // The felt of every recorded game, and the lines on it where the game
    // turns a ball's center: between the step ends of tracked cue balls that
    // turned and those that went on, fitted with the constants of
    // GameSimulation.cpp to centers read from the balls' rims. The felt is read a
    // pixel off on some frames; a pixel moves which step turns a ball, so a
    // reading this close is the same table.
    void placeGameLines(TableModel& model, const cv::Rect& felt)
    {
        constexpr float X = 190.0f, Y = 638.0f, W = 698.0f, H = 1360.0f;
        constexpr float LEFT = 226.61f, RIGHT = 851.12f, TOP = 672.1f, BOTTOM = 1958.31f;
        const float w = static_cast<float>(felt.width), h = static_cast<float>(felt.height);
        if (std::abs(h / w - H / W) > 0.05f * H / W)
            return;
        float scale = h / H, x = felt.x + 0.5f * (w - W * scale), y = static_cast<float>(felt.y);
        if (std::abs(felt.x - X) <= 2.0f && std::abs(y - Y) <= 2.0f && std::abs(w - W) <= 3.0f && std::abs(h - H) <= 3.0f)
            scale = 1.0f, x = X, y = Y;
        model.gameScale = scale;
        model.gameLines = {x + (LEFT - X) * scale, y + (TOP - Y) * scale, (RIGHT - LEFT) * scale, (BOTTOM - TOP) * scale};
    }
}

float TableGeometry::drawnBallRadius(const cv::Rect& felt)
{
    // The touching balls of the four opening racks in the recorded games
    // sit 40.8-41.0 pixels apart on a felt 697 pixels wide. A circle fit to
    // one still ball reads 17.2-18.6 pixels on some frames, the edge of its
    // face inside the dark outline, and 19.9-22.3 on others, the outline or
    // its shadow.
    constexpr float radiusPerWidth = 20.4f / 697.0f;
    return radiusPerWidth * static_cast<float>((std::min)(felt.width, felt.height));
}

TableModel TableGeometry::build(
    const cv::Rect& tableRect,
    const std::vector<DetectedPocket>& pockets,
    float ballRadius, const LivePhysicsProfile* profile)
{
    TableModel model;

    if (tableRect.empty() ||
        pockets.size() != 6 ||
        !std::isfinite(ballRadius) ||
        ballRadius <= 0.0f)
        return model;

    float w = static_cast<float>(tableRect.width);
    float h = static_cast<float>(tableRect.height);

    if (w <= 2 * ballRadius ||
        h <= 2 * ballRadius)
        return model;

    const auto bounds = ReboundCalibration::contactBounds(tableRect);
    const bool useProfile = profile && profile->matches(tableRect, ballRadius);
    model.bounds = useProfile ? profile->adjustBounds(
        profile->usesLegacyBounds() ? bounds.legacyMeasured : bounds.measured, tableRect) : bounds.measured;
    model.powerReferenceBounds = bounds.reference;

    model.ballRadius = ballRadius;
    model.pockets = pockets;
    placeGameLines(model, tableRect);
    auto addRail = [&](cv::Point2f a, cv::Point2f b,
        cv::Point2f normal)
        {
            cv::Point2f delta = b - a;
            float length = static_cast<float>(cv::norm(delta));

            if (length <= 0.0f)
                return;

            cv::Point2f dir = delta * (1.0f / length);

            std::vector<std::pair<float, float>> gaps;

            for (const auto& pocket : pockets)
            {
                cv::Point2f offset = pocket.center - a;

                float t = offset.dot(dir);
                float distance = std::abs(offset.dot(normal));
                float r = pocket.radius + ballRadius;

                if (distance >= r)
                    continue;

                float half = std::sqrt(r * r - distance * distance);

                float start = std::max(0.0f, t - half);
                float end = std::min(length, t + half);

                if (start < end)
                    gaps.emplace_back(start, end);
            }

            std::sort(gaps.begin(), gaps.end());

            float cursor = 0.0f;

            for (const auto& gap : gaps)
            {
                if (gap.first > cursor)
                {
                    model.cushions.push_back({
                        a + dir * cursor,
                        a + dir * gap.first,
                        normal
                        });
                }

                cursor = std::max(cursor, gap.second);
            }

            if (cursor < length)
            {
                model.cushions.push_back({
                    a + dir * cursor,
                    b,
                    normal
                    });
            }
        };

    auto buildCushions = [&]()
    {
        model.cushions.clear();
        const float left = model.bounds.x;
        const float top = model.bounds.y;
        const float right = left + model.bounds.width;
        const float bottom = top + model.bounds.height;
        addRail({ left, top }, { right, top }, { 0, 1 });
        addRail({ left, bottom }, { right, bottom }, { 0, -1 });
        addRail({ left, top }, { left, bottom }, { 1, 0 });
        addRail({ right, top }, { right, bottom }, { -1, 0 });
    };

    buildCushions();
    if (useProfile && model.cushions.size() != 6)
    {
        model.bounds = bounds.measured;
        buildCushions();
    }
    if (model.cushions.size() != 6)
    {
        model.bounds = model.powerReferenceBounds;
        buildCushions();
    }

    if (model.cushions.size() != 6)
        return model;
    model.valid = true;

    return model;
}

