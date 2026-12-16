#pragma once

#include "PhysicsEngine.h"
#include "PowerAdvisor.h"
#include "MotionTracker.h"
#include "PreciseAim.h"
#include "SpinIndicator.h"
#include "TurnIndicator.h"

#include <array>
#include <chrono>
#include <cstddef>
#include <map>
#include <optional>
#include <span>

class LivePhysicsCalibrator;
class ReboundLearning;

// Stages of TrajectoryPipeline::process, in order. Each frame records the
// time spent in the stages it reached.
enum class PipelineStage
{
    Table, Pockets, ShotPower, Track, Balls, CueRefine, Motion, Aim, Prediction, Drawing, Count
};

struct PipelineTimings
{
    std::array<double, static_cast<std::size_t>(PipelineStage::Count)> microseconds{};

    double& operator[](PipelineStage stage) { return microseconds[static_cast<std::size_t>(stage)]; }
    double operator[](PipelineStage stage) const { return microseconds[static_cast<std::size_t>(stage)]; }
    double total() const;
    static const char* name(PipelineStage stage);
};

struct LiveAnalysisStats
{
    PipelineTimings timings;
    cv::Rect tableRect{};
    std::size_t ballCount = 0;
    std::size_t pocketCount = 0;
    bool cueFound = false;
    // The cue ball was not seen clear on this frame and stays where it was
    // last seen clear and at rest (the game's ghost ball covers it).
    bool cueHeld = false;
    bool aimValid = false;
    float aimConfidence = 0.0f;
    // The aim was held by the cue stick or a long guide; otherwise the
    // preview is drawn fainter, since a short guide alone can be off by most
    // of a degree.
    bool aimSteady = false;
    bool struckHolds = true;    // the struck ball keeps its line when the readings slip (PowerAdvice::steady)
    // No steady aim was read on this frame; the last one, read moments ago
    // with the ball at this spot, is drawn (the game hides its guide and
    // stick between the release and the stroke).
    bool aimHeld = false;
    std::optional<cv::Point2f> measuredCue;
    float cueRadius = 0.0f;
    bool localCueTrack = false;
    bool geometryValid = false;
    // The lines are played in the game's own steps (GameSimulation.h): neither
    // the live learning nor a calibration profile changes them.
    bool gameSteps = false;
    bool predictionValid = false;
    // The aim was computed in parallel with ball detection from the previous
    // frame's cue ball, which this frame matched exactly.
    bool aimReused = false;
    std::optional<float> shotPower;
    float previewSideSpin = 0.0f;
    // The dial's up reading drawn with: follow above zero, draw below.
    float previewVerticalSpin = 0.0f;
    // Whose turn the player bar showed on this frame (TurnIndicator.h). It
    // is read on every frame with a media time and never changes the aim or
    // the drawn guide.
    TurnOwner turn = TurnOwner::Unknown;
    cv::Rect turnBox{};         // the badge or ring it was read from
    TimedCueMotion motion;
    // The detected aim and the drawn prediction, for offline checks.
    DetectedAim aim;
    PhysicsResult prediction;
    // The charges compared on the drawn aim and spin (PowerAdvisor.h).
    PowerAdvice powerAdvice;
};

class TrajectoryPipeline
{
public:
    using Clock = std::chrono::steady_clock;
    explicit TrajectoryPipeline(LivePhysicsCalibrator* calibration = nullptr)
        : calibration_(calibration) {}

    static std::optional<float> readShotPower(const cv::Mat& frame, const cv::Rect& tableRect);

    // Where the game's charge bar lies for a table: readShotPower reads the
    // marker in the column at centerX, row by row down from topY. Charge 0 is
    // the top row and 1 the bottom one of the bar's 308 rows.
    struct PowerBar
    {
        static constexpr int rows = 308;
        float centerX = 0.0f, topY = 0.0f, scaleX = 0.0f, scaleY = 0.0f;
        bool valid = false;
        float y(float power) const { return topY + power * (rows - 1) * scaleY; }
    };
    static PowerBar powerBar(const cv::Rect& tableRect);

    // While aiming, start aim detection alongside ball detection using the
    // last cue-ball measurement. The result is used only when this frame
    // measures the same table, cue center and radius, so it is identical to
    // a serial detection. Enabled by default.
    void setParallelAim(bool enabled) { parallelAim_ = enabled; }

    // Draw the cue ball's rebounds with what live play has taught
    // (LiveLearning.h). The learning must outlive the pipeline's use of it and
    // change only between process calls on the same thread.
    void setReboundLearning(const ReboundLearning* learned) { learned_ = learned; }

