#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "FastHough.h"
#include "LiveLearning.h"
#include "LivePhysicsCalibrator.h"
#include "MotionTracker.h"
#include "PhysicsEngine.h"
#include "ReboundCalibration.h"
#include "TableGeometry.h"
#include "TrajectoryValidator.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <random>

namespace
{
    using testing::referenceRect;
    using testing::referencePockets;

    constexpr float radius = 19.5f;

    TableModel referenceTable(const LivePhysicsProfile* profile = nullptr)
    {
        return TableGeometry{}.build(referenceRect(), referencePockets(), radius, profile);
    }

    // A felt the game's contact lines are not known on (another shape): the
    // engine falls back to the continuous laws it used before the game's own
    // steps were known (GameSimulation.h). The tests of those laws run here;
    // GameSimulationTests.cpp tests the line drawn on the recorded table.
    TableModel tableOfUnknownShape()
    {
        auto table = referenceTable();
        table.gameLines = {};
        table.gameScale = 0.0f;
        return table;
    }

    DetectedBall ball(cv::Point2f center, bool cue = false)
    {
        DetectedBall b;
        b.center = center;
        b.radius = radius;
        b.confidence = 1.0f;
        b.isCueBall = cue;
        return b;
    }

    DetectedAim aimAlong(cv::Point2f start, cv::Point2f direction)
    {
        DetectedAim aim;
        aim.start = start;
        aim.direction = direction * (1.0f / static_cast<float>(cv::norm(direction)));
        aim.end = start + aim.direction * 200.0f;
        aim.confidence = 1.0f;
        aim.valid = true;
        return aim;
    }

    cv::Point2f tableCenter(const TableModel& table)
    {
        return {table.bounds.x + 0.5f * table.bounds.width, table.bounds.y + 0.5f * table.bounds.height};
    }

    float length(const TrajectorySegment& leg)
    {
        return static_cast<float>(cv::norm(leg.end - leg.start));
    }

    cv::Point2f unit(const TrajectorySegment& leg)
    {
        return (leg.end - leg.start) * (1.0f / length(leg));
    }

    void checkContiguous(const std::vector<TrajectorySegment>& path)
    {
        for (std::size_t i = 1; i < path.size(); ++i)
            CHECK_NEAR(cv::norm(path[i].start - path[i - 1].end), 0.0, 0.05);
    }

    // The struck ball's angle from the cue's line, in degrees, when the cue
    // center moving along the line passes `offset` from the struck ball's
    // center at `speed` pixels per second: the game notices the touch after
    // the cue center has run speed x 0.015 s into the overlap (at most
    // through it), and the line of centers halfway along that run is the
    // struck ball's direction.
    double cutAfterShift(float offset, float shift)
    {
        const float diameter = 2.0f * radius;
        const float half = std::sqrt(diameter * diameter - offset * offset);
        return std::atan2(offset, half - (std::min)(shift, half)) * 180.0 / CV_PI;
    }

    double cutAfterNotice(float offset, float speed)
    {
        return cutAfterShift(offset, 0.5f * speed * 0.015f);
    }

    // Straight from the stroke the game turns the balls a fixed distance past
    // the touch at any speed: 2.3 px where touching balls are 40.8 px apart.
    double cutStraightFromTheStroke(float offset)
    {
        return cutAfterShift(offset, 2.3f / 40.8f * 2.0f * radius);
    }
}

TEST(table_geometry_builds_six_cushions_for_reference_layout)
{
    const auto table = referenceTable();
    CHECK(table.valid);
    CHECK(table.cushions.size() == 6);
    CHECK_NEAR(table.ballRadius, radius, 1e-6);
    // Measured cue-ball contact planes are inside the detected felt rectangle.
    const auto rect = referenceRect();
    CHECK(table.bounds.x > rect.x);
    CHECK(table.bounds.y > rect.y);
    CHECK(table.bounds.x + table.bounds.width < rect.x + rect.width);
    CHECK(table.bounds.y + table.bounds.height < rect.y + rect.height);
}

namespace
{
    // The struck ball sent straight at a rail `incidence` degrees from its
    // normal: the angle from the normal it leaves at.
    double struckBallRebound(cv::Point2f start, cv::Point2f normal, double incidence)
    {
        const auto table = referenceTable();
        const cv::Point2f along(normal.y, -normal.x);
        const double a = incidence * CV_PI / 180.0;
        const cv::Point2f way = along * static_cast<float>(std::sin(a)) - normal * static_cast<float>(std::cos(a));
        const cv::Point2f cue = start - way * (2.0f * radius + 30.0f);
        PhysicsEngine engine;
        const auto result = engine.predict(table, {ball(cue, true), ball(start)}, aimAlong(cue, way), std::nullopt,
            PredictionScope::CueAndObject);
        if (result.objectPath.size() < 2 || result.objectPath[0].endType != CollisionType::Cushion)
            return -1.0;
        const cv::Point2f out = result.objectPath[1].end - result.objectPath[1].start;
        return std::atan2(std::abs(out.dot(along)), out.dot(normal)) * 180.0 / CV_PI;
    }
}

TEST(struck_ball_leaves_a_rail_nearer_its_normal_as_the_rail_rubs_it)
{
    // Struck balls tracked in owner strokes of MatchLogs قيم-0001: into the
    // top rail at 35.2 and 19.0 degrees from its normal, out at 28.4 and
    // 13.2; into the left rail at 37.6, out at 31.4; into the right rail at
    // 50.1, out at 47.2. The mirror drew them out at the angle they came in.
    CHECK_NEAR(struckBallRebound({450.0f, 1100.0f}, {0.0f, 1.0f}, 35.2), 28.4, 0.6);
    CHECK_NEAR(struckBallRebound({450.0f, 1100.0f}, {0.0f, 1.0f}, 19.0), 13.2, 0.6);
    CHECK_NEAR(struckBallRebound({600.0f, 1000.0f}, {1.0f, 0.0f}, 37.6), 31.4, 0.6);
    CHECK_NEAR(struckBallRebound({500.0f, 1500.0f}, {-1.0f, 0.0f}, 50.1), 47.2, 0.8);
}

TEST(table_geometry_rejects_incomplete_input)
{
    auto pockets = referencePockets();
    pockets.pop_back();
    CHECK(!TableGeometry{}.build(referenceRect(), pockets, radius).valid);
    CHECK(!TableGeometry{}.build(referenceRect(), referencePockets(), 0.0f).valid);
    CHECK(!TableGeometry{}.build(referenceRect(), referencePockets(), std::nanf("")).valid);
    CHECK(!TableGeometry{}.build({}, referencePockets(), radius).valid);
}

TEST(perpendicular_shot_returns_along_the_same_line)
{
    const auto table = referenceTable();
    const auto start = tableCenter(table);
    const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, {0, 1}));
    CHECK(result.valid);
    CHECK(result.cuePath.size() >= 2);
    checkContiguous(result.cuePath);

    const auto& first = result.cuePath[0];
    CHECK(first.endType == CollisionType::Cushion);
    CHECK_NEAR(first.end.y, table.bounds.y + table.bounds.height, 0.05);
    CHECK_NEAR(first.end.x, start.x, 0.05);
    CHECK(first.contactNormal == cv::Point2f(0, -1));
    CHECK_NEAR(unit(result.cuePath[1]).y, -1.0, 1e-5);
    CHECK_NEAR(unit(result.cuePath[1]).x, 0.0, 1e-5);
}

// A cue ball resting against a rail and aimed into it rebounds at once; the
// line must still be drawn, also when detection puts the center a little
// behind the contact plane.
TEST(ball_against_a_rail_aimed_into_it_still_has_a_path)
{
    const auto table = tableOfUnknownShape();
    const float y = table.bounds.y + 0.5f * table.bounds.height + 140.0f;
    for (const float behind : {0.0f, 2.0f, -3.0f})
    {
        const cv::Point2f start(table.bounds.x - behind, y);
        for (const float degrees : {35.0f, 60.0f, 80.0f})
        {
            const double a = degrees * CV_PI / 180.0;
            const cv::Point2f into(-static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a)));
            const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, into),
                std::nullopt, PredictionScope::CueAndObject);
            CHECK(result.valid);
            CHECK(result.cuePath.size() >= 2);
            if (result.cuePath.size() < 2)
                continue;
            checkContiguous(result.cuePath);
            // The line starts at the ball. A ball a little inside the table
            // first reaches the left rail (a short leg); a ball on or behind
            // the contact plane takes that rebound at the start.
            CHECK(cv::norm(result.cuePath[0].start - start) < 0.5f * radius);
            std::size_t k = 0;
            if (length(result.cuePath[0]) <= radius)
            {
                CHECK(result.cuePath[0].endType == CollisionType::Cushion);
                CHECK(result.cuePath[0].contactNormal == cv::Point2f(1, 0));
                k = 1;
            }
            // Then the ball leaves the rail into the table.
            CHECK(k < result.cuePath.size());
            CHECK(unit(result.cuePath[k]).x > 0.1f);
            CHECK(length(result.cuePath[k]) > 5.0f * radius);
        }
    }
}

TEST(line_from_a_ball_against_a_rail_holds_still_as_its_center_jitters)
{
    // A ball resting on the left rail is read 4-6 px inside the rail line
    // (قيم-0001 to قيم-0036); its center wanders by a pixel or two from frame
    // to frame. From 2 px past the line to 8 px inside it, each quarter-pixel
    // step moves the next two corners of the drawn path by under 3 px,
    // aimed into the rail or away from it. (Aimed along the rail, or within a
    // few degrees of it, the contact point itself moves step / tan(angle):
    // the ball does the same.)
    const auto table = tableOfUnknownShape();
    const float y = table.bounds.y + 0.5f * table.bounds.height + 140.0f;
    for (const float degrees : {10.0f, 35.0f, 60.0f, 75.0f, 120.0f, 160.0f})
    {
        const double a = degrees * CV_PI / 180.0;
        const cv::Point2f aim(-static_cast<float>(std::cos(a)), static_cast<float>(std::sin(a)));
        std::vector<TrajectorySegment> previous;
        for (float inside = -2.0f; inside <= 8.0f; inside += 0.25f)
        {
            const cv::Point2f start(table.bounds.x + inside, y);
            const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, aim),
                0.8f, PredictionScope::CueAndObject, nullptr, 0.0f);
            CHECK(result.valid);
            CHECK(!result.cuePath.empty());
            if (result.cuePath.empty())
                continue;
            checkContiguous(result.cuePath);
            CHECK(cv::norm(result.cuePath[0].start - start) < 0.5f * radius);
            // The legs after the ball leaves the left rail (or from the start, aimed away).
            std::vector<TrajectorySegment> legs(result.cuePath.begin(), result.cuePath.end());
            // On or past the line the rebound is taken at the start: no leg into the rail.
            if (legs[0].endType == CollisionType::Cushion && legs[0].contactNormal == cv::Point2f(1, 0))
            {
                CHECK(degrees < 90.0f);
                CHECK(length(legs[0]) < 2.0f * radius);
                legs.erase(legs.begin());
            }
            CHECK(!legs.empty() && unit(legs[0]).x > 0.1f);
            if (legs.empty())
                continue;
            legs.resize((std::min)(legs.size(), std::size_t{2}));
            for (std::size_t i = 0; i < legs.size() && i < previous.size(); ++i)
                if (legs[i].endType == previous[i].endType)
                    CHECK(cv::norm(legs[i].end - previous[i].end) < 3.0);
            previous = legs;
        }
    }
}

TEST(full_ball_hit_transfers_all_motion_to_object_ball)
{
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    const auto target = start + cv::Point2f(0, 300);
    const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)},
        aimAlong(start, {0, 1}), std::nullopt, PredictionScope::CueAndObject);
    CHECK(result.valid);
    CHECK(result.firstCollision.type == CollisionType::Ball);
    CHECK(result.ghostBallValid);
    CHECK_NEAR(result.ghostBall.x, target.x, 0.01);
    CHECK_NEAR(result.ghostBall.y, target.y - 2.0f * radius, 0.01);
    CHECK(!result.objectPath.empty());
    CHECK_NEAR(cv::norm(result.objectPath[0].start - target), 0.0, 0.01);
    CHECK_NEAR(unit(result.objectPath[0]).y, 1.0, 1e-5);
    // A head-on stun shot leaves the cue ball at the contact point.
    CHECK(result.cuePath.size() == 1);
}

TEST(cut_shot_sends_cue_and_object_ball_at_right_angles)
{
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    const auto target = start + cv::Point2f(radius, 300);
    const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)},
        aimAlong(start, {0, 1}), std::nullopt, PredictionScope::CueAndObject);
    CHECK(result.valid);
    CHECK(result.ghostBallValid);
    CHECK_NEAR(cv::norm(result.ghostBall - target), 2.0f * radius, 0.01);
    CHECK(result.cuePath.size() >= 2);
    checkContiguous(result.cuePath);
    const auto objectDirection = unit(result.objectPath[0]);
    const auto cueDirection = unit(result.cuePath[1]);
    CHECK_NEAR(objectDirection.dot(cueDirection), 0.0, 1e-4);
    // The balls touch in a 30-degree cut, and the object ball leaves a little
    // wider (see struck_ball_straight_from_the_stroke_leaves_a_fixed_shift_past_the_touch).
    CHECK_NEAR(std::asin(objectDirection.x) * 180.0 / CV_PI, cutStraightFromTheStroke(radius), 0.01);
    CHECK(std::asin(objectDirection.x) * 180.0 / CV_PI > 31.0);
}

TEST(ball_contact_happens_one_drawn_diameter_apart)
{
    // A circle fit reads a ball up to 15% small or large from frame to frame,
    // but the game's balls touch when their centers are one drawn diameter
    // apart (touches with the cue's line 37.5 and 39.6 px from the struck
    // ball's center, on a felt where the diameter is 40.8).
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    auto smallCue = ball(start, true);
    auto smallTarget = ball(start + cv::Point2f(1.8f * radius, 300));
    smallCue.radius = smallTarget.radius = 0.85f * radius;
    const auto touched = PhysicsEngine{}.predict(table, {smallCue, smallTarget}, aimAlong(start, {0, 1}),
        std::nullopt, PredictionScope::CueAndObject);
    CHECK(touched.firstCollision.type == CollisionType::Ball);
    CHECK_NEAR(cv::norm(touched.ghostBall - smallTarget.center), 2.0f * radius, 0.01);

    auto bigCue = ball(start, true);
    auto bigTarget = ball(start + cv::Point2f(2.1f * radius, 300));
    bigCue.radius = bigTarget.radius = 1.15f * radius;
    const auto missed = PhysicsEngine{}.predict(table, {bigCue, bigTarget}, aimAlong(start, {0, 1}),
        std::nullopt, PredictionScope::CueAndObject);
    CHECK(missed.firstCollision.type != CollisionType::Ball);
}

