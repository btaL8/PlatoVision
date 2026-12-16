// Owner strokes of the recorded matches, played back by the engine from what
// is read before the stroke: the cue ball's start and aim fitted on its
// track, the charge and the dial as read. The points are where the tracked
// balls were seen afterwards.
#include "GameSimulation.h"
#include "PhysicsEngine.h"
#include "Test.h"
#include "TestTable.h"
#include "TrajectoryValidator.h"

#include <algorithm>
#include <vector>

namespace
{
    DetectedBall ballAt(float x, float y, bool cue = false, float radius = 20.4f)
    {
        DetectedBall ball;
        ball.center = {x, y};
        ball.radius = radius;
        ball.confidence = 1.0f;
        ball.isCueBall = cue;
        return ball;
    }

    PhysicsResult strike(const TableModel& table, const std::vector<DetectedBall>& balls, cv::Point2f direction,
        std::optional<float> charge, float side = 0.0091f, float up = -0.0063f)
    {
        DetectedAim aim;
        aim.start = balls.front().center;
        aim.direction = direction;
        aim.end = aim.start + direction * 300.0f;
        aim.confidence = 1.0f;
        aim.valid = true;
        return PhysicsEngine{}.predict(table, balls, aim, charge, PredictionScope::CueAndObject, nullptr, side, nullptr, up);
    }

    double distanceTo(const std::vector<TrajectorySegment>& path, cv::Point2f p)
    {
        double best = 1e9;
        for (const auto& leg : path)
        {
            const cv::Point2d way = leg.end - leg.start, off = p - leg.start;
            const double along = std::clamp(off.dot(way) / (std::max)(way.dot(way), 1e-9), 0.0, 1.0);
            best = (std::min)(best, cv::norm(off - way * along));
        }
        return best;
    }

    double degreesApart(cv::Point2f a, cv::Point2f b)
    {
        return std::abs(TrajectoryValidator::signedDirectionError(a, b));
    }

    int rails(const std::vector<TrajectorySegment>& path)
    {
        return static_cast<int>(std::count_if(path.begin(), path.end(),
            [](const auto& leg) { return leg.endType == CollisionType::Cushion; }));
    }
}

// Three rails with side spin, then a ball, from the aim, charge and dial read
// before the stroke (nothing fitted on it): the tracked cue ball all the way
// and the way the struck ball left.
TEST(game_three_rails_with_side_spin_follow_the_tracked_ball)
{
    struct Recorded
    {
        const char* stroke;
        cv::Point2f cue, aim, object;
        float charge, side, up;
        std::vector<cv::Point2f> seen;
        cv::Point2f left;
    };
    const std::vector<Recorded> strokes{
        {"0019 762.42 s", {355.64f, 1864.46f}, {-0.97980f, 0.19998f}, {707.98f, 1689.02f}, 0.9805f, -0.5788f, -0.0047f,
            {{209.1f, 1894.0f}, {383.8f, 1950.8f}, {556.2f, 1876.0f}, {718.4f, 1805.4f}, {823.6f, 1728.0f}, {747.5f, 1684.4f}},
            {-0.8911f, 0.4539f}},
        {"0040 267.00 s", {662.65f, 1285.36f}, {0.60993f, 0.79246f}, {693.93f, 1035.58f}, 0.9805f, 0.6011f, -0.0079f,
            {{803.0f, 1609.7f}, {615.3f, 1868.7f}, {278.7f, 1659.6f}, {313.2f, 1492.0f}, {556.9f, 1208.8f}, {666.9f, 1080.4f}},
            {0.4232f, -0.9060f}},
        {"0024 673.70 s", {469.17f, 1589.98f}, {387.01f, 192.35f}, {448.5f, 1522.5f}, 0.7134f, 0.6007f, -0.0079f,
            {{776.6f, 1742.3f}, {759.6f, 1853.0f}, {585.7f, 1957.1f}, {307.8f, 1757.5f}, {246.7f, 1673.3f}, {411.6f, 1532.0f}},
            {0.9656f, -0.2599f}}};
    for (const auto& s : strokes)
    {
        const auto r = strike(recordedTable(), {ballAt(s.cue.x, s.cue.y, true), ballAt(s.object.x, s.object.y)},
            s.aim * (1.0f / static_cast<float>(cv::norm(s.aim))), s.charge, s.side, s.up);
        CHECK(rails(r.cuePath) >= 3);
        CHECK(r.ghostBallValid && !r.objectPath.empty());
        for (const auto& seen : s.seen)
            CHECK_NEAR(distanceTo(r.cuePath, seen), 0.0, 1.5);
        CHECK_NEAR(degreesApart(s.left, r.objectPath.front().end - r.objectPath.front().start), 0.0, 3.0);
    }
}

