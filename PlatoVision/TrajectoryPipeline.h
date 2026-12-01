#pragma once

#include "PhysicsEngine.h"
#include "MotionTracker.h"
#include "SpinIndicator.h"

#include <chrono>
#include <cstddef>
#include <optional>
#include <span>

class LivePhysicsCalibrator;

struct LiveAnalysisStats
{
    cv::Rect tableRect{};
    std::size_t ballCount = 0;
    std::size_t pocketCount = 0;
    bool cueFound = false;
    bool aimValid = false;
    float aimConfidence = 0.0f;
    std::optional<cv::Point2f> measuredCue;
    bool localCueTrack = false;
    bool geometryValid = false;
    bool predictionValid = false;
    std::optional<float> shotPower;
    float previewSideSpin = 0.0f;
    TimedCueMotion motion;
};

class TrajectoryPipeline
{
public:
    using Clock = std::chrono::steady_clock;
    explicit TrajectoryPipeline(LivePhysicsCalibrator* calibration = nullptr)
        : calibration_(calibration) {}

    static std::optional<float> readShotPower(const cv::Mat& frame, const cv::Rect& tableRect);

    LiveAnalysisStats process(cv::Mat& frame, Clock::time_point captured = Clock::now(),
        std::optional<std::chrono::microseconds> mediaTime = std::nullopt);

private:
    struct Sample
    {
        cv::Rect tableRect;
        cv::Point2f center;
        cv::Point2f direction;
        std::optional<float> power;
        float sideSpin;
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
        const LivePhysicsProfile* profile, float sideSpin);

    bool drawPrediction(
        cv::Mat& frame,
        const cv::Rect& tableRect,
        const TableModel& table,
        const PhysicsResult& prediction);

    bool drawPath(
        cv::Mat& frame,
        const cv::Rect& tableRect,
        const TableModel& table,
        std::span<const TrajectorySegment> path,
        bool target);

    BallDetector ballDetector_;
    PocketDetector pocketDetector_;
    TableGeometry tableGeometry_;
    AimDetector aimDetector_;
    PhysicsEngine physicsEngine_;
    MotionTracker motionTracker_;
    LivePhysicsCalibrator* calibration_;
    cv::Rect motionTable_;
    cv::Rect lastTableRect_;
    std::optional<DetectedBall> movingCue_;
    std::chrono::microseconds lastTrackTime_{}, lastFullTime_{};
    std::optional<Sample> previous_;
    SpinIndicatorHistory previewDial_;
    cv::Rect dialTable_;
    cv::Mat opacityMask_;
};