TEST(struck_ball_straight_from_the_stroke_leaves_a_fixed_shift_past_the_touch)
{
    // Straight from the stroke, tracked first contacts left a little wider
    // than the touching geometry, by the same 2-4 px past the touch at every
    // speed. The overlay still draws the cue ball where the two balls touch.
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    const auto target = start + cv::Point2f(radius, 300);
    for (const auto power : {std::optional<float>(0.5f), std::optional<float>(1.0f), std::optional<float>()})
    {
        const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)},
            aimAlong(start, {0, 1}), power, PredictionScope::CueAndObject);
        CHECK(result.ghostBallValid);
        CHECK_NEAR(cv::norm(result.ghostBall - target), 2.0f * radius, 0.01);
        CHECK(!result.objectPath.empty() && result.cuePath.size() >= 2);
        if (result.objectPath.empty() || result.cuePath.size() < 2) continue;
        CHECK_NEAR(std::asin(unit(result.objectPath[0]).x) * 180.0 / CV_PI, cutStraightFromTheStroke(radius), 0.01);
        // The cue ball still leaves at right angles to the struck ball.
        CHECK_NEAR(unit(result.objectPath[0]).dot(unit(result.cuePath[1])), 0.0, 1e-4);
    }
    // Straight on, the shift changes nothing.
    const auto straight = PhysicsEngine{}.predict(table, {ball(start, true), ball(start + cv::Point2f(0, 300))},
        aimAlong(start, {0, 1}), 1.0f, PredictionScope::CueAndObject);
    CHECK(!straight.objectPath.empty());
    if (!straight.objectPath.empty())
        CHECK_NEAR(unit(straight.objectPath[0]).x, 0.0, 1e-5);
}

TEST(struck_ball_after_a_rail_leaves_from_where_the_game_notices_the_touch)
{
    // Off a rail, tracked first contacts left the wider the faster the cue
    // ball arrived: the cue center runs on into the overlap before the game
    // turns the balls, and the line of centers halfway through that run
    // (speed x 0.015 s, at most the whole overlap) sets the struck ball's
    // direction. The cue ball comes off the bottom rail into a ball 300 px
    // up the rebound, one radius off its line.
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table) + cv::Point2f(0, 200);
    const cv::Point2f down = cv::Point2f(0.15f, 1.0f) * (1.0f / std::sqrt(1.0f + 0.15f * 0.15f));
    const auto plain = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, down),
        std::nullopt, PredictionScope::CueBall);
    CHECK(plain.cuePath.size() >= 2);
    const cv::Point2f bounce = plain.cuePath[0].end, away = unit(plain.cuePath[1]);
    const cv::Point2f target = bounce + away * 300.0f + cv::Point2f(-away.y, away.x) * radius;
    const auto cutOffTheRail = [&](std::optional<float> power, double& offset, float& speed)
    {
        const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)}, aimAlong(start, down),
            power, PredictionScope::CueAndObject);
        CHECK(result.cuePath.size() >= 2 && result.cuePath[0].endType == CollisionType::Cushion);
        CHECK(!result.objectPath.empty());
        if (result.objectPath.empty() || result.cuePath.size() < 2) return 0.0;
        const cv::Point2f in = unit(result.cuePath[1]), out = unit(result.objectPath[0]);
        // Where the line off the rail really passes the ball: a faster cue
        // ball turns deeper in the rail, so it is not exactly one radius.
        const cv::Point2f to = target - result.cuePath[1].start;
        offset = std::abs(in.x * to.y - in.y * to.x);
        if (const auto travel = ReboundCalibration::shotTravelDistance(table.powerReferenceBounds, power))
        {
            ReboundCalibration::ReboundState state;
            const float share = ReboundCalibration::cueRebound(
                unit(result.cuePath[0]), result.cuePath[0].contactNormal, 0.0f, state).speedShare;
            const float left = ReboundCalibration::travelAfterCushion(
                *travel - length(result.cuePath[0]), share, table.powerReferenceBounds) - length(result.cuePath[1]);
            speed = ReboundCalibration::arrivalSpeed(left, table.powerReferenceBounds);
        }
        return std::acos((std::min)(1.0f, in.dot(out))) * 180.0 / CV_PI;
    };
    double previous = 0.0;
    for (const float power : {0.6f, 0.8f, 1.0f})
    {
        double offset = 0.0;
        float speed = 0.0f;
        const double cut = cutOffTheRail(power, offset, speed);
        CHECK(speed > 0.0f);
        CHECK_NEAR(cut, cutAfterNotice(static_cast<float>(offset), speed), 0.05);
        // Wider than the fixed shift straight from the stroke, and the wider the faster.
        CHECK(cut > cutStraightFromTheStroke(static_cast<float>(offset)) + 0.5);
        CHECK(cut > previous + 0.5);
        previous = cut;
    }
    // Without a charge reading the cue ball arrives at the typical speed, not
    // with the fixed shift of a contact straight from the stroke.
    double offset = 0.0;
    float unread = 0.0f;
    const double cut = cutOffTheRail(std::nullopt, offset, unread);
    CHECK(unread == 0.0f);
    CHECK_NEAR(cut, cutAfterNotice(static_cast<float>(offset),
        0.70f * ReboundCalibration::tableHeight(table.powerReferenceBounds)), 0.05);
    CHECK(cut > cutStraightFromTheStroke(static_cast<float>(offset)) + 0.5);
}

TEST(straight_contact_shift_is_the_same_on_either_side_and_in_every_direction)
{
    // The struck ball on the left of the cue's line leaves as far to the left
    // as one on the right leaves to the right, whichever way the cue goes.
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    for (const cv::Point2f along : {cv::Point2f(0, 1), cv::Point2f(0, -1), cv::Point2f(0.6f, 0.8f), cv::Point2f(-0.6f, -0.8f)})
        for (const float share : {0.3f, 1.0f, 1.6f})
        {
            const cv::Point2f across(-along.y, along.x);
            double turned[2] = {};
            for (const int side : {0, 1})
            {
                const float offset = (side == 0 ? -1.0f : 1.0f) * share * radius;
                const auto result = PhysicsEngine{}.predict(table,
                    {ball(start, true), ball(start + along * 200.0f + across * offset)}, aimAlong(start, along), 0.7f,
                    PredictionScope::CueAndObject);
                CHECK(!result.objectPath.empty());
                if (result.objectPath.empty()) continue;
                const cv::Point2f out = unit(result.objectPath[0]);
                turned[side] = std::atan2(out.dot(across), out.dot(along)) * 180.0 / CV_PI;
            }
            CHECK_NEAR(turned[0], -cutStraightFromTheStroke(share * radius), 0.02);
            CHECK_NEAR(turned[1], cutStraightFromTheStroke(share * radius), 0.02);
        }
}

TEST(straight_contact_shift_scales_with_the_table)
{
    // The 2.3 px are measured where touching balls are 40.8 px apart: the same
    // stroke on a felt of another size sends the struck ball the same way.
    for (const float scale : {0.5f, 1.5f})
    {
        const auto reference = referenceRect();
        const cv::Rect rect(cvRound(reference.x * scale), cvRound(reference.y * scale),
            cvRound(reference.width * scale), cvRound(reference.height * scale));
        const float scaled = radius * scale;
        auto table = TableGeometry{}.build(rect, referencePockets(rect), scaled);
        table.gameLines = {};    // the continuous laws
        CHECK(table.valid);
        const auto start = tableCenter(table);
        auto cue = ball(start, true);
        auto target = ball(start + cv::Point2f(1.2f * scaled, 300.0f * scale));
        cue.radius = target.radius = scaled;
        const auto result = PhysicsEngine{}.predict(table, {cue, target}, aimAlong(start, {0, 1}), 0.7f,
            PredictionScope::CueAndObject);
        CHECK(!result.objectPath.empty());
        if (!result.objectPath.empty())
            CHECK_NEAR(std::asin(unit(result.objectPath[0]).x) * 180.0 / CV_PI,
                cutStraightFromTheStroke(1.2f * radius), 0.02);
    }
}

TEST(very_thin_straight_contact_still_draws_the_touch_and_sends_no_ball_back)
{
    // In a very thin cut half the overlap is shorter than the fixed shift, and
    // the line of centers would pass square to the cue's line. The struck ball
    // gets no speed there: no line is drawn for it, and none backwards.
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    const float shift = 2.3f / 40.8f * 2.0f * radius;
    const auto graze = [&](float halfOverlap)
    {
        const float offset = std::sqrt(4.0f * radius * radius - halfOverlap * halfOverlap);
        return PhysicsEngine{}.predict(table, {ball(start, true), ball(start + cv::Point2f(offset, 300))},
            aimAlong(start, {0, 1}), 1.0f, PredictionScope::CueAndObject);
    };
    // Just thicker than the cap: the full shift.
    const float thicker = 2.0f * shift;
    const auto before = graze(thicker);
    CHECK(!before.objectPath.empty());
    if (!before.objectPath.empty())
        CHECK_NEAR(std::atan2(unit(before.objectPath[0]).x, unit(before.objectPath[0]).y) * 180.0 / CV_PI,
            cutStraightFromTheStroke(std::sqrt(4.0f * radius * radius - thicker * thicker)), 0.05);
    // Thinner than the cap: the touch itself is still drawn.
    const auto capped = graze(0.5f * shift);
    CHECK(capped.valid);
    CHECK(capped.firstCollision.type == CollisionType::Ball);
    CHECK(capped.ghostBallValid);
    CHECK(!capped.cuePath.empty());
    for (const auto& leg : capped.objectPath)
        CHECK(std::isfinite(leg.end.x) && std::isfinite(leg.end.y));
    if (!capped.objectPath.empty())
        CHECK(unit(capped.objectPath[0]).y > -1e-3f);
}

TEST(straight_contact_with_a_ball_all_but_touching_keeps_the_fixed_shift)
{
    // The cue ball next to its target: the touch comes after a hair's
    // breadth, and the cut is still the one of the fixed shift.
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table);
    for (const float gap : {0.05f, 1.0f, 5.0f})
    {
        const float half = std::sqrt(3.0f) * radius;    // one radius off the line
        const auto target = start + cv::Point2f(radius, half + gap);
        const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)}, aimAlong(start, {0, 1}),
            0.7f, PredictionScope::CueAndObject);
        CHECK(result.firstCollision.type == CollisionType::Ball);
        CHECK_NEAR(cv::norm(result.ghostBall - target), 2.0f * radius, 0.02);
        CHECK(!result.objectPath.empty());
        if (!result.objectPath.empty())
            CHECK_NEAR(std::asin(unit(result.objectPath[0]).x) * 180.0 / CV_PI, cutStraightFromTheStroke(radius), 0.05);
    }
}

TEST(arrival_speed_inverts_the_cloth_slowing)
{
    const auto bounds = referenceTable().powerReferenceBounds;
    const float remaining = 0.8f * bounds.height;
    const float speed = ReboundCalibration::arrivalSpeed(remaining, bounds);
    CHECK(speed > 0.0f);
    CHECK_NEAR(ReboundCalibration::arrivalSpeed(0.0f, bounds), 0.0, 1e-6);
    // A ball left with 0.6 of that speed rolls what travelAfterImpact gives.
    const float after = ReboundCalibration::travelAfterImpact(remaining, 0.6f, bounds);
    CHECK_NEAR(ReboundCalibration::arrivalSpeed(after, bounds), 0.6 * speed, 1e-3 * speed);
}

TEST(aim_into_a_corner_pocket_ends_in_the_pocket)
{
    // The pockets the game draws (قيم-0015), a few pixels inside the table
    // corners, and each corner of that table from its center.
    const std::vector<DetectedPocket> pockets{
        {{199.43f, 644.34f}, 40.83f, 1}, {{878.00f, 644.35f}, 40.84f, 1},
        {{199.45f, 1988.26f}, 40.78f, 1}, {{878.03f, 1988.29f}, 40.86f, 1},
        {{180.65f, 1316.22f}, 34.76f, 1}, {{896.82f, 1316.15f}, 34.85f, 1}};
    const auto table = TableGeometry{}.build(cv::Rect(190, 638, 698, 1360), pockets, 20.43f, nullptr);
    CHECK(table.valid);
    for (int corner = 0; corner < 4; ++corner)
    {
        const auto start = tableCenter(table);
        const auto target = table.pockets[corner].center;
        auto cue = ball(start, true);
        cue.radius = 20.43f;
        const auto result = PhysicsEngine{}.predict(table, {cue}, aimAlong(start, target - start));
        CHECK(result.valid);
        CHECK(result.firstCollision.type == CollisionType::Pocket);
        CHECK(result.cuePath.size() == 1);
    }
}

TEST(shot_power_limits_rolling_distance_with_cushion_loss)
{
    const auto table = tableOfUnknownShape();
    // Offset from the middle so the ball meets the rail rather than a side pocket.
    const auto start = tableCenter(table) + cv::Point2f(0, 250);
    // Weak enough that the ball stops before the far rail.
    constexpr float power = 0.35f;
    const auto travel = ReboundCalibration::shotTravelDistance(table.powerReferenceBounds, power);
    CHECK(travel.has_value());

    const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, {1, 0}),
        power, PredictionScope::CueAndObject);
    CHECK(result.valid);
    CHECK(result.cuePath.size() == 2);
    CHECK(result.cuePath[0].endType == CollisionType::Cushion);
    CHECK(result.cuePath[1].endType == CollisionType::Rest);
    // Straight into the rail and back: the rail keeps the cushion's share
    // of the speed, and the distance that speed rolls.
    ReboundCalibration::ReboundState state;
    const float share = ReboundCalibration::cueRebound({1, 0}, result.cuePath[0].contactNormal, 0.0f, state).speedShare;
    const float expected = ReboundCalibration::travelAfterCushion(
        *travel - length(result.cuePath[0]), share, table.powerReferenceBounds);
    CHECK(expected < *travel - length(result.cuePath[0]));
    CHECK_NEAR(length(result.cuePath[1]), expected, 0.5);
}

