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
        // The cue ball's side spin as the speed its surface slides along a
        // cushion's tangent, in units of the ball's speed (cueRebound): for
        // the stroke as struck, and for the same stroke at the dial's center.
        std::optional<float> cueSpin;
        float cueSpinWithoutDial = 0.0f;
    };

    struct CueRebound
    {
        cv::Point2f direction;
        // The same contact for the stroke struck without side spin.
        cv::Point2f withoutSpin;
        // The speed out of the rail as a share of the speed into it.
        float speedShare = 1.0f;
    };

    // The cue ball's rebound off a cushion as friction at the contact: the
    // cushion returns `RESTITUTION` of the speed into it and rubs the ball
    // along it until its surface stops sliding there, by at most `FRICTION`
    // of that speed. The side spin is what slides the surface besides the
    // ball's own motion; the rubbing changes it, and it goes on to the next
    // rail. `incoming` is the unit direction into the rail, `normal` points
    // into the table, `sideSpin` is the dial reading of the stroke.
    CueRebound cueRebound(cv::Point2f incoming, cv::Point2f normal, float sideSpin, ReboundState& state);

    // The cue ball's first rail, before any ball, struck with follow
    // (`verticalSpin` > 0, the dial's up reading) or draw (< 0): `out`, the
    // friction law's direction off the rail, turned wider for follow and
    // narrower for draw, where that was measured; elsewhere `out` unchanged.
    cv::Point2f followAtFirstRail(cv::Point2f out, cv::Point2f incoming, cv::Point2f normal,
        float sideSpin, float verticalSpin, std::optional<float> shotPower);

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

    // The distance the cue ball still rolls after a rail that left it
    // `speedShare` of its speed (CueRebound::speedShare).
    float travelAfterCushion(float remaining, float speedShare, const cv::Rect2f& powerReferenceBounds);

    // The speed, in pixels per second, of a ball that still had `remaining`
    // pixels to roll: the inverse of the cloth slowing above.
    float arrivalSpeed(float remaining, const cv::Rect2f& powerReferenceBounds);

    // The table height the slowing is measured in, from the power reference span.
    float tableHeight(const cv::Rect2f& powerReferenceBounds);

    // How far past the rail line the cue ball's center turns, in pixels, when
    // it comes into the rail at `normalSpeed` pixels per second (the speed
    // along the rail's normal); negative is before the line.
    float contactDepth(float normalSpeed, const cv::Rect2f& powerReferenceBounds);

    std::optional<float> remainingVerticalTravel(
        const cv::Point2f& start,
        const cv::Point2f& direction,
        const cv::Point2f& normal,
        const cv::Rect2f& powerReferenceBounds,
        std::optional<float> shotPower);
}