// قيم-0043, 61.93 s: right rail, then a ball.
TEST(game_ball_after_a_rail_leaves_as_tracked)
{
    const auto r = strike(recordedTable(), {ballAt(287.55f, 1615.18f, true), ballAt(462.5f, 678.5f)},
        {0.68423f, -0.72926f}, 0.9805f);
    CHECK(r.ghostBallValid);
    CHECK_NEAR(distanceTo(r.cuePath, {859.5f, 1005.6f}), 0.0, 2.0);
    CHECK_NEAR(distanceTo(r.cuePath, {541.8f, 712.5f}), 0.0, 2.0);
    const auto& leg = r.objectPath.front();
    CHECK_NEAR(degreesApart({-0.9954f, 0.0963f}, leg.end - leg.start), 0.0, 3.0);
}

// قيم-0044, 73.96 s: top rail, then a ball far from full.
TEST(game_ball_after_the_top_rail_leaves_as_tracked)
{
    const auto r = strike(recordedTable(), {ballAt(323.5f, 1511.87f, true), ballAt(391.5f, 1131.5f)},
        {0.02943f, -0.99957f}, 0.9805f);
    const auto& leg = r.objectPath.front();
    CHECK_NEAR(degreesApart({0.9366f, 0.3504f}, leg.end - leg.start), 0.0, 3.0);
}

// قيم-0046, 266.59 s and قيم-0041, 1973.40 s: a ball straight from the stroke.
TEST(game_straight_contacts_leave_as_tracked)
{
    auto r = strike(recordedTable(), {ballAt(539.57f, 1316.23f, true), ballAt(487.5f, 974.5f)},
        {-0.05264f, -0.99861f}, 0.9805f, 0.0112f, -0.0079f);
    CHECK_NEAR(degreesApart({-0.8996f, -0.4367f}, r.objectPath.front().end - r.objectPath.front().start), 0.0, 1.5);
    r = strike(recordedTable(), {ballAt(369.56f, 855.83f, true), ballAt(452.5f, 1600.5f)}, {0.07336f, 0.99731f},
        0.9805f, 0.0088f, -0.0075f);
    CHECK_NEAR(degreesApart({0.7636f, 0.6457f}, r.objectPath.front().end - r.objectPath.front().start), 0.0, 1.5);
}

TEST(game_struck_ball_starts_with_the_step_after_the_touch)
{
    // 46 straight strokes: the struck ball is 0.2 steps behind the next step's
    // start, 1.2 behind the step of the touch itself.
    const auto table = recordedTable();
    const std::vector<DetectedBall> balls{ballAt(500.0f, 1000.0f, true), ballAt(840.0f, 1000.0f)};
    const auto stroke = GameSimulation::play(table, balls, 0, {1.0f, 0.0f}, 0.9805f, 0.0f, 0.0f, 4);
    CHECK(!stroke.cue.events.empty() && !stroke.object.events.empty());
    CHECK(stroke.cue.events.front().type == CollisionType::Ball);
    CHECK(stroke.object.events.front().type == CollisionType::Cushion);
    CHECK(stroke.object.events.front().step == stroke.cue.events.front().step + 1);
}

TEST(game_ball_turns_within_one_step_past_the_line)
{
    const auto table = recordedTable();
    float least = 99.0f, most = -99.0f;
    for (float charge = 0.60f; charge < 0.98f; charge += 0.01f)
    {
        const auto r = strike(table, {ballAt(540.0f, 1500.0f, true)}, {1.0f, 0.0f}, charge, 0.0f, 0.0f);
        const float past = r.cuePath.front().end.x - (table.gameLines.x + table.gameLines.width);
        CHECK(past > 0.0f && past < GameSimulation::launchStep(charge));
        least = (std::min)(least, past), most = (std::max)(most, past);
    }
    // Where in a step the line falls is what the charge changes.
    CHECK(most - least > 10.0f);
}

TEST(game_ball_resting_on_a_rail_and_aimed_into_it_leaves_into_the_table)
{
    const auto table = recordedTable();
    for (const float behind : {-3.0f, 0.0f, 3.0f, 10.0f})
        for (const float degrees : {35.0f, 60.0f, 80.0f})
        {
            const double a = degrees * CV_PI / 180.0;
            const auto r = strike(table, {ballAt(table.gameLines.x - behind, 1500.0f, true)},
                {-static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a))}, 0.9805f, 0.0f, 0.0f);
            CHECK(r.cuePath.size() >= 2);
            CHECK(r.cuePath[0].endType == CollisionType::Cushion);
            CHECK(cv::norm(r.cuePath[0].end - r.cuePath[0].start) < 26.0);
            CHECK(r.cuePath[1].end.x > r.cuePath[1].start.x + 50.0f);
        }
}

