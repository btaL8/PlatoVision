#include "TableGeometry.h"
#include <algorithm>
#include <cmath>
#include <array>

TableModel TableGeometry::build(
    const cv::Rect& tableRect,
    const std::vector<DetectedPocket>& pockets,
    float ballRadius)
{
    TableModel model;

    if (tableRect.empty() ||
        pockets.size() != 6 ||
        !std::isfinite(ballRadius) ||
        ballRadius <= 0.0f)
        return model;

    float x = static_cast<float>(tableRect.x);
    float y = static_cast<float>(tableRect.y);
    float w = static_cast<float>(tableRect.width);
    float h = static_cast<float>(tableRect.height);

    if (w <= 2 * ballRadius ||
        h <= 2 * ballRadius)
        return model;

    // Reference calibration geometry
    constexpr float REF_X = 191.0f;
    constexpr float REF_Y = 638.0f;
    constexpr float REF_W = 697.0f;
    constexpr float REF_H = 1360.0f;

    constexpr float REF_LEFT = 226.5f;
    constexpr float REF_RIGHT = 849.0f;
    constexpr float REF_TOP = 675.5f;
    constexpr float REF_BOTTOM = 1959.5f;

    const float scaleX = w / REF_W;
    const float scaleY = h / REF_H;

    const float calibratedLeft =
        x + (REF_LEFT - REF_X) * scaleX;

    const float calibratedRight =
        x + (REF_RIGHT - REF_X) * scaleX;

    const float calibratedTop =
        y + (REF_TOP - REF_Y) * scaleY;

    const float calibratedBottom =
        y + (REF_BOTTOM - REF_Y) * scaleY;

    model.powerReferenceBounds = cv::Rect2f(
        calibratedLeft,
        calibratedTop,
        calibratedRight - calibratedLeft,
        calibratedBottom - calibratedTop
    );
        

    model.bounds = model.powerReferenceBounds;
    constexpr float referenceAspectRatio = REF_H / REF_W;
    if (std::abs(h / w - referenceAspectRatio) <= 0.05f * referenceAspectRatio)
    {
        // Cue-ball center contact planes fitted in the portrait recording geometry.
        const float measuredLeft = x + 0.03363165f * w;
        const float measuredRight = x + 0.95295542f * w;
        const float measuredTop = y + 0.01471454f * h;
        model.bounds = cv::Rect2f(
            measuredLeft, measuredTop,
            measuredRight - measuredLeft, calibratedBottom - measuredTop);
    }

    model.ballRadius = ballRadius;
    model.pockets = pockets;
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
