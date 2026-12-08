#pragma once

#include <opencv2/opencv.hpp>
#include <optional>

namespace ReboundCalibration
{
    struct ContactBounds
    {
        cv::Rect2f measured;
        cv::Rect2f reference;
        cv::Rect2f legacyMeasured;
    };

    struct ReboundState
    {
        float firstCalibratedNormalY = 0.0f;
        bool firstHitLeftCushion = false;
        cv::Point2f previousNormal{};
        // Right-angle turns in a row up to the last straight rail (a side
        // rail then an end rail or the reverse); -1 after anything else.
        int cornerRun = -1;
    };

    ContactBounds contactBounds(const cv::Rect& tableRect);

    cv::Point2f adjustDirection(
        cv::Point2f reflectedDirection,
        cv::Point2f normal,
        int reboundIndex,
        const cv::Point2f* firstNormal,
        std::optional<float> shotPower,
        ReboundState& state,
        float sideSpin = 0.0f,
        bool cueBall = true);

    cv::Point2f applySideSpin(cv::Point2f outgoing, cv::Point2f normal, float sideSpin, int priorContacts);

    cv::Point2f adjustFirstObjectDirection(
        cv::Point2f reflectedDirection, cv::Point2f normal);

    std::optional<float> shotTravelDistance(
        const cv::Rect2f& powerReferenceBounds, std::optional<float> shotPower);

    float cushionTravelRetention();

    // The distance a ball still rolls after an impact leaves it `speedShare`
    // of the speed it arrived with, when it had `remaining` left to go:
    // the cue ball keeps sin(cut) of its speed, the struck ball takes
    // cos(cut). The distance comes from the measured cloth slowing, not
    // from kinetic energy.
    float travelAfterImpact(float remaining, float speedShare, const cv::Rect2f& powerReferenceBounds);

    // The speed, in pixels per second, of a ball that still had `remaining`
    // pixels to roll: the inverse of the cloth slowing above.
    float arrivalSpeed(float remaining, const cv::Rect2f& powerReferenceBounds);

    // The table height the slowing is measured in, from the power reference span.
    float tableHeight(const cv::Rect2f& powerReferenceBounds);

    std::optional<float> remainingVerticalTravel(
        const cv::Point2f& start,
        const cv::Point2f& direction,
        const cv::Point2f& normal,
        const cv::Rect2f& powerReferenceBounds,
        std::optional<float> shotPower);
}