// How wide the pockets take a ball, from balls tracked over the rails' lines
// beside them: where one crosses the line, from the pocket's center, the
// nearest its way passes that center, and whether it went in.
TEST(game_pocket_mouths_are_as_wide_as_the_tracked_balls_found_them)
{
    struct Crossing { cv::Point2f at, way; bool in; };
    const std::vector<Crossing> crossings{
        {{226.56f, 701.9f}, {-0.39f, -0.92f}, true},     // 58 px down the left rail from the top left pocket
        {{851.07f, 700.8f}, {0.44f, -0.90f}, true},      // 56 px
        {{226.56f, 711.0f}, {-0.16f, -0.987f}, true},    // 67 px, steep along the rail
        {{851.07f, 716.0f}, {0.67f, -0.74f}, false},     // 72 px
        {{226.56f, 1281.0f}, {-0.966f, 0.26f}, true},    // the side pocket, 35 px before its center
        {{226.56f, 1362.2f}, {-0.997f, 0.08f}, false},   // 46 px after it
        {{851.07f, 1356.3f}, {1.0f, 0.0f}, false}};      // 40 px after it, square on
    for (const auto& c : crossings)
    {
        const cv::Point2f way = c.way * (1.0f / static_cast<float>(cv::norm(c.way)));
        const auto r = strike(recordedTable(), {ballAt(c.at.x - way.x * 150.0f, c.at.y - way.y * 150.0f, true)}, way, 0.4f, 0.0105f, 0.0f);
        CHECK(!r.cuePath.empty());
        CHECK((r.cuePath.front().endType == CollisionType::Pocket) == c.in);
    }
}

TEST(game_path_is_drawn_whole_past_the_rail_line)
{
    const auto table = recordedTable();
    for (float charge = 0.30f; charge <= 1.0f; charge += 0.01f)
    {
        const auto r = strike(table, {ballAt(316.33f, 1856.14f, true)}, {0.57285f, -0.81966f}, charge);
        CHECK(TrajectoryValidator::drawablePrefix(r.cuePath, table, 20.4f) == r.cuePath.size());
    }
}

TEST(game_without_a_charge_draws_the_full_pull)
{
    const auto table = recordedTable();
    const std::vector<DetectedBall> balls{ballAt(287.55f, 1615.18f, true), ballAt(462.5f, 678.5f)};
    const auto full = strike(table, balls, {0.68423f, -0.72926f}, 0.9805f);
    const auto none = strike(table, balls, {0.68423f, -0.72926f}, std::nullopt);
    CHECK(full.cuePath.size() == none.cuePath.size());
    CHECK(full.objectPath.back().end == none.objectPath.back().end);
}

TEST(game_weak_stroke_comes_to_rest)
{
    const auto r = strike(recordedTable(), {ballAt(540.0f, 1700.0f, true)}, {0.0f, -1.0f}, 0.15f, 0.0f, 0.0f);
    CHECK(r.valid && r.cuePath.size() == 1);
    CHECK(r.cuePath.back().endType == CollisionType::Rest);
    const double rolled = cv::norm(r.cuePath.back().end - r.cuePath.back().start);
    CHECK(rolled > 250.0 && rolled < 400.0);
}

TEST(game_struck_ball_runs_into_the_pocket_it_is_sent_to)
{
    // Cue ball, ball and the left side pocket on one line.
    const cv::Point2f pocket(180.65f, 1316.22f), ball(400.0f, 1200.0f);
    const cv::Point2f way = (pocket - ball) * (1.0f / static_cast<float>(cv::norm(pocket - ball)));
    const cv::Point2f cue = ball - way * 300.0f;
    const auto r = strike(recordedTable(), {ballAt(cue.x, cue.y, true), ballAt(ball.x, ball.y)}, way, 0.5f, 0.0f, 0.0f);
    CHECK(r.objectPath.size() == 1);
    CHECK(r.objectPath.back().endType == CollisionType::Pocket);
    CHECK(cv::norm(r.objectPath.back().end - pocket) < 36.0);
}