TEST(check_side_spin_keeps_a_third_of_the_running_effect)
{
    // Leaving the left rail at about 20 degrees. Left spin widens this
    // rebound (running), right spin narrows it (check).
    const cv::Point2f normal(1, 0), tangent(0, -1);
    const cv::Point2f outgoing = cv::Point2f(0.94f, 0.34f) * (1.0f / std::hypot(0.94f, 0.34f));
    const auto slope = [&](cv::Point2f v) { return v.dot(tangent) / v.dot(normal); };
    const float before = slope(outgoing);
    const float running = slope(ReboundCalibration::applySideSpin(outgoing, normal, -0.6f, 0)) - before;
    const float check = slope(ReboundCalibration::applySideSpin(outgoing, normal, 0.6f, 0)) - before;
    CHECK(std::abs(slope(ReboundCalibration::applySideSpin(outgoing, normal, -0.6f, 0))) > std::abs(before));
    CHECK(std::abs(slope(ReboundCalibration::applySideSpin(outgoing, normal, 0.6f, 0))) < std::abs(before));
    // Running spin turns a first rebound at 20 degrees 14% more.
    CHECK_NEAR(std::abs(check) / std::abs(running), 0.3353 / 1.14, 1e-3);

    // A perpendicular rebound has no motion along the rail to oppose the spin.
    const auto straight = ReboundCalibration::applySideSpin(normal, normal, 0.6f, 0);
    const auto mirrored = ReboundCalibration::applySideSpin(normal, normal, -0.6f, 0);
    CHECK_NEAR(slope(straight), -slope(mirrored), 1e-5);

    // Later contacts use their own gains.
    const float second = slope(ReboundCalibration::applySideSpin(outgoing, normal, -0.6f, 1)) - before;
    const float third = slope(ReboundCalibration::applySideSpin(outgoing, normal, -0.6f, 2)) - before;
    CHECK_NEAR(third / second, 0.240 / 0.3916, 1e-3);
    // Check spin keeps more of its effect than running spin by the third contact.
    const float thirdCheck = slope(ReboundCalibration::applySideSpin(outgoing, normal, 0.6f, 2)) - before;
    CHECK_NEAR(std::abs(thirdCheck) / std::abs(third), 0.315 / 0.240, 1e-3);
    const float fourthCheck = slope(ReboundCalibration::applySideSpin(outgoing, normal, 0.6f, 3)) - before;
    CHECK_NEAR(std::abs(fourthCheck) / std::abs(third), 0.245 / 0.240, 1e-3);
}

TEST(second_rail_check_spin_turns_the_ball_less)
{
    // Session 1796383854061927 shots 26 and 27: across the table with right
    // spin, the ball reached the left rail moving against the spin and left
    // it about 5 degrees narrower than drawn (gain 0.23 needed, 0.3916 used).
    const cv::Point2f normal(1, 0), tangent(0, -1);
    const auto slope = [&](cv::Point2f v) { return v.dot(tangent) / v.dot(normal); };
    const auto gain = [&](float plainSlope, float spin)
    {
        const cv::Point2f outgoing = cv::Point2f(1.0f, -plainSlope) * (1.0f / std::hypot(1.0f, plainSlope));
        return (slope(ReboundCalibration::applySideSpin(outgoing, normal, spin, 1)) - plainSlope) / spin;
    };
    CHECK_NEAR(gain(-0.032f, 0.6f), 0.228, 1e-3);  // check spin, 1.8 degrees from the normal
    CHECK_NEAR(gain(0.40f, -0.6f), 0.228, 1e-3);   // check spin, 22 degrees
    CHECK_NEAR(gain(0.030f, 0.6f), 0.3916, 1e-3);  // running spin keeps its gain
    // At the normal the two meet, so turning the aim across it moves the line smoothly.
    CHECK_NEAR(gain(0.0f, 0.6f), 0.3916, 1e-3);
    CHECK_NEAR(gain(-0.5f * 0.0174551f, 0.6f), 0.5 * (0.3916 + 0.228), 2e-3);
}

TEST(first_rebound_spin_starts_lower_near_a_perpendicular_rebound)
{
    // Gain per dial radius added to the outgoing slope at a first contact on
    // the left rail, by the spin-free outgoing angle from the normal.
    const cv::Point2f normal(1, 0), tangent(0, -1);
    const auto gain = [&](float degrees, float spin)
    {
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f outgoing = normal * std::cos(a) + tangent * std::sin(a);
        const auto spun = ReboundCalibration::applySideSpin(outgoing, normal, spin, 0);
        return (spun.dot(tangent) / spun.dot(normal) - outgoing.dot(tangent) / outgoing.dot(normal)) / spin;
    };
    // Positive spin widens (runs), negative narrows (checks) here.
    CHECK_NEAR(gain(0.0f, 0.6f), 0.365, 1e-3);
    CHECK_NEAR(gain(0.0f, -0.6f), 0.365, 1e-3);
    // Full gains from 9 degrees on: 0.466 on a side rail, 14% more running.
    CHECK_NEAR(gain(9.0f, 0.6f), 0.466 * 1.14, 1e-3);
    CHECK_NEAR(gain(9.0f, -0.6f), 0.466 * 0.3353, 1e-3);
    CHECK_NEAR(gain(15.0f, 0.6f), 0.466 * 1.14, 1e-3);
    // Linear in the outgoing slope between.
    const double half = std::tan(4.5 * CV_PI / 180.0) / std::tan(9.0 * CV_PI / 180.0);
    CHECK_NEAR(gain(4.5f, 0.6f), 0.365 + half * (0.466 * 1.14 - 0.365), 1e-3);
    CHECK_NEAR(gain(4.5f, -0.6f), 0.365 + half * (0.466 * 0.3353 - 0.365), 1e-3);
}

TEST(first_rebound_keeps_a_sliding_slope_on_every_rail)
{
    // Share of the tangential slope a center-spin cue ball keeps at its first
    // rail: 0.68 up to 28.7 degrees from the normal, then 1.055 - 0.205 / tan.
    const auto kept = [](cv::Point2f normal, float degrees, std::optional<float> power)
    {
        const cv::Point2f tangent(normal.y, -normal.x);
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f mirror = normal * std::cos(a) + tangent * std::sin(a);
        ReboundCalibration::ReboundState state;
        const auto out = ReboundCalibration::adjustDirection(mirror, normal, 0, &normal, power, state);
        return (out.dot(tangent) / out.dot(normal)) / std::tan(a);
    };
    const auto slide = [](double degrees) { return 1.055 - 0.205 / std::tan(degrees * CV_PI / 180.0); };
    const cv::Point2f top(0, 1), bottom(0, -1), left(1, 0), right(-1, 0);
    for (const auto& rail : { top, bottom })
    {
        CHECK_NEAR(kept(rail, 20.0f, 0.6f), 0.68, 1e-3);
        CHECK_NEAR(kept(rail, 28.0f, 0.6f), 0.68, 1e-3);
        // Measured at 30-32 degrees on the bottom rail at 52-98% charge.
        CHECK_NEAR(kept(rail, 32.0f, 0.6f), slide(32.0), 1e-3);
        CHECK_NEAR(kept(rail, 45.0f, std::nullopt), slide(45.0), 1e-3);
        CHECK_NEAR(kept(rail, 60.0f, 0.98f), slide(60.0), 1e-3);
    }
    for (const auto& rail : { left, right })
        for (const auto power : { std::optional<float>(0.6f), std::optional<float>(0.98f), std::optional<float>() })
        {
            CHECK_NEAR(kept(rail, 32.0f, power), slide(32.0), 1e-3);
            CHECK_NEAR(kept(rail, 40.0f, power), slide(40.0), 1e-3);
            CHECK_NEAR(kept(rail, 52.0f, power), slide(52.0), 1e-3);
        }
}

TEST(second_rebound_at_right_angles_to_the_first_rail_keeps_the_measured_slope)
{
    // قيم-0027: 21 owner strokes, no spin, right rail then top rail at
    // 30.0-55.4 degrees, charge 0.62-0.98: the top rail kept the first-rail
    // share of the slope from 38 degrees on and 0.803 below it. قيم-0028: 14
    // owner strokes, no spin, second contacts at 48-71.6 degrees on the top
    // rail after the right, the right after the top or the bottom, and the
    // bottom after the right kept the first-rail share too (within 0.2
    // degrees). All were drawn as a mirror.
    const auto kept = [](cv::Point2f first, cv::Point2f second, float degrees)
    {
        ReboundCalibration::ReboundState state;
        // Any first rebound; only the rail it was on matters here.
        ReboundCalibration::adjustDirection(cv::Point2f(-first.x, 1.0f), first, 0, &first, 0.98f, state);
        const cv::Point2f tangent(second.y, -second.x);
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f mirror = second * std::cos(a) + tangent * std::sin(a);
        const auto out = ReboundCalibration::adjustDirection(mirror, second, 1, &first, 0.98f, state);
        return (out.dot(tangent) / out.dot(second)) / std::tan(a);
    };
    const auto measured = [](double degrees)
    { return (std::max)(1.055 - 0.205 / std::tan(degrees * CV_PI / 180.0), 0.803); };
    const cv::Point2f top(0, 1), bottom(0, -1), left(1, 0), right(-1, 0);
    const std::pair<cv::Point2f, cv::Point2f> corners[] = {
        { right, top }, { left, top }, { top, right }, { top, left },
        { bottom, right }, { bottom, left }, { right, bottom }, { left, bottom } };
    for (const auto& [first, second] : corners)
    {
        for (const float degrees : { 30.0f, 60.0f, 65.0f, 71.6f })
            CHECK_NEAR(kept(first, second, degrees), measured(degrees), 1e-3);
        // Outside the measured angles the rail stays a mirror.
        CHECK_NEAR(kept(first, second, 25.0f), 1.0, 1e-3);
        CHECK_NEAR(kept(first, second, 76.0f), 1.0, 1e-3);
    }
    for (const auto& [first, second] : corners)
    {
        if (second == bottom)
            continue;
        for (const float degrees : { 34.0f, 38.0f, 45.0f, 50.0f, 55.0f })
            CHECK_NEAR(kept(first, second, degrees), measured(degrees), 1e-3);
    }
    // The side-to-bottom fit holds inside its own angles.
    CHECK_NEAR(kept(right, bottom, 45.0f), 0.85478, 1e-3);
    CHECK_NEAR(kept(left, bottom, 50.0f), 0.85478 + 0.00603 * 5.0, 1e-3);
    // A second contact on the rail opposite the first keeps its own laws.
    CHECK_NEAR(kept(right, left, 45.0f), 1.0, 1e-3);
    CHECK_NEAR(kept(top, bottom, 45.0f), 1.0, 1e-3);
}

TEST(second_rebound_with_side_spin_keeps_the_laws_it_had_before_the_corner_law)
{
    // The corner law was measured on center-spin strokes only. On 52 owner
    // full side-spin strokes from قيم-0001..0026 it moved the second rail's
    // mean exit error from 1.24 to 1.30 degrees (left spin at full charge:
    // mean -0.28 to +0.93). With side spin the second rail keeps what it had
    // before: the top rail after a side rail up to 57.4 degrees, the bottom
    // rail's own fit after a side rail, and a mirror elsewhere.
    const auto kept = [](cv::Point2f first, cv::Point2f second, float degrees, float spin)
    {
        ReboundCalibration::ReboundState state;
        ReboundCalibration::adjustDirection(cv::Point2f(-first.x, 1.0f), first, 0, &first, 0.98f, state, spin);
        const cv::Point2f tangent(second.y, -second.x);
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f mirror = second * std::cos(a) + tangent * std::sin(a);
        const auto out = ReboundCalibration::adjustDirection(mirror, second, 1, &first, 0.98f, state, spin);
        return (out.dot(tangent) / out.dot(second)) / std::tan(a);
    };
    const auto measured = [](double degrees)
    { return (std::max)(1.055 - 0.205 / std::tan(degrees * CV_PI / 180.0), 0.803); };
    const cv::Point2f top(0, 1), bottom(0, -1), left(1, 0), right(-1, 0);
    for (const float spin : { 0.6f, -0.58f })
    {
        CHECK_NEAR(kept(right, top, 45.0f, spin), measured(45.0), 1e-3);
        CHECK_NEAR(kept(left, top, 30.0f, spin), measured(30.0), 1e-3);
        CHECK_NEAR(kept(right, top, 65.0f, spin), 1.0, 1e-3);
        CHECK_NEAR(kept(right, bottom, 45.0f, spin), 0.85478, 1e-3);
        CHECK_NEAR(kept(left, bottom, 65.0f, spin), 1.0, 1e-3);
        CHECK_NEAR(kept(right, bottom, 30.0f, spin), 1.0, 1e-3);
        CHECK_NEAR(kept(top, right, 50.0f, spin), 1.0, 1e-3);
        CHECK_NEAR(kept(bottom, left, 65.0f, spin), 1.0, 1e-3);
    }
    // A dial read within its center noise is center spin.
    CHECK_NEAR(kept(top, right, 50.0f, 0.02f), measured(50.0), 1e-3);
    CHECK_NEAR(kept(right, bottom, 65.0f, -0.02f), measured(65.0), 1e-3);
}

