#pragma once

#include "TableGeometry.h"
#include "PocketDetector.h"

#include <opencv2/opencv.hpp>
#include <vector>

namespace testing
{
    // The portrait table rectangle of the recording used for calibration.
    inline cv::Rect referenceRect()
    {
        return {191, 638, 697, 1360};
    }

    inline std::vector<DetectedPocket> referencePockets(const cv::Rect& rect = referenceRect())
    {
        const float x = static_cast<float>(rect.x), y = static_cast<float>(rect.y);
        const float w = static_cast<float>(rect.width), h = static_cast<float>(rect.height);
        const float shortSide = (std::min)(w, h);
        const float corner = 0.058f * shortSide, middle = 0.049f * shortSide;
        return {
            {{x, y}, corner, 1}, {{x + w, y}, corner, 1},
            {{x, y + h}, corner, 1}, {{x + w, y + h}, corner, 1},
            {{x, y + 0.5f * h}, middle, 1}, {{x + w, y + 0.5f * h}, middle, 1}};
    }

    struct SyntheticScene
    {
        cv::Mat frame;
        cv::Point2f cue;
        float radius = 0.0f;
        cv::Point2f aim;
    };

    struct SceneOptions
    {
        float guideLength = 14.0f;      // in ball radii from the cue ball center
        float guideErrorDegrees = 0.0f; // the guide is drawn this far off the aim
        bool stick = false;             // draw the cue stick behind the ball on the aim
        float cueRadius = 0.0f;         // drawn cue ball radius; 0 draws it at scene.radius
    };

    // Render a simplified portrait table: dark rails, green felt, black
    // pockets, a white cue ball with an anti-aliased white guide and one
    // red object ball, and optionally the cue stick.
    inline SyntheticScene renderScene(cv::Point2f cue, float aimDegreesFromDown,
        cv::Point2f objectBall, bool guide = true, const SceneOptions& options = {})
    {
        constexpr int shift = 4;
        constexpr float scale = 1 << shift;
        const auto fixed = [](cv::Point2f p)
        { return cv::Point(cvRound(p.x * scale), cvRound(p.y * scale)); };

        SyntheticScene scene;
        scene.frame = cv::Mat(2400, 1080, CV_8UC3, cv::Scalar(40, 70, 110));
        const auto rect = referenceRect();
        cv::rectangle(scene.frame, rect, cv::Scalar(40, 140, 30), cv::FILLED);
        for (const auto& pocket : referencePockets(rect))
        {
            const cv::Point2f inward(
                pocket.center.x < rect.x + 1 ? 8.0f : (pocket.center.x > rect.x + rect.width - 1 ? -8.0f : 0.0f),
                pocket.center.y < rect.y + 1 ? 8.0f : (pocket.center.y > rect.y + rect.height - 1 ? -8.0f : 0.0f));
            cv::circle(scene.frame, fixed(pocket.center + inward), cvRound(pocket.radius * scale),
                cv::Scalar(8, 8, 8), cv::FILLED, cv::LINE_AA, shift);
        }

        scene.radius = 0.028f * rect.width;
        scene.cue = cue;
        const double angle = aimDegreesFromDown * CV_PI / 180.0;
        scene.aim = cv::Point2f(static_cast<float>(std::sin(angle)), static_cast<float>(std::cos(angle)));
        const double guideAngle = (aimDegreesFromDown + options.guideErrorDegrees) * CV_PI / 180.0;
        const cv::Point2f guideDirection(static_cast<float>(std::sin(guideAngle)),
            static_cast<float>(std::cos(guideAngle)));
        if (guide)
            cv::line(scene.frame, fixed(cue + guideDirection * (1.3f * scene.radius)),
                fixed(cue + guideDirection * (options.guideLength * scene.radius)),
                cv::Scalar(235, 240, 235), 2, cv::LINE_AA, shift);
        if (options.stick)
        {
            // A brown stick, 0.8 radii wide, from 2 to 30 radii behind the ball.
            const cv::Point2f across(-scene.aim.y, scene.aim.x);
            const float half = 0.4f * scene.radius;
            const cv::Point2f nearEnd = cue - scene.aim * (2.0f * scene.radius);
            const cv::Point2f farEnd = cue - scene.aim * (30.0f * scene.radius);
            const std::vector<cv::Point> outline{fixed(nearEnd + across * half), fixed(farEnd + across * half),
                fixed(farEnd - across * half), fixed(nearEnd - across * half)};
            cv::fillConvexPoly(scene.frame, outline, cv::Scalar(40, 70, 110), cv::LINE_AA, shift);
        }
        cv::circle(scene.frame, fixed(objectBall), cvRound(scene.radius * scale),
            cv::Scalar(30, 30, 200), cv::FILLED, cv::LINE_AA, shift);
        const float cueRadius = options.cueRadius > 0.0f ? options.cueRadius : scene.radius;
        cv::circle(scene.frame, fixed(cue), cvRound(cueRadius * scale),
            cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, shift);
        return scene;
    }
}

// The felt and pockets of every recorded game.
inline TableModel recordedTable(cv::Rect felt = {190, 638, 698, 1360})
{
    const float s = felt.height / 1360.0f, x = static_cast<float>(felt.x) - 190.0f * s, y = felt.y - 638.0f * s;
    std::vector<DetectedPocket> pockets;
    for (const auto& p : std::vector<cv::Vec3f>{{199.43f, 644.34f, 40.83f}, {878.00f, 644.35f, 40.84f},
            {199.45f, 1988.26f, 40.78f}, {878.03f, 1988.29f, 40.86f}, {180.65f, 1316.22f, 34.76f},
            {896.82f, 1316.15f, 34.85f}})
        pockets.push_back({{x + p[0] * s, y + p[1] * s}, p[2] * s, 1.0f});
    return TableGeometry{}.build(felt, pockets, 20.4f * s);
}