TEST(game_path_stops_at_a_third_ball)
{
    const auto r = strike(recordedTable(),
        {ballAt(540.0f, 1700.0f, true), ballAt(540.0f, 1500.0f), ballAt(540.0f, 1200.0f)}, {0.0f, -1.0f}, 0.9805f,
        0.0f, 0.0f);
    CHECK(r.objectPath.size() == 1);
    CHECK(r.objectPath.back().endType == CollisionType::Ball);
    CHECK_NEAR(r.objectPath.back().end.y, 1230.0, 18.0);
}

// The dial's marker at its edge is one spin, however it is read: 105 of 121
// owner strokes with side spin, read from 0.585 to 0.597 from the middle.
TEST(game_dial_at_its_edge_gives_one_spin)
{
    const auto table = recordedTable();
    for (const float sign : {1.0f, -1.0f})
    {
        // The same stroke to either side of the table.
        const auto across = [&](float x) { return 538.86f + sign * (x - 538.86f); };
        const std::vector<DetectedBall> balls{ballAt(across(662.89f), 1285.28f, true), ballAt(across(250.0f), 1034.5f)};
        const auto end = [&](float side, float up)
        {
            return GameSimulation::play(table, balls, 0, {sign * 0.6095f, 0.7928f}, 0.9805f, 0.0105f + sign * side,
                up - 0.0068f, 4).cue.events.back().position;
        };
        const cv::Point2f edge = end(0.590f, 0.0f);
        for (const float read : {0.585f, 0.597f})
            CHECK_NEAR(cv::norm(end(read, 0.0f) - edge), 0.0, 0.01);
        // Short of the edge the marker counts as read, and off the level only
        // the level part of it is side spin.
        CHECK(cv::norm(end(0.55f, 0.0f) - edge) > 1.0);
        CHECK(cv::norm(end(0.50f, 0.313f) - edge) > 1.0);
    }
}

TEST(game_lines_hold_when_the_felt_is_read_a_pixel_off)
{
    const auto a = recordedTable().gameLines, b = recordedTable({191, 637, 697, 1361}).gameLines;
    CHECK(a == b);
}

TEST(game_path_scales_with_the_table)
{
    const auto full = strike(recordedTable(), {ballAt(287.55f, 1615.18f, true), ballAt(462.5f, 678.5f)},
        {0.68423f, -0.72926f}, 0.9805f);
    const auto half = strike(recordedTable({95, 319, 349, 680}),
        {ballAt(143.775f, 807.59f, true, 10.2f), ballAt(231.25f, 339.25f, false, 10.2f)}, {0.68423f, -0.72926f}, 0.9805f);
    CHECK(full.cuePath.size() == half.cuePath.size());
    CHECK(full.objectPath.size() == half.objectPath.size());
    for (std::size_t i = 0; i < full.objectPath.size(); ++i)
        CHECK_NEAR(cv::norm(full.objectPath[i].end * 0.5f - half.objectPath[i].end), 0.0, 1.0);
}

TEST(game_follow_bends_the_path_after_the_rail)
{
    const auto table = recordedTable();
    const std::vector<DetectedBall> balls{ballAt(700.0f, 1900.0f, true)};
    const cv::Point2f way(0.5f, -0.8660f);
    const auto plain = strike(table, balls, way, 0.9805f, 0.0105f, 0.0f);
    const auto follow = strike(table, balls, way, 0.9805f, 0.0105f, 0.58f);
    const auto bends = [](const PhysicsResult& r)
    { return std::count_if(r.cuePath.begin(), r.cuePath.end(),
        [](const auto& leg) { return leg.endType == CollisionType::Bend; }); };
    CHECK(bends(plain) == 0);
    CHECK(bends(follow) >= 1);
    // The push keeps pointing at the rail: the ball comes off it closer to it.
    const auto off = [](const PhysicsResult& r, float y)
    {
        for (const auto& leg : r.cuePath)
            if (leg.start.y >= y && leg.end.y <= y)
                return leg.start.x + (leg.end.x - leg.start.x) * (y - leg.start.y) / (leg.end.y - leg.start.y);
        return -1.0f;
    };
    CHECK(off(follow, 900.0f) > off(plain, 900.0f) + 10.0f);
    CHECK(off(strike(table, balls, way, 0.9805f, 0.0105f, -0.58f), 900.0f) < off(plain, 900.0f) - 10.0f);
    CHECK(TrajectoryValidator::drawablePrefix(follow.cuePath, table, 20.4f) == follow.cuePath.size());
}

TEST(game_lines_are_unknown_on_another_table_shape)
{
    const auto table = recordedTable({190, 638, 698, 1100});
    CHECK(!GameSimulation::covers(table, 0.9f));
    CHECK(GameSimulation::covers(recordedTable(), 0.9f));
    CHECK(!GameSimulation::covers(recordedTable(), std::nullopt));
}
