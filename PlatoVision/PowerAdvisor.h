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
    // The share of slightly different aims, charges and ball positions, as far
    // off as the readings are, that put the struck ball into this pocket;
    // below 0: not worked out.
    float chance = -1.0f;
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
// Where the game's own steps are played (GameSimulation.h) the chance decides
// instead: of 279 owner strokes, the struck ball went into the pocket in 98 of
// 121 at 0.6 or more, 13 of 33 from 0.2 to 0.6 and 7 of 35 under 0.2.
bool confidentEntry(const PocketEntry& entry, float ballRadius);

struct PowerSample
{
    float power = 0.0f;
    PocketEntry entry;          // with the aim a little off, a different way for each sample
    float chance = 0.0f;        // the share of the charges within 0.025 that go into the advice's pocket
};

struct PowerAdvice
{
    bool valid = false;           // the cue ball meets a struck ball
    int pocket = -1;              // the pocket the advice is for
    std::vector<PowerSample> samples;
    PocketEntry current;          // the struck ball at the charge now held, against `pocket`
    std::optional<float> best;    // the charge most likely to send the ball into `pocket`
    float low = 0.0f, high = 0.0f; // the charges around `best` that still mostly go in
    bool adjustAim = false;       // no charge puts the struck ball in a pocket
    bool lowConfidence = false;   // the best charge is not a confident entry
    // The share of slightly different aims, charges and ball positions that
    // send the struck ball within 8 degrees of the drawn line. Under
    // PowerAdvisor::holds the stroke is sensitive: a launch a few tenths of a
    // percent apart, which nothing on the screen shows, can turn the struck
    // ball at another step and send it elsewhere.
    float steady = 1.0f;
};

// Compares the charges of the bar on the same aim and spin. The game turns a
// ball at the end of a step, so after a rail a charge 0.3 % apart can send the
// struck ball elsewhere: a charge is judged with those around it, each played
// with the aim a little off, and the best one is in the middle of the widest
// run that goes in most often. The comparison is kept while the aim trembles
// by no more than its reading does and all else stays the same, so pulling
// the charge costs the predictions of the charge now held.
class PowerAdvisor
{
public:
    static constexpr float step = 0.0125f;        // compared charges: from 4 steps up, and the full pull
    static constexpr float fullCharge = 0.9805f;  // where the bar ends
    static constexpr float confidentChance = 0.6f;
    // PowerAdvice::steady of a line that holds, and of one that holds again
    // once it did not. A warning, not a verdict: of 301 owner strokes 14 of the
    // 26 drawn over 10 degrees off or to another ball were under it, and 22 of
    // the 218 within 2 degrees (13 and 24 to 26 on matches left out of the
    // choice; with the sizes and bound before it 10 and 42).
    static constexpr float holds = 0.80f, holdsAgain = 0.88f;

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
        // The same but for an aim within its reading's tremble.
        bool near(const Inputs& other) const;
    };

    PhysicsEngine engine_;
    std::optional<Inputs> inputs_;
    std::optional<Inputs> heldInputs_;
    std::optional<std::optional<float>> current_;
    std::vector<int> fullPockets_;    // where the struck ball goes at full pull, the aim off each way
    std::optional<PowerSample> checked_;   // the best charge, played again with every reading off
    int checkedPocket_ = -1;
    PowerAdvice advice_;
};