TEST(third_and_fourth_rebounds_follow_the_run_of_right_angle_rails_without_spin)
{
    // قيم-0027 and قيم-0028, 35 owner strokes without spin, rails 3 and 4
    // measured from the tracked path (both charges, 0.62-0.98). After the
    // opposite rail, or after one right-angle turn, the rail kept the
    // first-rail share of the slope (12 contacts at 29.6-47.7 degrees, within
    // 0.13 degrees). After two right-angle turns in a row (right, top, left;
    // right, bottom, left; bottom, right, top) it kept more: 0.8682 + 0.0973 /
    // tan(angle), never less than the first-rail share (29 contacts at
    // 18.5-63.9 degrees; fitted on either recording it beat the mirror on the
    // other). All were drawn as a mirror.
    const auto kept = [](std::vector<cv::Point2f> rails, float degrees, float spin)
    {
        ReboundCalibration::ReboundState state;
        const cv::Point2f first = rails.front();
        for (std::size_t k = 0; k < rails.size(); ++k)
        {
            const cv::Point2f rail = rails[k];
            const cv::Point2f tangent(rail.y, -rail.x);
            const float a = float((k + 1 == rails.size() ? degrees : 45.0f) * CV_PI / 180.0);
            const cv::Point2f mirror = rail * std::cos(a) + tangent * std::sin(a);
            const auto out = ReboundCalibration::adjustDirection(mirror, rail, int(k), &first, 0.98f, state, spin);
            if (k + 1 == rails.size())
                return (out.dot(tangent) / out.dot(rail)) / std::tan(a);
        }
        return 0.0f;
    };
    const auto firstShare = [](double degrees)
    { return degrees <= 28.66 ? 0.68 : 1.055 - 0.205 / std::tan(degrees * CV_PI / 180.0); };
    const auto twoTurns = [&](double degrees)
    { return (std::max)(firstShare(degrees), 0.8682 + 0.0973 / std::tan(degrees * CV_PI / 180.0)); };
    const cv::Point2f top(0, 1), bottom(0, -1), left(1, 0), right(-1, 0);

    // Two right-angle turns in a row, both ways round and on either rail kind.
    CHECK_NEAR(kept({ right, top, left }, 45.0f, 0.0f), twoTurns(45.0), 1e-3);
    CHECK_NEAR(kept({ right, top, left }, 60.0f, 0.0f), twoTurns(60.0), 1e-3);
    CHECK_NEAR(kept({ right, bottom, left }, 30.0f, 0.0f), twoTurns(30.0), 1e-3);
    CHECK_NEAR(kept({ bottom, right, top }, 20.0f, 0.0f), twoTurns(20.0), 1e-3);
    CHECK_NEAR(kept({ left, top, right }, 42.0f, 0.0f), twoTurns(42.0), 1e-3);
    // After the opposite rail, or one turn after it, the first-rail share.
    CHECK_NEAR(kept({ top, right, left }, 45.0f, 0.0f), firstShare(45.0), 1e-3);
    CHECK_NEAR(kept({ right, top, left, right }, 40.0f, 0.0f), firstShare(40.0), 1e-3);
    CHECK_NEAR(kept({ right, bottom, left, right }, 31.0f, 0.0f), firstShare(31.0), 1e-3);
    CHECK_NEAR(kept({ top, right, left, bottom }, 46.0f, 0.0f), firstShare(46.0), 1e-3);
    // Outside the measured angles, or with side spin: still a mirror.
    CHECK_NEAR(kept({ top, right, left }, 60.0f, 0.0f), 1.0, 1e-3);
    CHECK_NEAR(kept({ right, top, left }, 70.0f, 0.0f), 1.0, 1e-3);
    CHECK_NEAR(kept({ right, top, left, bottom }, 45.0f, 0.0f), 1.0, 1e-3);
    CHECK_NEAR(kept({ right, top, left }, 45.0f, 0.6f), 1.0, 1e-3);
    CHECK_NEAR(kept({ right, top, left, right }, 40.0f, -0.58f), 1.0, 1e-3);
}

namespace
{
    // Tangent-slope share a cue ball (or an object ball) keeps on the last
    // of `rails`, reached at `degrees` from its normal; the rails before it
    // are taken at 45 degrees.
    double laterShare(std::vector<cv::Point2f> rails, float degrees, std::optional<float> power,
        float spin = 0.0f, bool cueBall = true)
    {
        ReboundCalibration::ReboundState state;
        const cv::Point2f first = rails.front();
        double share = 0.0;
        for (std::size_t k = 0; k < rails.size(); ++k)
        {
            const cv::Point2f rail = rails[k];
            const cv::Point2f tangent(rail.y, -rail.x);
            const float a = float((k + 1 == rails.size() ? degrees : 45.0f) * CV_PI / 180.0);
            const cv::Point2f mirror = rail * std::cos(a) + tangent * std::sin(a);
            const auto out = ReboundCalibration::adjustDirection(
                mirror, rail, int(k), &first, power, state, spin, cueBall);
            share = (out.dot(tangent) / out.dot(rail)) / std::tan(a);
        }
        return share;
    }
}

TEST(fourth_rebound_after_three_right_angle_turns_keeps_more_slope_at_full_charge)
{
    // Seven owner strokes without spin, all at full charge (0.98): قيم-0027
    // right, top, left, bottom at 27.3-35.1 degrees and قيم-0034 right, top,
    // left, bottom and right, bottom, left, top at 25.0-30.5 degrees. The
    // fourth rail kept 1.183-1.184 of the incoming slope (wider than a
    // mirror) in all seven, both ways round.
    const cv::Point2f top(0, 1), bottom(0, -1), left(1, 0), right(-1, 0);
    for (const float degrees : { 25.0f, 27.3f, 30.5f, 35.1f })
    {
        CHECK_NEAR(laterShare({ right, top, left, bottom }, degrees, 0.98f), 1.184, 1e-3);
        CHECK_NEAR(laterShare({ right, bottom, left, top }, degrees, 0.98f), 1.184, 1e-3);
        CHECK_NEAR(laterShare({ bottom, left, top, right }, degrees, 1.0f), 1.184, 1e-3);
    }
    // Only what was measured: full charge, 25-35 degrees, no side spin, the
    // cue ball, the fourth rail.
    CHECK_NEAR(laterShare({ right, top, left, bottom }, 30.0f, 0.7f), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left, bottom }, 30.0f, std::nullopt), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left, bottom }, 20.0f, 0.98f), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left, bottom }, 40.0f, 0.98f), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left, bottom }, 30.0f, 0.98f, 0.6f), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left, bottom }, 30.0f, 0.98f, 0.0f, false), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, right * -1.0f, top, left, bottom }, 30.0f, 0.98f), 1.0, 1e-3);
}

TEST(third_rebound_after_top_then_left_keeps_the_first_rail_share_to_fifty_one_degrees)
{
    // Sheet drawing 5: top, left, then the right rail at 48.8-50.2 degrees
    // (قيم-0034, charge 0.86-0.98) and 50.5-51.2 (قيم-0035, drawn up to 51.3)
    // kept the first-rail share within 0.07 degrees. Only this order
    // reaches past 47.7 degrees.
    const cv::Point2f top(0, 1), bottom(0, -1), left(1, 0), right(-1, 0);
    const auto firstShare = [](double degrees) { return 1.055 - 0.205 / std::tan(degrees * CV_PI / 180.0); };
    CHECK_NEAR(laterShare({ top, left, right }, 51.3f, 0.98f), firstShare(51.3), 1e-3);
    CHECK_NEAR(laterShare({ top, left, right }, 50.2f, 0.98f), firstShare(50.2), 1e-3);
    CHECK_NEAR(laterShare({ top, left, right }, 48.8f, 0.86f), firstShare(48.8), 1e-3);
    CHECK_NEAR(laterShare({ top, left, right }, 54.0f, 0.98f), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ top, right, left }, 50.2f, 0.98f), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ bottom, left, right }, 50.2f, 0.98f), 1.0, 1e-3);
}

TEST(rails_after_the_second_stay_a_mirror_for_object_balls)
{
    // No object ball has been measured past its second rail (137 tracked
    // object balls of owner strokes in 15 matches: two reached a second
    // rail, none a third), so the cue-ball laws stop at the second rail.
    const cv::Point2f top(0, 1), left(1, 0), right(-1, 0);
    CHECK_NEAR(laterShare({ top, right, left }, 45.0f, 0.98f, 0.0f, false), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left }, 45.0f, 0.98f, 0.0f, false), 1.0, 1e-3);
    CHECK_NEAR(laterShare({ right, top, left, right }, 40.0f, 0.98f, 0.0f, false), 1.0, 1e-3);
}

TEST(first_running_spin_peaks_where_the_cushion_starts_to_slide)
{
    // Gain per dial radius at a first left-rail contact by the spin-free
    // outgoing angle: running spin 1.14 times the base (0.466) up to 20
    // degrees, 1.24 at 22.5, then 0.016 less per degree. Check spin keeps its
    // third of the base.
    const cv::Point2f normal(1, 0), tangent(0, -1);
    const auto gain = [&](float degrees, float spin)
    {
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f outgoing = normal * std::cos(a) + tangent * std::sin(a);
        const auto spun = ReboundCalibration::applySideSpin(outgoing, normal, spin, 0);
        return (spun.dot(tangent) / spun.dot(normal) - outgoing.dot(tangent) / outgoing.dot(normal)) / spin;
    };
    CHECK_NEAR(gain(20.0f, 0.6f), 0.466 * 1.14, 1e-3);
    CHECK_NEAR(gain(21.25f, 0.6f), 0.466 * 1.19, 1e-3);
    CHECK_NEAR(gain(22.5f, 0.6f), 0.466 * 1.24, 1e-3);
    CHECK_NEAR(gain(30.0f, 0.6f), 0.466 * (1.24 - 0.016 * 7.5), 1e-3);
    CHECK_NEAR(gain(37.5f, 0.6f), 0.466, 1e-3);
    CHECK_NEAR(gain(45.0f, 0.6f), 0.466 * 0.88, 1e-3);
    CHECK_NEAR(gain(30.0f, -0.6f), 0.466 * 0.3353, 1e-3);
}

namespace
{
    // Change of the outgoing slope per dial radius at a first contact, for a
    // spin-free rebound `degrees` from the normal. Positive spin runs (widens).
    double firstSpinGain(cv::Point2f normal, float degrees, float spin)
    {
        const cv::Point2f tangent(normal.y, -normal.x);
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f outgoing = normal * std::cos(a) + tangent * std::sin(a);
        const auto spun = ReboundCalibration::applySideSpin(outgoing, normal, spin, 0);
        return (spun.dot(tangent) / spun.dot(normal) - outgoing.dot(tangent) / outgoing.dot(normal)) / std::abs(spin);
    }
}

TEST(first_check_spin_leaves_the_rebound_alone_from_38_degrees)
{
    // قيم-0034 and قيم-0035, sheet drawings 6 and 7: left spin checking on the
    // right rail at 38.5-40.8 degrees spin-free (dial 0.31-0.58, charge
    // 0.68-0.98, nine strokes) left exactly where a center ball goes; the
    // line drew them 1.8-3.4 degrees narrower. A top-rail check at 59.4 and
    // a left-rail one at 77.8 (قيم-0019, قيم-0016) needed nothing either.
    const cv::Point2f left(1, 0), right(-1, 0), top(0, 1);
    CHECK_NEAR(firstSpinGain(right, 38.5f, -0.58f), 0.0, 1e-4);
    CHECK_NEAR(firstSpinGain(right, 40.8f, -0.58f), 0.0, 1e-4);
    CHECK_NEAR(firstSpinGain(right, 40.0f, -0.31f), 0.0, 1e-4);
    CHECK_NEAR(firstSpinGain(top, 59.4f, -0.58f), 0.0, 1e-4);
    CHECK_NEAR(firstSpinGain(left, 77.8f, -0.58f), 0.0, 1e-4);
    // Fading in over the two degrees before; nothing measured between 3 and
    // 38 degrees, so the old check gain stays there.
    CHECK_NEAR(firstSpinGain(right, 37.5f, -0.58f), -0.5 * 0.466 * 0.3353, 1e-3);
    CHECK_NEAR(firstSpinGain(right, 30.0f, -0.58f), -0.466 * 0.3353, 1e-3);
    // Running spin on the same rail and angles is unchanged.
    CHECK_NEAR(firstSpinGain(right, 40.0f, 0.6f), 0.466 * (1.24 - 0.016 * 17.5), 1e-3);
}

TEST(half_running_spin_turns_a_first_side_rail_rebound_less_than_full)
{
    // قيم-0034, sheet drawing 7: right spin at dial 0.35-0.42 running off
    // the right rail at 40.0-47.5 degrees spin-free turned the ball about 0.5-0.7
    // of what the line drew (1.5-2.5 degrees too wide); full spin (0.58-0.62)
    // at the same angles matched. The turn follows the dial past 0.26:
    // 0.55 * (dial - 0.26) / 0.29 of the dial, the same as before from 0.55 on.
    const cv::Point2f left(1, 0), right(-1, 0), bottom(0, -1);
    const auto share = [](double dial) { return 0.55 * (dial - 0.26) / (0.29 * dial); };
    CHECK_NEAR(firstSpinGain(right, 41.0f, 0.38f), firstSpinGain(right, 41.0f, 0.6f) * share(0.38), 1e-3);
    CHECK_NEAR(firstSpinGain(right, 43.0f, 0.42f), firstSpinGain(right, 43.0f, 0.6f) * share(0.42), 1e-3);
    CHECK_NEAR(firstSpinGain(left, 41.0f, 0.38f), firstSpinGain(left, 41.0f, 0.6f) * share(0.38), 1e-3);
    CHECK_NEAR(firstSpinGain(right, 41.0f, 0.6f), 0.466 * (1.24 - 0.016 * 18.5), 1e-3);
    CHECK_NEAR(firstSpinGain(right, 41.0f, 0.56f), firstSpinGain(right, 41.0f, 0.6f), 1e-4);
    // Outside the measured angles, and on the end rails, as before.
    CHECK_NEAR(firstSpinGain(right, 30.0f, 0.38f), firstSpinGain(right, 30.0f, 0.6f), 1e-4);
    CHECK_NEAR(firstSpinGain(right, 51.0f, 0.38f), firstSpinGain(right, 51.0f, 0.6f), 1e-4);
    CHECK_NEAR(firstSpinGain(bottom, 41.0f, 0.38f), firstSpinGain(bottom, 41.0f, 0.6f), 1e-4);
}

TEST(later_running_spin_fades_with_the_rebound_angle)
{
    // Running spin at the third contact, and at a second contact on the top
    // rail: full up to 37 degrees from the normal, none at 50.5, and at most
    // half the other way beyond.
    const auto gain = [](cv::Point2f normal, float degrees, int prior)
    {
        const cv::Point2f tangent(normal.y, -normal.x);
        const float a = float(degrees * CV_PI / 180.0);
        const cv::Point2f outgoing = normal * std::cos(a) + tangent * std::sin(a);
        // Positive spin along the tangent side widens this rebound.
        const auto spun = ReboundCalibration::applySideSpin(outgoing, normal, 0.6f, prior);
        return (spun.dot(tangent) / spun.dot(normal) - outgoing.dot(tangent) / outgoing.dot(normal)) / 0.6f;
    };
    const cv::Point2f left(1, 0), top(0, 1), bottom(0, -1);
    CHECK_NEAR(gain(left, 30.0f, 2), 0.240, 1e-3);
    CHECK_NEAR(gain(left, 37.0f, 2), 0.240, 1e-3);
    CHECK_NEAR(gain(left, 45.0f, 2), 0.240 * 5.5 / 13.5, 1e-3);
    CHECK_NEAR(gain(left, 50.5f, 2), 0.0, 1e-3);
    CHECK_NEAR(gain(left, 65.0f, 2), -0.120, 1e-3);
    CHECK_NEAR(gain(top, 30.0f, 1), 0.240, 1e-3);
    CHECK_NEAR(gain(top, 45.0f, 1), 0.240 * 5.5 / 13.5, 1e-3);
    // A second contact on any other rail keeps its own gain and taper.
    CHECK_NEAR(gain(bottom, 30.0f, 1), 0.3916, 1e-3);
    CHECK_NEAR(gain(bottom, 47.0f, 1), 0.3916 * 0.5, 1e-3);

    // Running and check spin still meet at a perpendicular third rebound.
    const cv::Point2f normal(1, 0), tangent(0, -1);
    const auto straight = ReboundCalibration::applySideSpin(normal, normal, 0.6f, 2);
    const auto mirrored = ReboundCalibration::applySideSpin(normal, normal, -0.6f, 2);
    CHECK_NEAR(straight.dot(tangent) / straight.dot(normal), -mirrored.dot(tangent) / mirrored.dot(normal), 1e-5);
}

