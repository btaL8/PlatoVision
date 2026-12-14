#pragma once

#include "PhysicsEngine.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <vector>

class ReboundLearning;

// How a predicted struck ball meets one pocket.
struct PocketEntry
{
    int pocket = -1;              // index in TableModel::pockets; -1: none
    bool entered = false;         // the path ends in this pocket
    cv::Point2f mouth{};          // where the ball's center crosses the pocket's mouth
    cv::Point2f across{};         // unit vector across the mouth, perpendicular to the way in
    float offset = 0.0f;          // the ball's center from the pocket's center along `across`, px
    float marginPixels = 0.0f;    // pocket radius less |offset|: room left before the jaws for this ball
    float marginDegrees = 0.0f;   // that room seen from where the struck ball starts, along its path
    float pathLength = 0.0f;      // the struck ball's path up to the mouth, px
    bool bank = false;            // a rail before the pocket
    int cueRails = 0;             // rails the cue ball met before the struck ball
    bool spin = false;            // the stroke carries side or vertical spin from the dial
};

// The struck ball's path against `pocket`, or against the pocket it ends in
// when `pocket` is negative. The engine takes a ball into a pocket when its
// center passes within the pocket's radius of the pocket's center, so the
// margin is measured for the ball's center against that radius.
PocketEntry pocketEntry(const PhysicsResult& prediction, const TableModel& table, int pocket = -1);

// An entry recorded owner strokes mostly made: of MatchLogs قيم-0001..0037,
// 61 of 83 drawn into a pocket with at least 1 degree to spare, a struck-ball
// path of at most 24.5 radii (500 px at 20.4), no rail before the pocket and
// at most two cue rails before the contact; 11 of 51 other drawn entries.
// Without spin on the dial: lines drawn into a pocket with spin went in 5 of
// 22 times in قيم-0001..0025, without 54 of 91 (0026..0037 had 2 with spin).
// The limits were read from the same strokes.
bool confidentEntry(const PocketEntry& entry, float ballRadius);

struct PowerSample
{
    float power = 0.0f;
    PocketEntry entry;
};

struct PowerAdvice
{
    bool valid = false;           // the cue ball meets a struck ball
    int pocket = -1;              // the pocket the advice is for
    std::vector<PowerSample> samples;
    PocketEntry current;          // the struck ball at the charge now held, against `pocket`
    std::optional<float> best;    // the charge with the most room into `pocket`
    float low = 0.0f, high = 0.0f; // the charges around `best` that keep at least 1 degree of room
    bool adjustAim = false;       // no charge puts the struck ball in a pocket
    bool lowConfidence = false;   // the best charge is not a confident entry
};

// Compares the charges of the bar on the same aim and spin: where the struck
// ball crosses each pocket's mouth, the charge with the most room from the
// jaws and the range around it. The comparison is kept while the aim, spin,
// balls, pockets and what the live learning has learned stay the same, so
// pulling the charge costs one prediction.
class PowerAdvisor
{
public:
    static constexpr float step = 0.025f;   // compared charges: step, 2 step, ..., 1

    const PowerAdvice& advise(
        const TableModel& table,
        const std::vector<DetectedBall>& balls,
        const DetectedAim& aim,
        std::optional<float> current,
        const std::shared_ptr<const LivePhysicsProfile>& profile = nullptr,
        float sideSpin = 0.0f,
        const ReboundLearning* learned = nullptr,
        float verticalSpin = 0.0f);

private:
    struct Inputs
    {
        cv::Rect2f bounds;
        float ballRadius = 0.0f;
        std::vector<cv::Vec3f> pockets;   // center and radius
        std::vector<cv::Vec3f> balls;     // center, and 1 for the cue ball
        cv::Point2f start, direction;
        float sideSpin = 0.0f, verticalSpin = 0.0f;
        // Held, so that a profile loaded later cannot take its place in memory.
        std::shared_ptr<const LivePhysicsProfile> profile;
        const ReboundLearning* learned = nullptr;
        std::uint64_t learnedRevision = 0;
        bool operator==(const Inputs&) const = default;
    };

    PhysicsEngine engine_;
    std::optional<Inputs> inputs_;
    std::optional<std::optional<float>> current_;
    PowerAdvice advice_;
};
