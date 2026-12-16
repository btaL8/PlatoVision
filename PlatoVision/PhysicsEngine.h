#pragma once

#include <opencv2/opencv.hpp>
#include <optional>
#include <vector>

#include "BallDetector.h"
#include "TableGeometry.h"
#include "AimDetector.h"

enum class CollisionType
{
    None,
    Ball,
    Cushion,
    Pocket,
    Rest,
    Bend        // the path curves on here (follow, draw); nothing is met
};

struct PhysicsCollision
{
    CollisionType type = CollisionType::None;
    cv::Point2f position{};
    cv::Point2f normal{};
    float distance = 0.0f;
    int objectIndex = -1;
    bool valid = false;
};

struct TrajectorySegment
{
    cv::Point2f start{};
    cv::Point2f end{};
    CollisionType endType = CollisionType::None;
    cv::Point2f contactNormal{};
};

struct PhysicsResult
{
    std::vector<TrajectorySegment> cuePath;
    std::vector<TrajectorySegment> objectPath;
    PhysicsCollision firstCollision;
    cv::Point2f ghostBall{};
    bool ghostBallValid = false;
    bool valid = false;
};

enum class PredictionScope
{
    Full,
    CueCushions,
    CueBall,
    CueAndObject,
    Object          // CueAndObject, with the cue ball's way only up to the ball it strikes
};

class ReboundLearning;

class PhysicsEngine
{
public:
    // `learned` turns the cue ball's rail rebounds, before it meets another
    // ball, by what live play has taught (LiveLearning.h).
    PhysicsResult predict(
        const TableModel& table,
        const std::vector<DetectedBall>& balls,
        const DetectedAim& aim,
        std::optional<float> shotPower = std::nullopt,
        PredictionScope scope = PredictionScope::Full,
        const LivePhysicsProfile* profile = nullptr,
        float sideSpin = 0.0f,
        const ReboundLearning* learned = nullptr,
        // The dial's up reading: follow above zero, draw below.
        float verticalSpin = 0.0f
    );
};