namespace
{
    // The cue ball's rebounds of one stroke, from the measured incoming
    // direction at each rail: the signed angle of each rebound from the
    // normal, positive toward the rail's tangent (normal.y, -normal.x).
    struct Rail { cv::Point2f normal; cv::Point2f incoming; };

    std::vector<double> cueRebounds(const std::vector<Rail>& rails, float dial, bool withoutSpin = false)
    {
        ReboundCalibration::ReboundState state;
        std::vector<double> angles;
        for (const auto& rail : rails)
        {
            const auto in = rail.incoming * (1.0f / static_cast<float>(cv::norm(rail.incoming)));
            const auto rebound = ReboundCalibration::cueRebound(in, rail.normal, dial, state);
            const auto out = withoutSpin ? rebound.withoutSpin : rebound.direction;
            const cv::Point2f tangent(rail.normal.y, -rail.normal.x);
            angles.push_back(std::atan2(out.dot(tangent), out.dot(rail.normal)) * 180.0 / CV_PI);
        }
        return angles;
    }

    cv::Point2f arriving(cv::Point2f normal, double degrees)
    {
        // Into the rail at `degrees` from its normal, moving along -tangent.
        const cv::Point2f tangent(normal.y, -normal.x);
        const float a = float(degrees * CV_PI / 180.0);
        return -normal * std::cos(a) - tangent * std::sin(a);
    }
}

TEST(cue_rebound_without_spin_keeps_the_measured_first_rail_share)
{
    // A center-spin first rebound keeps the share of the slope the tracker
    // measured: 0.887 at 50.5 and 0.890 at 51.2 degrees (قيم-0035). While
    // the ball still grips the cushion it keeps 0.6768 (0.6761-0.6773 with
    // whole matches resampled): 127 center-spin first rails met within 25
    // degrees of the normal, owner strokes of قيم-0001..0038, against the
    // rail's own normal; 0.6766-0.6774 at every charge, on every rail and in
    // both halves of the matches. The friction fitted with side spin drew 0.6635.
    const cv::Point2f right(-1, 0);
    const auto share = [&](double degrees)
    {
        // The ball arrives moving along -tangent and leaves the same way.
        const double out = -cueRebounds({ { right, arriving(right, degrees) } }, 0.0f)[0];
        return std::tan(out * CV_PI / 180.0) / std::tan(degrees * CV_PI / 180.0);
    };
    CHECK_NEAR(share(50.5), 0.887, 0.005);
    CHECK_NEAR(share(51.2), 0.890, 0.005);
    CHECK_NEAR(share(10.0), 0.6768, 0.001);
    CHECK_NEAR(share(20.0), 0.6768, 0.001);
    // Straight into a rail, straight back.
    CHECK_NEAR(cueRebounds({ { right, arriving(right, 0.0) } }, 0.0f)[0], 0.0, 1e-4);
}

TEST(a_ball_without_dial_spin_slides_off_the_cushion_where_the_fit_put_it)
{
    // The cushion grips a ball without spin up to slide / into = friction
    // (1 + grip coupling) = 0.5409 (28.41 degrees); past it the rebound
    // slides as fitted: tan(out) = (tan(in) - 0.19471) / 0.94659.
    const cv::Point2f right(-1, 0);
    for (const double degrees : { 28.6, 35.0, 45.0 })
    {
        const double out = -cueRebounds({ { right, arriving(right, degrees) } }, 0.0f)[0];
        const double expected =
            std::atan((std::tan(degrees * CV_PI / 180.0) - 0.19471) / 0.94659) * 180.0 / CV_PI;
        CHECK_NEAR(out, expected, 0.01);
    }
}

TEST(a_ball_without_dial_spin_carries_its_spin_on_smoothly_where_the_grip_ends)
{
    // The spin a first rebound leaves may not jump where the cushion stops
    // gripping: a second rail met while it still grips (its exit follows the
    // carried spin) moves by about 0.003 degrees per 0.01 degree of the first.
    const cv::Point2f right(-1, 0), bottom(0, -1);
    double previous = 0.0, largest = 0.0;
    for (int step = 0; step <= 1500; ++step)
    {
        const double degrees = 20.0 + 0.01 * step;
        const double second = cueRebounds(
            { { right, arriving(right, degrees) }, { bottom, arriving(bottom, 20.0) } }, 0.0f)[1];
        if (step > 0)
            largest = (std::max)(largest, std::abs(second - previous));
        previous = second;
    }
    CHECK_NEAR(largest, 0.0, 0.05);
}

TEST(check_spin_leaves_a_sliding_rebound_as_without_spin)
{
    // Six strokes on the right rail at 43.5-43.7 degrees with check spin
    // (dial -0.31 to -0.58, قيم-0034, قيم-0035) left 0.03 degrees from where
    // a center ball goes: the cushion already slides the ball as far as it can.
    // They arrived moving right and down the screen (قيم-0035 stroke 11).
    const cv::Point2f right(-1, 0);
    for (const float dial : { -0.31f, -0.47f, -0.58f })
    {
        const std::vector<Rail> rails{ { right, { 0.722861f, 0.690993f } } };
        CHECK_NEAR(cueRebounds(rails, dial)[0], cueRebounds(rails, 0.0f)[0], 0.1);
    }
}

TEST(side_spin_turns_a_straight_rebound_toward_its_side)
{
    // Twenty strokes into a rail within 3 degrees of the normal with full
    // spin came back 8-13 degrees to the spin's side, whichever side the
    // ball arrived from.
    const cv::Point2f left(1, 0);
    const double plus = cueRebounds({ { left, arriving(left, 0.0) } }, 0.6f)[0];
    const double minus = cueRebounds({ { left, arriving(left, 0.0) } }, -0.6f)[0];
    CHECK(std::abs(plus) > 8.0 && std::abs(plus) < 13.0);
    CHECK_NEAR(plus, -minus, 1e-4);
    // قيم-0030 stroke 15: 0.55 degrees off the left rail's normal, dial 0.60.
    CHECK_NEAR(cueRebounds({ { left, { -0.999953f, 0.009666f } } }, 0.6011f)[0], 11.07, 0.5);
}

TEST(cue_rebound_carries_the_spin_from_rail_to_rail)
{
    // Whole measured strokes, each rail from the incoming direction the
    // tracker saw there; the spin the cushions leave goes on to the next rail.
    // قيم-0035 stroke 11: right, bottom, left rails, check spin -0.58.
    const auto d6 = cueRebounds({ { { -1, 0 }, { 0.722861f, 0.690993f } },
        { { 0, -1 }, { -0.779252f, 0.626711f } }, { { 1, 0 }, { -0.742488f, -0.66986f } } }, -0.5796f);
    CHECK_NEAR(d6[0], 38.81, 0.3);
    CHECK_NEAR(d6[1], 47.94, 0.3);
    CHECK_NEAR(d6[2], 36.78, 0.3);
    // قيم-0036 stroke 4, the same path mirrored (left, bottom, right) with
    // right spin, where the earlier law drew the first rebound 4 degrees narrow.
    const auto mirror = cueRebounds({ { { 1, 0 }, { -0.785349f, 0.619053f } },
        { { 0, -1 }, { 0.846898f, 0.531755f } }, { { -1, 0 }, { 0.828807f, -0.559535f } } }, 0.6007f);
    CHECK_NEAR(mirror[0], -32.12, 0.3);
    CHECK_NEAR(mirror[1], -55.98, 0.3);
    CHECK_NEAR(mirror[2], -27.01, 0.3);
    // قيم-0036 stroke 44: check spin into the right rail at 26 degrees, then
    // running spin on the left rail (4-6 degrees off with the earlier laws).
    const auto narrow = cueRebounds({ { { -1, 0 }, { 0.899962f, 0.435968f } },
        { { 1, 0 }, { -0.956375f, 0.292142f } }, { { 0, -1 }, { 0.91522f, 0.402954f } },
        { { -1, 0 }, { 0.910539f, -0.413424f } } }, -0.5803f);
    CHECK_NEAR(narrow[0], 16.99, 0.3);
    CHECK_NEAR(narrow[1], -23.76, 0.5);
    CHECK_NEAR(narrow[2], -65.58, 0.3);
    CHECK_NEAR(narrow[3], -29.17, 0.6);
}

TEST(cue_rebound_leaves_a_third_rail_as_measured_with_and_without_spin)
{
    // Each rail from the incoming direction the tracker saw there. Where the
    // cushion grips, the spin the ball carries on to the next rail changes
    // 1.61 times as much as its speed along the rail, while the exit is set
    // by 1.78: with one coupling for both, third rails came off 0.24 degrees
    // from where the ball went (median, 58 owner third rails of
    // قيم-0001..0038), these two by 0.23 and 0.27.
    // قيم-0025 (2026-12-07_22-26-08, 664.17 s): left, bottom, right, the dial
    // at its center, charge 0.98.
    const auto plain = cueRebounds({ { { 1, 0 }, { -0.736968f, 0.675928f } },
        { { 0, -1 }, { 0.795258f, 0.606271f } }, { { -1, 0 }, { 0.762911f, -0.646504f } } }, 0.0091f);
    CHECK_NEAR(plain[0], -37.32, 0.1);
    CHECK_NEAR(plain[1], -49.72, 0.1);
    CHECK_NEAR(plain[2], -39.61, 0.1);
    // قيم-0023 (2026-12-07_21-44-56, 958.33 s): top, left, bottom, full left
    // spin, charge 0.83.
    const auto spun = cueRebounds({ { { 0, 1 }, { -0.053168f, -0.998586f } },
        { { 1, 0 }, { -0.253524f, 0.967329f } }, { { 0, -1 }, { 0.252850f, 0.967505f } } }, -0.5803f);
    CHECK_NEAR(spun[0], -14.69, 0.1);
    CHECK_NEAR(spun[1], -75.35, 0.1);
    CHECK_NEAR(spun[2], -22.74, 0.1);
}

TEST(the_full_left_and_right_dials_turn_a_gripping_rebound_alike)
{
    // A full dial reads +0.601 to the right and -0.579 to the left (owner
    // strokes of قيم-0001..0038), and +0.009 with no spin set: both sides lie
    // 0.59 from the dial's center. A rebound the cushion still grips, here
    // with running spin at 45 degrees, depends on the spin's size, so the two
    // sides come off as each other's mirror image.
    const cv::Point2f left(1, 0), right(-1, 0);
    const auto in = arriving(left, -45.0);
    const double a = cueRebounds({ { left, in } }, 0.6009f)[0];
    const double b = cueRebounds({ { right, { -in.x, in.y } } }, -0.5793f)[0];
    CHECK_NEAR(a, -b, 0.1);
}

TEST(a_cue_rebound_turns_smoothly_where_the_grip_ends)
{
    // Without spin the cushion grips up to 28.41 degrees, where the rubbing it
    // needs reaches friction (slide / into = 0.19471 (1 + 1.77776)). From 20
    // to 40 degrees in steps of 0.02, the ball comes off, and carries spin on
    // to the next rail, without a jump.
    const cv::Point2f left(1, 0), top(0, 1);
    const auto path = [&](double degrees) {
        return cueRebounds({ { left, arriving(left, degrees) }, { top, { -0.6f, -0.8f } } }, 0.0091f);
    };
    double largest[2] = { 0.0, 0.0 };
    auto last = path(20.0);
    for (int step = 1; step <= 1000; ++step)
    {
        const auto next = path(20.0 + 0.02 * step);
        for (int rail = 0; rail < 2; ++rail)
            largest[rail] = (std::max)(largest[rail], std::abs(next[rail] - last[rail]));
        last = next;
    }
    CHECK(largest[0] < 0.05);
    CHECK(largest[1] < 0.05);
}

TEST(a_dial_at_its_center_or_at_zero_turns_no_rebound)
{
    // With no spin set the dial reads +0.0091; a reading of 0 is as near its
    // center. Both come off every rail as a rebound without spin.
    const std::vector<Rail> path{ { { 1, 0 }, arriving({ 1, 0 }, 40.0) }, { { 0, 1 }, { -0.6f, -0.8f } },
        { { 1, 0 }, { -0.7f, 0.714f } } };
    const auto centered = cueRebounds(path, 0.0091f), zero = cueRebounds(path, 0.0f);
    const auto plain = cueRebounds(path, 0.0091f, true);
    for (std::size_t i = 0; i < path.size(); ++i)
    {
        CHECK_NEAR(centered[i], zero[i], 1e-6);
        CHECK_NEAR(centered[i], plain[i], 1e-6);
    }
}

TEST(cue_rebound_mirrors_with_the_table)
{
    // The same stroke reflected left to right, with the dial reflected about
    // its center (+0.0091, where it reads with no spin set), comes off every
    // rail at the reflected angle.
    const auto reflect = [](cv::Point2f v) { return cv::Point2f(-v.x, v.y); };
    const std::vector<Rail> path{ { { -1, 0 }, arriving({ -1, 0 }, 37.0) }, { { 0, 1 }, { -0.6f, -0.8f } },
        { { 1, 0 }, { -0.7f, 0.714f } } };
    std::vector<Rail> mirrored;
    for (const auto& rail : path)
        mirrored.push_back({ reflect(rail.normal), reflect(rail.incoming) });
    for (const float dial : { 0.0f, 0.35f, -0.6f })
    {
        const auto a = cueRebounds(path, dial), b = cueRebounds(mirrored, 2.0f * 0.0091f - dial);
        for (std::size_t i = 0; i < a.size(); ++i)
            CHECK_NEAR(a[i], -b[i], 1e-3);
    }
}

