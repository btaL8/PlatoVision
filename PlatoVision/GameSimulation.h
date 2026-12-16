#pragma once

#include "PhysicsEngine.h"

#include <optional>
#include <vector>

// The game's own motion of the balls. The game moves them in fixed steps, 90
// a second, and looks for contacts at the end of a step:
//   - each step a ball goes on by its speed, then loses 0.66% of it (fast) to
//     1% (slow);
//   - a ball whose center is past a cushion's contact line at the end of a
//     step turns there, from where it is. How deep it turns is therefore
//     where the step happened to end, not noise;
//   - two balls turn at the end of the first step that leaves their centers
//     closer than the contact distance. Only a stroke whose first event is a
//     ball turns at the touch itself;
//   - balls meet without friction; a cushion rubs the ball and its side spin.
// So the start, the aim, the charge and the dial set the whole path. Read on
// the tracked cue ball of owner strokes of MatchLogs قيم-0001..0047 (0039 left
// out): whole paths over three rails and 440 steps lie within a pixel
// (docs/collab/meetings/2026-12-16-fixed-step-game.md).
namespace GameSimulation
{
    // One event on a ball's path, where the ball was when it happened.
    struct Event
    {
        CollisionType type = CollisionType::None;
        cv::Point2f position{};
        cv::Point2f normal{};       // of the cushion, or from the other ball to this one
        int objectIndex = -1;       // the other ball, or the pocket
        int step = 0;
    };

    struct BallPath
    {
        cv::Point2f start{};
        std::vector<Event> events;
    };

    struct Stroke
    {
        BallPath cue;
        BallPath object;            // empty when the cue ball meets no ball
        int objectIndex = -1;
        cv::Point2f incoming{};     // the cue ball's unit direction into the struck ball
        bool straight = false;      // a ball is the first thing in the stroke's way
    };

    // The cue ball's first step for a charge reading, in pixels on the
    // 698 x 1360 reference table.
    float launchStep(float charge);

    // False when the table has no contact lines of the game's (an unknown
    // table shape), or the stroke has no charge.
    bool covers(const TableModel& table, std::optional<float> charge);

    // Both balls' paths until each goes into a pocket, stops, meets another
    // ball or reaches one rail more than `maxCushions` (the cue ball, until
    // it meets a ball, two rails more). Without `cueAfter` the cue ball is not
    // followed past the ball it strikes. `balls[cueIndex]` is struck
    // along `direction` (a unit vector).
    Stroke play(const TableModel& table, const std::vector<DetectedBall>& balls, int cueIndex,
        cv::Point2f direction, float charge, float sideSpin, float verticalSpin, int maxCushions, bool cueAfter = true);
}