    LiveAnalysisStats process(cv::Mat& frame, Clock::time_point captured = Clock::now(),
        std::optional<std::chrono::microseconds> mediaTime = std::nullopt);

private:
    struct AimInput
    {
        cv::Rect table;
        cv::Point2f center;
        float radius = 0.0f;

        bool operator==(const AimInput&) const = default;
    };

    struct Sample
    {
        cv::Rect tableRect;
        cv::Point2f center;
        cv::Point2f direction;
        std::optional<float> power;
        float sideSpin;
        float verticalSpin;
        Clock::time_point time;
    };

    PhysicsResult predictCue(
        const cv::Rect& tableRect,
        const TableModel& table,
        const std::vector<DetectedBall>& balls,
        const DetectedBall& cue,
        const DetectedAim& aim,
        std::optional<float> power,
        Clock::time_point captured,
        const LivePhysicsProfile* profile, float sideSpin, float verticalSpin);

    bool drawPrediction(
        cv::Mat& frame,
        const cv::Rect& tableRect,
        const TableModel& table,
        const PhysicsResult& prediction,
        bool steadyAim,
        bool struckHolds);

    bool drawPath(
        cv::Mat& frame,
        const cv::Rect& tableRect,
        const TableModel& table,
        std::span<const TrajectorySegment> path,
        bool target,
        bool steadyAim);

    // Ring the pocket a drawn path ends in, outside the ring already drawn
    // around `inside`. Returns the ringed pocket.
    // Mark the charge comparison: the room between the jaws and where the
    // struck ball crosses it at the charge now held, the best charge and its
    // range beside the charge bar, and «عدّل التصويب» or «ثقة منخفضة».
    void drawPowerAdvice(cv::Mat& frame, const cv::Rect& tableRect, const TableModel& table,
        const PowerAdvice& advice);

    const DetectedPocket* drawPocketRing(
        cv::Mat& frame,
        const cv::Rect& tableRect,
        const TableModel& table,
        std::span<const TrajectorySegment> path,
        const std::array<int, 3>& color,
        const DetectedPocket* inside);

    BallDetector ballDetector_;
    PocketDetector pocketDetector_;
    TableGeometry tableGeometry_;
    AimDetector aimDetector_;
    PhysicsEngine physicsEngine_;
    MotionTracker motionTracker_;
    LivePhysicsCalibrator* calibration_;
    const ReboundLearning* learned_ = nullptr;
    cv::Rect motionTable_;
    cv::Rect lastTableRect_;
    std::optional<AimInput> lastAimInput_;
    bool parallelAim_ = true;
    std::optional<DetectedBall> movingCue_;
    // The cue ball as last seen clear and at rest: as found, as refined, and
    // its motion center. Kept while the game's ghost ball covers it.
    struct RestingCue
    {
        cv::Rect table;
        DetectedBall found;
        DetectedBall refined;
        cv::Point2f motionCenter;
        cv::Point2f outline;
    };
    std::optional<RestingCue> restingCue_;
    // The last steady aim, the cue ball's spot and time it was read at, and
    // the power read with it.
    struct SteadyAim
    {
        cv::Rect table;
        cv::Point2f center;
        DetectedAim aim;
        Clock::time_point time;
        std::optional<float> power;
    };
    std::optional<SteadyAim> steadyAim_;
    // Resting balls' centers as PreciseAim::ballCenter reads them, by the spot
    // the ball detector finds each at. A resting ball is read again only once
    // a second, and at most three are read on one frame.
    struct PlacedBall
    {
        cv::Point2f found;
        std::optional<cv::Point2f> center;
        Clock::time_point read, seen;
        bool cueBall = false;
        int reads = 0;                  // readings `center` is the mean of
        bool tried = false;             // its rim has been looked at
    };
    PlacedBall placeBall(const cv::Mat& frame, cv::Point2f found, float radius, bool cueBall,
        Clock::time_point time, std::span<const PreciseAim::CoveredArc> covered, int& readsLeft);
    std::vector<PlacedBall> placedBalls_;
    PreciseAim::AimHold aimHold_;
    void readPrecisely(const cv::Mat& frame, const DetectedAim& detected, DetectedAim& aim,
        std::vector<DetectedBall>& balls, DetectedBall& cue, const TableModel& table, Clock::time_point time,
        bool charged);
    std::chrono::microseconds lastTrackTime_{}, lastFullTime_{};
    std::optional<Sample> previous_;
    SpinIndicatorHistory previewDial_;
    cv::Rect dialTable_;
    cv::Mat opacityMask_;
    cv::Mat haloMask_;
    PowerAdvisor powerAdvisor_;
    bool struckHolds_ = true;
    // Rendered labels by text and height.
    std::map<std::pair<std::wstring, int>, cv::Mat> labels_;
};