TEST(follow_and_draw_turn_the_first_side_rail_as_measured)
{
    // قيم-0037: full follow (dial up +0.585) or full draw (-0.596) with the
    // side centered, into a side rail at 35-38 degrees as the first rail.
    // Follow came off 1.07 degrees wider than the friction law (5 strokes,
    // charge 0.70-0.98), draw 1.59 narrower (3 strokes, charge 0.70).
    // Stroke 25 (follow, in at 37.7) left at 32.7 degrees, stroke 53 (draw,
    // in at 35.1) at 26.7.
    const auto outAngle = [](cv::Point2f normal, double degreesIn, float side, float vertical,
        std::optional<float> power)
    {
        ReboundCalibration::ReboundState state;
        const auto in = arriving(normal, degreesIn);
        const auto rebound = ReboundCalibration::cueRebound(in, normal, side, state);
        const auto out = ReboundCalibration::followAtFirstRail(rebound.direction, in, normal, side, vertical, power);
        const cv::Point2f tangent(normal.y, -normal.x);
        // The ball arrives moving along -tangent and leaves the same way.
        return -std::atan2(out.dot(tangent), out.dot(normal)) * 180.0 / CV_PI;
    };
    const cv::Point2f right(-1, 0), left(1, 0), top(0, 1);
    CHECK_NEAR(outAngle(right, 37.7, 0.0f, 0.585f, 0.73f), 32.7, 0.25);
    CHECK_NEAR(outAngle(right, 35.1, 0.0f, -0.596f, 0.71f), 26.7, 0.25);
    const double base = outAngle(right, 36.5, 0.0f, 0.0f, 0.70f);
    CHECK_NEAR(outAngle(right, 36.5, 0.0f, 0.585f, 0.98f) - base, 1.07, 0.01);
    CHECK_NEAR(outAngle(right, 36.5, 0.01f, -0.596f, 0.70f) - outAngle(right, 36.5, 0.01f, 0.0f, 0.70f), -1.59, 0.01);
    CHECK_NEAR(outAngle(left, 36.5, 0.0f, 0.585f, 0.70f) - outAngle(left, 36.5, 0.0f, 0.0f, 0.70f), 1.07, 0.01);
    // Only where it was measured. A dial short of full (قيم-0036 stroke 27,
    // draw -0.12 with half side spin, left the law's line: 0.00 degrees),
    // side spin with it, a charge under 0.65 or none, an end rail, or a rail
    // met outside 32-42 degrees (قيم-0019 stroke 39, follow at 11 degrees,
    // went the other way) keep the law.
    CHECK_NEAR(outAngle(right, 36.5, 0.0f, 0.01f, 0.70f), base, 1e-4);
    CHECK_NEAR(outAngle(right, 36.5, 0.0f, -0.123f, 0.98f), base, 1e-4);
    CHECK_NEAR(outAngle(right, 36.5, 0.0f, 0.40f, 0.98f), base, 1e-4);
    const double half = outAngle(right, 39.8, 0.381f, 0.0f, 0.98f);
    CHECK_NEAR(outAngle(right, 39.8, 0.381f, -0.596f, 0.98f), half, 1e-4);
    CHECK_NEAR(outAngle(right, 39.8, 0.20f, 0.585f, 0.98f), outAngle(right, 39.8, 0.20f, 0.0f, 0.98f), 1e-4);
    CHECK_NEAR(outAngle(right, 36.5, 0.0f, 0.585f, 0.50f), base, 1e-4);
    CHECK_NEAR(outAngle(right, 36.5, 0.0f, 0.585f, std::nullopt), base, 1e-4);
    CHECK_NEAR(outAngle(top, 36.5, 0.0f, 0.585f, 0.70f), outAngle(top, 36.5, 0.0f, 0.0f, 0.70f), 1e-4);
    CHECK_NEAR(outAngle(right, 11.2, 0.0f, 0.585f, 0.98f), outAngle(right, 11.2, 0.0f, 0.0f, 0.98f), 1e-4);
    CHECK_NEAR(outAngle(right, 50.0, 0.0f, 0.585f, 0.70f), outAngle(right, 50.0, 0.0f, 0.0f, 0.70f), 1e-4);
}

TEST(the_engine_turns_the_first_side_rail_by_the_dials_follow)
{
    // A stroke from the middle of the table into the right rail at 36.5
    // degrees, charge 0.70: with full follow the leg off the rail is 1.07
    // degrees wider than with the dial centered, with full draw 1.59
    // narrower; the leg into the rail is the same.
    const auto table = tableOfUnknownShape();
    const cv::Point2f start = tableCenter(table) + cv::Point2f(0.0f, -150.0f);
    const float a = static_cast<float>(36.5 * CV_PI / 180.0);
    const auto aim = aimAlong(start, { std::cos(a), -std::sin(a) });
    const auto run = [&](float vertical)
    {
        return PhysicsEngine{}.predict(table, { ball(start, true) }, aim, 0.70f, PredictionScope::CueAndObject,
            nullptr, 0.0f, nullptr, vertical);
    };
    const auto plain = run(0.0f), follow = run(0.585f), draw = run(-0.596f);
    CHECK(plain.valid && follow.valid && draw.valid);
    CHECK(plain.cuePath.size() >= 2 && follow.cuePath.size() >= 2 && draw.cuePath.size() >= 2);
    if (plain.cuePath.size() < 2 || follow.cuePath.size() < 2 || draw.cuePath.size() < 2)
        return;
    CHECK(plain.cuePath[0].endType == CollisionType::Cushion);
    CHECK_NEAR(plain.cuePath[0].contactNormal.x, -1.0, 1e-4);
    CHECK_NEAR(cv::norm(follow.cuePath[0].end - plain.cuePath[0].end), 0.0, 1e-3);
    const auto fromNormal = [](const TrajectorySegment& leg)
    {
        const auto d = unit(leg);
        return std::atan2(std::abs(d.y), std::abs(d.x)) * 180.0 / CV_PI;
    };
    CHECK_NEAR(fromNormal(follow.cuePath[1]) - fromNormal(plain.cuePath[1]), 1.07, 0.01);
    CHECK_NEAR(fromNormal(draw.cuePath[1]) - fromNormal(plain.cuePath[1]), -1.59, 0.01);
}

TEST(cue_rebound_without_spin_is_the_same_stroke_struck_at_the_center)
{
    // The spin-free rebound the live learner compares against is what the
    // same stroke would do with the dial at the center.
    const std::vector<Rail> path{ { { -1, 0 }, arriving({ -1, 0 }, 37.0) }, { { 0, 1 }, { -0.6f, -0.8f } },
        { { 1, 0 }, { -0.7f, 0.714f } } };
    const auto plain = cueRebounds(path, 0.0f);
    const auto spun = cueRebounds(path, 0.6f, true);
    for (std::size_t i = 0; i < plain.size(); ++i)
        CHECK_NEAR(spun[i], plain[i], 1e-4);
    // A dial reading under 0.025 is the center.
    const auto quiet = cueRebounds(path, 0.02f);
    for (std::size_t i = 0; i < plain.size(); ++i)
        CHECK_NEAR(quiet[i], plain[i], 1e-4);
}

TEST(cue_rebound_keeps_the_speed_the_cushion_leaves)
{
    // The speed out of the rail as a share of the speed in: the cushion's
    // return of the speed into it and its rubbing along it.
    const cv::Point2f right(-1, 0);
    ReboundCalibration::ReboundState state;
    CHECK_NEAR(ReboundCalibration::cueRebound(arriving(right, 45.0), right, 0.0f, state).speedShare, 0.8788, 0.001);
    ReboundCalibration::ReboundState straight;
    CHECK_NEAR(ReboundCalibration::cueRebound(arriving(right, 0.0), right, 0.0f, straight).speedShare, 0.94659, 0.001);
}

TEST(a_rail_leaves_the_distance_of_the_speed_it_keeps)
{
    // 83 owner strokes that rolled to rest touching no ball (قيم-0026 to
    // قيم-0036, 79 of them off three rails or more) stopped where the budget
    // put them when each rail kept 1.0326 times the cushion's speed share.
    const cv::Rect2f bounds = referenceTable().powerReferenceBounds;
    CHECK_NEAR(ReboundCalibration::travelAfterCushion(1000.0f, 0.8818f, bounds),
        ReboundCalibration::travelAfterImpact(1000.0f, 0.8818f * 1.0326f, bounds), 0.01);
    // Spin the rail turns into speed (a share past 1 on the running side of a
    // shallow contact) sends the ball on faster than it arrived, not at most
    // as fast: the speed out is the speed in times the share and the factor.
    for (const float share : { 0.99f, 1.03f })
    {
        const float left = ReboundCalibration::travelAfterCushion(1000.0f, share, bounds);
        CHECK(left > 1000.0f);
        CHECK_NEAR(ReboundCalibration::arrivalSpeed(left, bounds),
            ReboundCalibration::arrivalSpeed(1000.0f, bounds) * share * 1.0326f, 0.5);
    }
    // A ball impact still gives no ball more than the speed that arrived.
    CHECK_NEAR(ReboundCalibration::travelAfterImpact(1000.0f, 1.2f, bounds), 1000.0f, 0.01);
}

TEST(the_line_spends_the_speed_each_rail_takes)
{
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table) + cv::Point2f(0, 250);
    const cv::Point2f aim = cv::Point2f(1.0f, 0.8f) * (1.0f / std::hypot(1.0f, 0.8f));
    const float power = 0.9f;
    const auto result = PhysicsEngine{}.predict(table, { ball(start, true) }, aimAlong(start, aim), power,
        PredictionScope::CueAndObject, nullptr, 0.0f);
    CHECK(result.cuePath.size() >= 3);
    CHECK(result.cuePath.back().endType == CollisionType::Rest);
    float remaining = *ReboundCalibration::shotTravelDistance(table.powerReferenceBounds, power);
    ReboundCalibration::ReboundState state;
    for (std::size_t i = 0; i + 1 < result.cuePath.size(); ++i)
    {
        const auto& leg = result.cuePath[i];
        remaining -= static_cast<float>(cv::norm(leg.end - leg.start));
        const auto rebound = ReboundCalibration::cueRebound(unit(leg), leg.contactNormal, 0.0f, state);
        remaining = ReboundCalibration::travelAfterCushion(remaining, rebound.speedShare, table.powerReferenceBounds);
    }
    const auto& last = result.cuePath.back();
    CHECK_NEAR(cv::norm(last.end - last.start), remaining, 0.5);
}

TEST(a_faster_ball_turns_deeper_in_the_rail)
{
    // 310 owner contacts (قيم-0026 to قيم-0036, every charge): the ball's
    // center turned 3.63 px deeper for each 1000 px/s it came into the rail
    // with, on the line at their median 930 px/s.
    const cv::Rect2f bounds = referenceTable().powerReferenceBounds;
    const float scale = ReboundCalibration::tableHeight(bounds) / 1360.0f;
    CHECK_NEAR(ReboundCalibration::contactDepth(930.0f * scale, bounds), 0.0, 0.01);
    CHECK_NEAR(ReboundCalibration::contactDepth(1930.0f * scale, bounds), 3.63 * scale, 0.01);
    CHECK_NEAR(ReboundCalibration::contactDepth(430.0f * scale, bounds), -1.815 * scale, 0.01);
}

TEST(the_line_turns_where_a_ball_of_its_speed_turns)
{
    const auto table = tableOfUnknownShape();
    const cv::Rect2f& bounds = table.powerReferenceBounds;
    const float line = table.bounds.x + table.bounds.width;
    const auto firstContact = [&](cv::Point2f start, cv::Point2f aim, float power)
    {
        const auto result = PhysicsEngine{}.predict(table, { ball(start, true) }, aimAlong(start, aim), power,
            PredictionScope::CueAndObject, nullptr, 0.0f);
        CHECK(result.cuePath.size() >= 2);
        CHECK(result.cuePath.front().endType == CollisionType::Cushion);
        return result.cuePath.front().end;
    };
    const auto depthAt = [&](float pathToLine, float into, float power)
    {
        const float remaining = *ReboundCalibration::shotTravelDistance(bounds, power) - pathToLine;
        return ReboundCalibration::contactDepth(ReboundCalibration::arrivalSpeed(remaining, bounds) * into, bounds);
    };
    // A hard stroke straight into the right rail (clear of the side pocket) turns past the line.
    const auto start = tableCenter(table) + cv::Point2f(0.0f, 250.0f);
    const float hard = depthAt(line - start.x, 1.0f, 0.9f);
    CHECK(hard > 1.0f);
    CHECK_NEAR(firstContact(start, { 1.0f, 0.0f }, 0.9f).x, line + hard, 0.05);
    // A soft glancing one turns before it, back along its own path.
    const auto near = tableCenter(table) + cv::Point2f(200.0f, 0.0f);
    const float into = std::cos(70.0f * static_cast<float>(CV_PI) / 180.0f);
    const cv::Point2f glancing(into, -std::sin(70.0f * static_cast<float>(CV_PI) / 180.0f));
    const float soft = depthAt((line - near.x) / into, into, 0.5f);
    CHECK(soft < -1.0f);
    const auto contact = firstContact(near, glancing, 0.5f);
    CHECK_NEAR(contact.x, line + soft, 0.05);
    CHECK_NEAR(contact.y, near.y + glancing.y * (line + soft - near.x) / into, 0.05);
}

TEST(rail_lines_sit_where_the_center_of_the_cue_balls_outline_turned)
{
    // The meeting points of the tracked lines into and out of 282 owner
    // contacts on rails 1-3 (قيم-0026 to قيم-0036, every charge) put the
    // lines at 222.67, 854.34, 662.81 and 1958.57. Those tracks were of the
    // logged motion center, which sat 1.0 px left of and 3.25 px above the
    // center of the ball's outline on 1600+ moving frames at every speed. The
    // line and the motion now start at the outline center (cf5f940), so the
    // lines are in that frame too.
    const auto lines = ReboundCalibration::contactBounds(cv::Rect(190, 638, 698, 1360)).measured;
    CHECK_NEAR(lines.x, 223.67, 0.3);
    CHECK_NEAR(lines.x + lines.width, 855.34, 0.3);
    CHECK_NEAR(lines.y, 666.06, 0.3);
    CHECK_NEAR(lines.y + lines.height, 1961.82, 0.3);
}

TEST(engine_draws_the_cue_ball_off_a_rail_with_the_cue_rebound)
{
    const auto table = referenceTable();
    const auto start = tableCenter(table) + cv::Point2f(0, 250);
    const cv::Point2f aim = cv::Point2f(1.0f, 0.8f) * (1.0f / std::hypot(1.0f, 0.8f));
    for (const float dial : { 0.0f, 0.6f, -0.58f })
    {
        const auto result = PhysicsEngine{}.predict(table, { ball(start, true) }, aimAlong(start, aim),
            std::nullopt, PredictionScope::Full, nullptr, dial);
        CHECK(result.cuePath.size() >= 3);
        CHECK(result.cuePath[0].endType == CollisionType::Cushion);
        ReboundCalibration::ReboundState state;
        const auto first = ReboundCalibration::cueRebound(aim, result.cuePath[0].contactNormal, dial, state);
        CHECK_NEAR(unit(result.cuePath[1]).x, first.direction.x, 1e-4);
        CHECK_NEAR(unit(result.cuePath[1]).y, first.direction.y, 1e-4);
        const auto second = ReboundCalibration::cueRebound(first.direction, result.cuePath[1].contactNormal, dial, state);
        CHECK_NEAR(unit(result.cuePath[2]).x, second.direction.x, 1e-4);
        CHECK_NEAR(unit(result.cuePath[2]).y, second.direction.y, 1e-4);
    }
}

