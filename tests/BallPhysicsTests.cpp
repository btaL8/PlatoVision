#include "Test.h"

#include "BallPhysics.h"

namespace
{
    constexpr double height = 1000.0;
    constexpr float radius = 13.0f;

    // A table with straight rails and no pockets.
    TableModel openTable()
    {
        TableModel table;
        table.ballRadius = radius;
        table.bounds = {0, 0, 500, 1000};
        table.cushions = {
            {{0, 0}, {0, 1000}, {1, 0}},
            {{500, 0}, {500, 1000}, {-1, 0}},
            {{0, 0}, {500, 0}, {0, 1}},
            {{0, 1000}, {500, 1000}, {0, -1}},
        };
        table.valid = true;
        return table;
    }

    BallPhysicsParams frictionless()
    {
        BallPhysicsParams p;
        p.slide = 0.0; p.roll = 0.0; p.spinDecay = 0.0;
        p.railRestitution = 1.0; p.railRestitutionDrop = 0.0; p.railFriction = 0.0;
        p.ballRestitution = 1.0; p.ballFriction = 0.0;
        return p;
    }

    double angleFromNormal(cv::Point2d v, cv::Point2d normal)
    {
        const cv::Point2d tangent(normal.y, -normal.x);
        return std::atan2(std::abs(v.dot(tangent)), std::abs(v.dot(normal))) * 180.0 / CV_PI;
    }
}

TEST(ball_physics_stun_shot_rolls_at_five_sevenths)
{
    // A ball struck at center slides, and rolls at 5/7 of its speed.
    BallPhysicsParams p;
    p.roll = 0.0;
    BallSimulator sim(openTable(), height, p);
    std::vector<SimBall> balls{{{250, 900}, {0, -700}, {}}};
    std::vector<std::vector<cv::Point2d>> out;
    sim.run(balls, {0.5}, out);
    CHECK_NEAR(balls[0].velocity.y, -500.0, 1e-6);
    CHECK_NEAR(balls[0].spin[0], -500.0 / radius, 1e-6);
}

TEST(ball_physics_rolling_ball_stops_at_v2_over_2a)
{
    BallPhysicsParams p;
    BallSimulator sim(openTable(), height, p);
    const double v = 400.0;
    std::vector<SimBall> balls{{{250, 900}, {0, -v}, {-v / radius, 0, 0}}};
    sim.runToRest(balls, 10.0);
    CHECK_NEAR(900.0 - balls[0].position.y, v * v / (2.0 * p.roll * height), 0.5);
}

TEST(ball_physics_damping_alone_stops_at_v_over_k)
{
    // Slowing in proportion to speed: v(t) = v0 exp(-k t), so the ball
    // covers v0 / k.
    BallPhysicsParams p;
    p.roll = 0.0;
    p.damping = 1.5;
    BallSimulator sim(openTable(), height, p);
    const double v = 300.0;
    std::vector<SimBall> balls{{{250, 900}, {0, -v}, {-v / radius, 0, 0}}};
    sim.runToRest(balls, 20.0);
    CHECK_NEAR(900.0 - balls[0].position.y, v / p.damping, 1.0);
}

TEST(ball_physics_frictionless_rail_mirrors)
{
    BallSimulator sim(openTable(), height, frictionless());
    std::vector<SimBall> balls{{{100, 500}, {-300, -200}, {}}};
    std::vector<std::vector<cv::Point2d>> out;
    sim.run(balls, {1.0}, out);
    CHECK_NEAR(balls[0].velocity.x, 300.0, 1e-9);
    CHECK_NEAR(balls[0].velocity.y, -200.0, 1e-9);
}

TEST(ball_physics_side_spin_turns_the_rebound_both_ways)
{
    BallPhysicsParams p = frictionless();
    p.railFriction = 0.2;
    BallSimulator sim(openTable(), height, p);
    double angles[3];
    int k = 0;
    for (const float side : {-0.6f, 0.0f, 0.6f})
    {
        const cv::Point2d v(-400, -300);
        std::vector<SimBall> balls{{{60, 500}, v, sim.cueSpin(v, {side, 0})}};
        std::vector<std::vector<cv::Point2d>> out;
        std::vector<SimEvent> events;
        sim.run(balls, {0.3}, out, &events);
        CHECK(!events.empty() && events.front().kind == SimEvent::Kind::Rail);
        angles[k++] = angleFromNormal(balls[0].velocity, {1, 0});
    }
    // Opposite spins move the rebound to opposite sides of the spin-free one.
    CHECK((angles[0] - angles[1]) * (angles[2] - angles[1]) < 0.0);
    CHECK(std::abs(angles[0] - angles[1]) > 1.0);
}

TEST(ball_physics_head_on_collision_stops_the_cue_ball)
{
    BallSimulator sim(openTable(), height, frictionless());
    std::vector<SimBall> balls{{{250, 700}, {0, -500}, {}}, {{250, 500}, {}, {}}};
    std::vector<std::vector<cv::Point2d>> out;
    std::vector<SimEvent> events;
    sim.run(balls, {0.5}, out, &events);
    CHECK(!events.empty() && events.front().kind == SimEvent::Kind::Ball);
    CHECK_NEAR(balls[0].velocity.y, 0.0, 1e-9);
    CHECK_NEAR(balls[1].velocity.y, -500.0, 1e-9);
    // The contact happened when the centers were two radii apart.
    CHECK_NEAR(events.front().time, (200.0 - 2.0 * radius) / 500.0, 1e-9);
}

TEST(ball_physics_cut_shot_throws_the_object_ball)
{
    // Friction between the balls pushes the object ball off the line of
    // centers toward the cue ball's direction (collision-induced throw).
    BallPhysicsParams p = frictionless();
    p.ballFriction = 0.06;
    BallSimulator sim(openTable(), height, p);
    const cv::Point2d object(250, 500);
    const cv::Point2d contactOffset(radius, 2.0 * radius * std::cos(CV_PI / 6)); // 30 degree cut.
    std::vector<SimBall> balls{{object + contactOffset + cv::Point2d(0, 100), {0, -600}, {}}, {object, {}, {}}};
    std::vector<std::vector<cv::Point2d>> out;
    sim.run(balls, {0.4}, out);
    const cv::Point2d line = object - (object + contactOffset);
    const double lineAngle = std::atan2(line.y, line.x), moved = std::atan2(balls[1].velocity.y, balls[1].velocity.x);
    // Thrown toward the cue ball's travel (up the table, negative y): a
    // positive, small angle.
    CHECK(std::abs(moved - lineAngle) * 180.0 / CV_PI > 0.5);
    CHECK(std::abs(moved - lineAngle) * 180.0 / CV_PI < 6.0);
}
