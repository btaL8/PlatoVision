#pragma once

// Time-stepped billiard physics for every ball on the table.
//
// Each ball carries a velocity and an angular velocity. On the cloth the
// contact point slides until the ball rolls (sliding friction), a rolling
// ball slows down (rolling resistance), and spin about the vertical axis
// decays. Rails and balls exchange impulses with restitution and friction
// that opposes the slip of the contact point, so side spin, follow and draw
// change rebounds and collisions, and the speed of the shot changes how far
// the ball slides before it rolls. All parameters are fitted to recorded
// ball paths (tools/tests/fit_ball_physics.cpp).
//
// Distances in the parameters are in table heights (the height of the
// detected table rectangle), so they do not depend on the capture size.

#include "TableGeometry.h"

#include <opencv2/core.hpp>

#include <array>
#include <vector>

struct BallPhysicsParams
{
    double slide = 1.2;           // Sliding friction deceleration, table heights/s^2.
    double roll = 0.25;           // Rolling resistance deceleration, table heights/s^2.
    double spinDecay = 0.5;       // Vertical-axis spin decay at the rim, table heights/s^2.
    double railRestitution = 0.9; // Rail restitution at zero approach speed.
    double railRestitutionDrop = 0.1; // Per table height/s of approach speed.
    double railFriction = 0.2;    // Rail friction impulse over normal impulse, at most.
    double railGrip = 2.0 / 7.0;  // Largest fraction of the rail contact slip removed.
    double ballRestitution = 0.95;
    double ballFriction = 0.05;   // Ball-ball friction impulse over normal impulse, at most.
    // Dial x to the side offset of the cue tip, ball radii. Negative: in the
    // recordings a right dial turns the rebound the way a left-side hit does
    // here (34 first rebounds: rail-parallel speed change over approach
    // speed, median -0.13 left, +0.02 center, +0.09 right).
    double sideTipScale = -0.5;
    double verticalTipScale = 0.5; // Dial y to the vertical offset of the cue tip.
    double damping = 0.0;         // Speed-proportional slowing, 1/s (a slow ball creeps).

    static constexpr int count = 12;
    std::array<double, count> values() const;
    static BallPhysicsParams from(const double* values);
    static const char* name(int index);
};

struct SimBall
{
    cv::Point2d position;
    cv::Point2d velocity;
    cv::Vec3d spin;     // Angular velocity, rad/s; x right, y down, z into the table.
    bool onTable = true;
};

struct SimEvent
{
    enum class Kind { Rail, Ball, Pocket } kind;
    double time;
    int ball;
    int other;          // Other ball, or the rail segment index.
    cv::Point2d position;
};

class BallSimulator
{
public:
    BallSimulator(const TableModel& table, double tableHeight, const BallPhysicsParams& params);

    // Angular velocity given by a cue hit with the dial tip (ball radii,
    // right and up positive) for a launch velocity in pixels per second.
    cv::Vec3d cueSpin(cv::Point2d velocity, cv::Point2f tip) const;

    // Advances the balls to each requested time (ascending, seconds from
    // the start) and records every ball's position; NaN after a pocket.
    void run(std::vector<SimBall>& balls, const std::vector<double>& times,
        std::vector<std::vector<cv::Point2d>>& positions, std::vector<SimEvent>* events = nullptr);

    // Runs until every ball stops or maxSeconds pass.
    double runToRest(std::vector<SimBall>& balls, double maxSeconds, std::vector<SimEvent>* events = nullptr);

    static constexpr double step = 1.0 / 1000.0;

private:
    void advance(std::vector<SimBall>& balls, double dt);
    void collide(std::vector<SimBall>& balls, double now, std::vector<SimEvent>* events);
    void railImpulse(SimBall& ball, cv::Point2d normal) const;
    void ballImpulse(SimBall& a, SimBall& b) const;
    bool moving(const SimBall& ball) const;

    TableModel table_;
    double height_ = 1.0;
    double radius_ = 1.0;
    BallPhysicsParams params_;
};