TEST(invalid_power_is_ignored)
{
    const cv::Rect2f bounds(0, 0, 600, 1200);
    CHECK(!ReboundCalibration::shotTravelDistance(bounds, std::nullopt));
    CHECK(!ReboundCalibration::shotTravelDistance(bounds, -0.1f));
    CHECK(!ReboundCalibration::shotTravelDistance(bounds, 1.2f));
    CHECK(!ReboundCalibration::shotTravelDistance(bounds, std::nanf("")));
    CHECK(ReboundCalibration::shotTravelDistance(bounds, 1.0f).has_value());
}

TEST(weak_power_scales_travel_by_kinetic_energy)
{
    // Below the lowest measured pull (0.40) travel follows power squared and
    // joins the fitted range without a step.
    const cv::Rect2f bounds(0, 0, 600, 1200);
    const auto atLimit = ReboundCalibration::shotTravelDistance(bounds, 0.40f);
    const auto justBelow = ReboundCalibration::shotTravelDistance(bounds, 0.3999f);
    const auto half = ReboundCalibration::shotTravelDistance(bounds, 0.20f);
    CHECK(atLimit && justBelow && half);
    CHECK_NEAR(*justBelow, *atLimit, 0.01 * *atLimit);
    CHECK_NEAR(*half, 0.25f * *atLimit, 0.01 * *atLimit);
    CHECK(*ReboundCalibration::shotTravelDistance(bounds, 0.0f) == 0.0f);
}

TEST(invalid_input_produces_no_prediction)
{
    const auto table = referenceTable();
    const auto start = tableCenter(table);
    PhysicsEngine engine;
    CHECK(!engine.predict(table, {}, aimAlong(start, {1, 0})).valid);
    CHECK(!engine.predict(table, {ball(start, false)}, aimAlong(start, {1, 0})).valid);
    DetectedAim invalid;
    CHECK(!engine.predict(table, {ball(start, true)}, invalid).valid);
    TableModel empty;
    CHECK(!engine.predict(empty, {ball(start, true)}, aimAlong(start, {1, 0})).valid);
}

TEST(prediction_covers_four_cushions)
{
    // A shallow diagonal without a power reading reaches every rail in turn.
    const auto table = tableOfUnknownShape();
    const auto start = tableCenter(table) + cv::Point2f(40, 70);
    const auto aim = aimAlong(start, {0.31f, 1.0f});
    const auto countCushions = [](const PhysicsResult& result)
    {
        int cushions = 0;
        for (const auto& leg : result.cuePath)
            cushions += leg.endType == CollisionType::Cushion;
        return cushions;
    };

    // The full prediction stops at the fourth cushion.
    const auto full = PhysicsEngine{}.predict(table, {ball(start, true)}, aim);
    CHECK(full.valid);
    checkContiguous(full.cuePath);
    CHECK(countCushions(full) == 4);
    CHECK(full.cuePath.size() == 4);

    // The live preview also draws the leg after the fourth rebound, up to
    // its next event, without reflecting there.
    const auto live = PhysicsEngine{}.predict(table, {ball(start, true)}, aim, std::nullopt,
        PredictionScope::CueAndObject);
    CHECK(live.valid);
    checkContiguous(live.cuePath);
    CHECK(countCushions(live) == 4);
    CHECK(live.cuePath.size() == 5);
    CHECK(live.cuePath.back().endType != CollisionType::Cushion);
}

TEST(direction_error_is_signed_counterclockwise_in_image_coordinates)
{
    CHECK_NEAR(TrajectoryValidator::signedDirectionError({1, 0}, {0, 1}), 90.0, 1e-9);
    CHECK_NEAR(TrajectoryValidator::signedDirectionError({1, 0}, {0, -1}), -90.0, 1e-9);
    CHECK_NEAR(TrajectoryValidator::signedDirectionError({1, 0}, {1, 0}), 0.0, 1e-9);
}

TEST(validator_compares_matching_paths_without_error)
{
    const std::vector<TrajectorySegment> path{
        {{0, 0}, {100, 0}}, {{100, 0}, {100, 50}}};
    const auto result = TrajectoryValidator::compare(path, path);
    CHECK(result.complete);
    CHECK(result.segments.size() == 2);
    for (const auto& error : result.segments)
    {
        CHECK_NEAR(error.endpointPixels, 0.0, 1e-9);
        CHECK_NEAR(error.crossTrackPixels, 0.0, 1e-9);
        CHECK_NEAR(error.directionDegrees, 0.0, 1e-9);
    }

    const std::vector<TrajectorySegment> broken{
        {{0, 0}, {100, 0}}, {{120, 0}, {120, 50}}};
    const auto partial = TrajectoryValidator::compare(path, broken);
    CHECK(!partial.complete);
    CHECK(partial.segments.size() == 1);
}

TEST(drawable_prefix_stops_when_a_leg_leaves_the_table)
{
    const auto table = referenceTable();
    const auto c = tableCenter(table);
    const std::vector<TrajectorySegment> path{
        {c, c + cv::Point2f(100, 0)},
        {c + cv::Point2f(100, 0), c + cv::Point2f(100, 2000)}};
    CHECK(TrajectoryValidator::drawablePrefix(path, table, radius) == 1);
}

TEST(motion_tracker_measures_constant_velocity)
{
    const auto table = referenceTable();
    MotionTracker tracker;
    const auto start = tableCenter(table);
    const cv::Point2f velocity(600.0f, -150.0f);
    TimedCueMotion motion;
    for (int i = 0; i < 12; ++i)
    {
        const double t = i / 60.0;
        motion = tracker.observeCue(start + velocity * static_cast<float>(t), t, table);
    }
    CHECK(motion.moving);
    CHECK(motion.velocity.has_value());
    CHECK_NEAR(motion.velocity->x, velocity.x, 1.0);
    CHECK_NEAR(motion.velocity->y, velocity.y, 1.0);
}

TEST(motion_tracker_ignores_a_stationary_ball)
{
    const auto table = referenceTable();
    MotionTracker tracker;
    const auto start = tableCenter(table);
    TimedCueMotion motion;
    for (int i = 0; i < 12; ++i)
        motion = tracker.observeCue(start + cv::Point2f(0.1f * (i % 2), 0), i / 60.0, table);
    CHECK(!motion.moving);
    CHECK(!motion.velocity.has_value());
}

TEST(motion_tracker_locates_a_cushion_contact)
{
    const auto table = referenceTable();
    const float wall = table.bounds.x + table.bounds.width;
    const cv::Point2f impact(wall, tableCenter(table).y + 250.0f);
    const cv::Point2f incoming(900.0f, 300.0f);
    const cv::Point2f outgoing(-700.0f, 260.0f);
    constexpr double contactTime = 0.5;

    MotionTracker tracker;
    std::optional<ObservedCushionContact> contact;
    for (int i = 0; i < 60; ++i)
    {
        const double t = i / 60.0 + 0.004;
        const auto dt = static_cast<float>(t - contactTime);
        const auto position = t < contactTime ? impact + incoming * dt : impact + outgoing * dt;
        auto motion = tracker.observeCue(position, t, table);
        if (motion.contact && !contact)
            contact = motion.contact;
    }
    CHECK(contact.has_value());
    CHECK(contact->sample.cushionNormal == cv::Point2f(-1, 0));
    CHECK_NEAR(contact->sample.impactPosition.x, impact.x, 0.5);
    CHECK_NEAR(contact->sample.impactPosition.y, impact.y, 0.5);
    CHECK_NEAR(contact->timestamp, contactTime, 0.002);
    CHECK_NEAR(contact->sample.incomingVelocity.x, incoming.x, 2.0);
    CHECK_NEAR(contact->sample.outgoingVelocity.x, outgoing.x, 2.0);
}

TEST(motion_tracker_measures_the_rebound_after_the_ball_leaves_the_cushion)
{
    // In recorded games a slow ball stays on the cushion for a frame or two
    // and slides along it before it leaves (shot 3 of 2026-12-03 23:34: two
    // samples within 0.16 radii of the rail, then a straight leg at 40
    // degrees). Those samples are not on the outgoing line.
    const auto table = referenceTable();
    const cv::Point2f normal(-1, 0), tangent(0, 1);
    const float wall = table.bounds.x + table.bounds.width;
    const cv::Point2f impact(wall, tableCenter(table).y - 150.0f);
    constexpr double fps = 40.0, contactTime = 0.5, onCushion = 0.05;
    const auto heading = [&](float degrees) {
        const float a = degrees * static_cast<float>(CV_PI / 180.0);
        return -normal * std::cos(a) + tangent * std::sin(a);
    };
    for (const float speed : {650.0f, 380.0f})
    {
        const auto incoming = heading(35.0f) * speed;
        const auto outgoing = (normal * std::cos(0.698f) + tangent * std::sin(0.698f)) * (0.8f * speed);
        const auto leave = impact + tangent * (incoming.dot(tangent) * static_cast<float>(onCushion));
        MotionTracker tracker;
        std::optional<ObservedCushionContact> contact;
        for (int i = 0; i < 40; ++i)
        {
            const double t = i / fps + 0.011;
            const auto dt = static_cast<float>(t - contactTime);
            cv::Point2f position;
            if (t < contactTime)
                position = impact + incoming * dt;
            else if (t < contactTime + onCushion)
                position = impact + tangent * (incoming.dot(tangent) * dt) + normal * (0.15f * radius);
            else
                position = leave + outgoing * static_cast<float>(t - contactTime - onCushion);
            const auto motion = tracker.observeCue(position, t, table);
            if (motion.contact && !contact)
                contact = motion.contact;
        }
        CHECK(contact.has_value());
        if (!contact)
            continue;
        CHECK(contact->sample.cushionNormal == normal);
        CHECK_NEAR(contact->timestamp, contactTime + 0.5 * onCushion, 0.5 * onCushion + 0.01);
        CHECK_NEAR(TrajectoryValidator::signedDirectionError(outgoing, contact->sample.outgoingVelocity), 0.0, 0.5);
        CHECK_NEAR(TrajectoryValidator::signedDirectionError(incoming, contact->sample.incomingVelocity), 0.0, 0.5);
    }
}

TEST(motion_tracker_keeps_an_approaching_sample_off_the_outgoing_side)
{
    // Shot 8 of 2026-12-03 23:34, a slow ball into the bottom rail. The
    // sample at 268.891 is still approaching: the one at 268.915 is 0.8
    // radii deeper. On that frame the full-frame detection gave a radius of
    // 20.1 instead of 18, which widened the residual allowance, and a split
    // with 268.891 on the outgoing side measured 29.7 degrees. The video
    // shows the ball leaving at 24.4 degrees.
    const auto table = TableGeometry{}.build(referenceRect(), referencePockets(), 20.1f);
    constexpr std::array<std::array<double, 3>, 23> samples{{
        {268.613035, 392.014434814, 1746.16760254}, {268.64207, 408.836395264, 1773.2064209},
        {268.663262, 414.459014893, 1781.82885742}, {268.684034, 419.87008667, 1790.93823242},
        {268.71263, 436.218505859, 1816.78161621}, {268.741308, 446.862609863, 1833.76574707},
        {268.764933, 462.491516113, 1858.76721191}, {268.796062, 482.585205078, 1890.7767334},
        {268.81613, 487.542114258, 1898.89904785}, {268.842851, 502.178741455, 1922.15124512},
        {268.862615, 506.874542236, 1929.75097656}, {268.890996, 516.406921387, 1944.77490234},
        {268.915266, 525.730407715, 1959.69750977}, {268.943779, 538.262023926, 1932.02502441},
        {268.971334, 547.244934082, 1912.60961914}, {268.994694, 553.208007812, 1899.80883789},
        {269.019351, 558.950439453, 1886.65332031}, {269.045521, 564.658752441, 1874.15136719},
        {269.07098, 570.278564453, 1861.90270996}, {269.094707, 578.516845703, 1843.82922363},
        {269.118727, 583.743530273, 1832.10314941}, {269.150975, 589.285949707, 1820.71350098},
        {269.175011, 594.257324219, 1809.11694336}}};
    MotionTracker tracker;
    std::optional<ObservedCushionContact> contact;
    for (const auto& [t, x, y] : samples)
    {
        const auto motion = tracker.observeCue({static_cast<float>(x), static_cast<float>(y)}, t, table);
        if (motion.contact && !contact)
            contact = motion.contact;
    }
    CHECK(contact.has_value());
    if (!contact)
        return;
    CHECK(contact->sample.cushionNormal == cv::Point2f(0, -1));
    const auto& out = contact->sample.outgoingVelocity;
    CHECK_NEAR(std::atan2(std::abs(out.x), -out.y) * 180.0 / CV_PI, 24.4, 0.5);
}

TEST(motion_tracker_measures_no_rebound_across_the_next_rail)
{
    // Shot 17 of 2026-12-03 20:45, along the top rail at 74 degrees into the
    // top-left corner. The ball meets the left rail at 473.721, 0.14 s after
    // the top one. With the drawn radius of 20.4 pixels, two samples are
    // still on the top cushion and the clear ones left cover only 0.076 s
    // until the frame after the left-rail contact. Fitted through that
    // frame, the line left the top rail at 71.2 degrees. The video shows
    // 74.1. With the 17.7 pixels of the launch frame's circle fit, one
    // sample is on the cushion and the leg is measured before the corner.
    constexpr std::array<std::array<double, 3>, 15> samples{{
        {473.384309, 737.776306152, 759.779663086}, {473.417331, 698.273010254, 748.659790039},
        {473.436109, 659.445861816, 737.458862305}, {473.460309, 621.310791016, 726.544494629},
        {473.490186, 564.709533691, 710.258728027}, {473.516999, 527.558532715, 699.554626465},
        {473.542631, 490.884796143, 689.082946777}, {473.564399, 436.886962891, 673.741760254},
        {473.589279, 402.603546143, 673.423583984}, {473.614329, 369.616271973, 683.012939453},
        {473.639182, 336.996032715, 692.100585938}, {473.664768, 288.968719482, 706.150390625},
        {473.690068, 257.534637451, 715.215698242}, {473.716017, 226.453613281, 723.925964355},
        {473.738793, 225.625289917, 734.876647949}}};
    for (const float radius : {17.7f, 20.4f})
    {
        const auto table = TableGeometry{}.build(referenceRect(), referencePockets(), radius);
        MotionTracker tracker;
        int measured = 0;
        for (const auto& [t, x, y] : samples)
        {
            const auto motion = tracker.observeCue({static_cast<float>(x), static_cast<float>(y)}, t, table);
            if (!motion.contact || motion.contact->sample.cushionNormal != cv::Point2f(0, 1))
                continue;
            ++measured;
            const auto& out = motion.contact->sample.outgoingVelocity;
            CHECK_NEAR(std::atan2(std::abs(out.x), out.y) * 180.0 / CV_PI, 74.1, 0.5);
        }
        // A leg too short to measure before the corner is left unmeasured.
        CHECK(measured == (radius < 20.0f ? 1 : 0));
    }
}

TEST(live_profile_round_trip_and_validation)
{
    const auto directory = std::filesystem::temp_directory_path() / "platovision-tests";
    std::filesystem::create_directories(directory);
    const auto path = directory / "approved.profile";
    const auto rect = referenceRect();
    const float aspect = static_cast<float>(rect.height) / rect.width;
    const float fraction = radius / rect.width;
    {
        std::ofstream out(path);
        out << "plato-live-v1 " << aspect << ' ' << fraction << "\n0 0 0 0\n"
            << "bounce 1 -1 1 1 1 0 89 -1 -1\n";
    }
    const auto profile = LivePhysicsProfile::load(path);
    CHECK(profile != nullptr);
    CHECK(profile->matches(rect, radius));
    CHECK(!profile->matches(cv::Rect(0, 0, 1000, 1000), radius));

    // Restitution and retention of one reproduce the mirror reflection.
    const cv::Point2f reflected = cv::Point2f(-0.6f, 0.8f);
    const auto rebound = profile->rebound(reflected, {-1, 0}, 1, {}, std::nullopt);
    CHECK(rebound.has_value());
    CHECK_NEAR(rebound->x, reflected.x, 1e-6);
    CHECK_NEAR(rebound->y, reflected.y, 1e-6);
    CHECK(!profile->rebound(reflected, {1, 0}, 1, {}, std::nullopt));

    {
        std::ofstream out(path);
        out << "wrong-schema 1.95 0.03\n0 0 0 0\n";
    }
    CHECK(LivePhysicsProfile::load(path) == nullptr);
    std::filesystem::remove_all(directory);
}

TEST(motion_tracker_rebound_measurements_are_accurate_across_random_contacts)
{
    // Constant-velocity tracks at 60 fps with 0.4 px detection noise, hitting
    // each rail at random angles, speeds and frame phases.
    const auto table = referenceTable();
    std::mt19937 random(7);
    std::normal_distribution<float> noise(0.0f, 0.4f);
    std::uniform_real_distribution<float> uniform(0.0f, 1.0f);
    constexpr double fps = 60.0;
    constexpr int trials = 400;
    int detected = 0;
    double angleError = 0.0, speedError = 0.0, impactError = 0.0;
    for (int k = 0; k < trials; ++k)
    {
        const int wall = k % 4;
        const cv::Point2f normal = wall == 0 ? cv::Point2f(-1, 0) : wall == 1 ? cv::Point2f(1, 0) :
            wall == 2 ? cv::Point2f(0, 1) : cv::Point2f(0, -1);
        const cv::Point2f tangent(normal.y, -normal.x);
        const float speed = 400.0f + 1400.0f * uniform(random);
        const float incidence = (2.0f * uniform(random) - 1.0f) * static_cast<float>(CV_PI / 3.0);
        const auto incoming = (-normal * std::cos(incidence) + tangent * std::sin(incidence)) * speed;
        const auto outgoing = normal * (-incoming.dot(normal) * (0.55f + 0.35f * uniform(random))) +
            tangent * (incoming.dot(tangent) * (0.75f + 0.2f * uniform(random)));
        const auto& b = table.bounds;
        const float along = 0.15f + 0.25f * uniform(random);
        const float across = 0.25f + 0.5f * uniform(random);
        const cv::Point2f impact = wall == 0 ? cv::Point2f(b.x + b.width, b.y + b.height * along) :
            wall == 1 ? cv::Point2f(b.x, b.y + b.height * (1 - along)) :
            wall == 2 ? cv::Point2f(b.x + b.width * across, b.y) :
            cv::Point2f(b.x + b.width * across, b.y + b.height);

        constexpr double contactTime = 0.5;
        const double phase = uniform(random) / fps;
        MotionTracker tracker;
        std::optional<ObservedCushionContact> contact;
        for (int i = 0; i < static_cast<int>(fps); ++i)
        {
            const double t = i / fps + phase;
            const auto dt = static_cast<float>(t - contactTime);
            auto position = t < contactTime ? impact + incoming * dt : impact + outgoing * dt;
            position += cv::Point2f(noise(random), noise(random));
            const auto motion = tracker.observeCue(position, t, table);
            if (motion.contact && !contact)
                contact = motion.contact;
        }
        if (!contact || contact->sample.cushionNormal != normal)
            continue;
        ++detected;
        const auto measured = contact->sample.outgoingVelocity;
        angleError += std::abs(TrajectoryValidator::signedDirectionError(outgoing, measured));
        speedError += std::abs(cv::norm(measured) / cv::norm(outgoing) - 1.0);
        impactError += cv::norm(contact->sample.impactPosition - impact);
    }
    CHECK(detected >= trials * 95 / 100);
    CHECK(angleError / detected < 0.5);
    CHECK(speedError / detected < 0.015);
    CHECK(impactError / detected < 1.0);
}

TEST(live_learning_shrinks_a_steady_rebound_error_into_a_correction)
{
    // Twenty contacts on one kind of rail contact, each leaving 3 degrees
    // wider than the law: the correction is their median shrunk by n / (n + 4).
    ReboundLearning learning;
    const ReboundLearning::Contact contact{0, {0, -1}, 0.0, ReboundLearning::Spin::None};
    CHECK_NEAR(learning.offset(contact), 0.0, 1e-9);
    for (int i = 0; i < 2; ++i)
        CHECK_NEAR(learning.learn(contact, 3.0), 0.0, 1e-9);
    learning.learn(contact, 3.0);
    CHECK_NEAR(learning.offset(contact), 3.0 * 3 / 7, 1e-6);
    for (int i = 3; i < 20; ++i)
        learning.learn(contact, 3.0);
    CHECK_NEAR(learning.offset(contact), 3.0 * 20 / 24, 1e-6);
    CHECK(learning.activeCells() == 1);

    // The drawn rebound off the bottom rail turns by the correction.
    const auto table = referenceTable();
    const auto start = tableCenter(table);
    const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, {0, 1}),
        std::nullopt, PredictionScope::Full, nullptr, 0.0f, &learning);
    CHECK(result.cuePath.size() >= 2);
    const double out = ReboundLearning::signedOut(unit(result.cuePath[1]), {0, -1}, {0, 1});
    CHECK_NEAR(out, 3.0 * 20 / 24, 1e-3);

    learning.reset();
    CHECK_NEAR(learning.offset(contact), 0.0, 1e-9);
}

TEST(live_learning_drops_a_correction_that_does_worse_than_the_law)
{
    // Three wide contacts teach a correction; the five that follow leave
    // close to the law, so the correction each of them met did worse than
    // the law did and is switched off, though the median is still positive.
    ReboundLearning learning;
    const ReboundLearning::Contact contact{1, {1, 0}, 40.0, ReboundLearning::Spin::Runs};
    for (int i = 0; i < 3; ++i)
        learning.learn(contact, 4.0);
    CHECK(learning.offset(contact) > 1.0);
    for (int i = 0; i < 5; ++i)
        learning.learn(contact, 0.5);
    CHECK_NEAR(learning.offset(contact), 0.0, 1e-9);
    CHECK(learning.activeCells() == 0);
}

TEST(live_learning_reads_the_spin_law_as_running_or_check)
{
    // Leaving the left rail at about 20 degrees: left spin widens (runs),
    // right spin narrows (checks).
    const cv::Point2f normal(1, 0), incoming(-0.94f, 0.34f);
    const cv::Point2f mirror = incoming - normal * (2.0f * incoming.dot(normal));
    const auto runs = ReboundCalibration::applySideSpin(mirror, normal, -0.6f, 0);
    const auto checks = ReboundCalibration::applySideSpin(mirror, normal, 0.6f, 0);
    CHECK(ReboundLearning::spinOf(mirror, runs, normal, incoming) == ReboundLearning::Spin::Runs);
    CHECK(ReboundLearning::spinOf(mirror, checks, normal, incoming) == ReboundLearning::Spin::Checks);
    CHECK(ReboundLearning::spinOf(mirror, mirror, normal, incoming) == ReboundLearning::Spin::None);
}

TEST(guide_color_mask_matches_opencv_hsv_range_for_every_color)
{
    // All 2^24 BGR colors, one per pixel.
    cv::Mat colors(4096, 4096, CV_8UC3);
    for (int y = 0; y < colors.rows; ++y)
    {
        auto* row = colors.ptr<cv::Vec3b>(y);
        for (int x = 0; x < colors.cols; ++x)
        {
            const int index = y * colors.cols + x;
            row[x] = cv::Vec3b(index & 255, (index >> 8) & 255, (index >> 16) & 255);
        }
    }
    cv::Mat hsv, expected, mask;
    cv::cvtColor(colors, hsv, cv::COLOR_BGR2HSV);
    cv::inRange(hsv, cv::Scalar(0, 0, 170), cv::Scalar(180, 65, 255), expected);
    AimDetector::guideColorMask(colors, mask);
    CHECK(cv::countNonZero(expected != mask) == 0);
    CHECK(cv::countNonZero(mask) > 0);
}

TEST(fast_hough_circles_match_opencv)
{
    // Felt-like grey images with balls, the stick, guide lines and noise,
    // blurred as the ball detector blurs them, at the phone table's size and
    // at small ones, with the detector's parameters for each size.
    std::mt19937 random(11);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (int trial = 0; trial < 24; ++trial)
    {
        const cv::Size size = trial % 3 ? cv::Size(1000, 2040) : cv::Size(160 + 7 * trial, 120 + 5 * trial);
        cv::Mat gray(size, CV_8UC1, cv::Scalar(70 + trial));
        cv::randn(gray, 70 + trial, 3 + trial % 6);
        const auto point = [&] { return cv::Point(cvRound(unit(random) * (size.width - 1)),
            cvRound(unit(random) * (size.height - 1))); };
        const double expected = std::min(size.width, size.height) * 0.028;
        for (int i = 0; i < 4 + trial % 13; ++i)
        {
            const int r = std::max(2, cvRound(expected * (0.8 + 0.4 * unit(random))));
            cv::circle(gray, point(), r, 120 + cvRound(130 * unit(random)), -1, cv::LINE_AA);
            if (i % 3 == 0)
                cv::circle(gray, point(), r, 30, 2, cv::LINE_AA);
        }
        for (int i = 0; i < trial % 4; ++i)
            cv::line(gray, point(), point(), 200 + i * 15, 1 + i % 3, cv::LINE_AA);
        cv::GaussianBlur(gray, gray, cv::Size(5, 5), 1.2);
        std::vector<cv::Vec3f> want, got;
        const double minDist = expected * 1.6;
        const int minR = std::max(2, cvRound(expected * 0.75)), maxR = std::max(3, cvRound(expected * 1.25));
        for (const double canny : {80.0, 40.0})
        {
            cv::HoughCircles(gray, want, cv::HOUGH_GRADIENT, 1.0, minDist, canny, 9, minR, maxR);
            fastHoughCircles(gray, got, 1.0, minDist, canny, 9, minR, maxR);
            CHECK(!want.empty());
            CHECK(got == want);
        }
    }
}

TEST(fast_hough_lines_match_opencv)
{
    // Sparse masks like the aim guide's: a few lines, ball-like blobs and
    // noise, at the phone table's size and at small ones.
    std::mt19937 random(7);
    std::uniform_real_distribution<float> unit(0.0f, 1.0f);
    for (int trial = 0; trial < 40; ++trial)
    {
        const cv::Size size = trial % 4 ? cv::Size(960, 1960) : cv::Size(120 + trial, 90 + 2 * trial);
        cv::Mat mask = cv::Mat::zeros(size, CV_8UC1);
        const auto point = [&] { return cv::Point(cvRound(unit(random) * (size.width - 1)),
            cvRound(unit(random) * (size.height - 1))); };
        for (int i = 0; i < 1 + trial % 5; ++i)
            cv::line(mask, point(), point(), 255, 1 + i % 3);
        for (int i = 0; i < trial % 7; ++i)
            cv::circle(mask, point(), 4 + i * 3, 255, i % 2 ? -1 : 2);
        for (int i = 0; i < 300 * (trial % 3); ++i)
            mask.at<uchar>(point()) = 255;
        for (const bool faint : {false, true})
        {
            std::vector<cv::Vec4i> expected, lines;
            const double length = faint ? 108.0 : 81.0, gap = faint ? 40.0 : 54.0;
            cv::HoughLinesP(mask, expected, 1, CV_PI / 720.0, 12, length, gap);
            fastHoughLinesP(mask, lines, 1, CV_PI / 720.0, 12, length, gap);
            CHECK(lines == expected);
        }
    }
}

TEST(impact_split_follows_the_cloth_slowing)
{
    // The distance after an impact comes from the speed share, not the
    // kinetic-energy share: a ball keeping half its speed rolls a bit under
    // half as far (the constant part of the slowing), never a quarter.
    const cv::Rect2f reference(0.0f, 0.0f, 640.0f, 1284.0f);
    const float remaining = 900.0f;
    CHECK_NEAR(ReboundCalibration::travelAfterImpact(remaining, 1.0f, reference), remaining, 0.5);
    const float half = ReboundCalibration::travelAfterImpact(remaining, 0.5f, reference);
    CHECK(half < 0.5f * remaining);
    CHECK(half > 0.4f * remaining);
    float previous = 0.0f;
    for (float share = 0.05f; share <= 1.0f; share += 0.05f)
    {
        const float d = ReboundCalibration::travelAfterImpact(remaining, share, reference);
        CHECK(d > previous);
        previous = d;
    }
    CHECK_NEAR(ReboundCalibration::travelAfterImpact(remaining, 0.0f, reference), 0.0, 1e-6);
    CHECK_NEAR(ReboundCalibration::travelAfterImpact(0.0f, 0.7f, reference), 0.0, 1e-6);
}
