#include "Test.h"
#include "TestTable.h"

#include "LivePhysicsCalibrator.h"
#include "MotionTracker.h"
#include "PhysicsEngine.h"
#include "ReboundCalibration.h"
#include "TableGeometry.h"
#include "TrajectoryValidator.h"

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

TEST(full_ball_hit_transfers_all_motion_to_object_ball)
{
    const auto table = referenceTable();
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
    const auto table = referenceTable();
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
    // A 30-degree cut: the object ball leaves 30 degrees from the aim line.
    CHECK_NEAR(std::asin(objectDirection.x) * 180.0 / CV_PI, 30.0, 0.01);
}

TEST(aim_into_a_corner_pocket_ends_in_the_pocket)
{
    const auto table = referenceTable();
    const auto start = tableCenter(table);
    const auto corner = table.pockets[0].center;
    const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, corner - start));
    CHECK(result.valid);
    CHECK(result.firstCollision.type == CollisionType::Pocket);
    CHECK(result.cuePath.size() == 1);
}

TEST(shot_power_limits_rolling_distance_with_cushion_loss)
{
    const auto table = referenceTable();
    // Offset from the middle so the ball meets the rail rather than a side pocket.
    const auto start = tableCenter(table) + cv::Point2f(0, 250);
    // Weak enough that the ball stops before the far rail now that a rail
    // takes no share of the distance budget.
    constexpr float power = 0.35f;
    const auto travel = ReboundCalibration::shotTravelDistance(table.powerReferenceBounds, power);
    CHECK(travel.has_value());

    const auto result = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, {1, 0}),
        power, PredictionScope::CueAndObject);
    CHECK(result.valid);
    CHECK(result.cuePath.size() == 2);
    CHECK(result.cuePath[0].endType == CollisionType::Cushion);
    CHECK(result.cuePath[1].endType == CollisionType::Rest);
    const float expected = (*travel - length(result.cuePath[0])) * ReboundCalibration::cushionTravelRetention();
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
    CHECK_NEAR(third / second, 0.1379 / 0.3916, 1e-3);
    // Check spin keeps more of its effect than running spin by the third contact.
    const float thirdCheck = slope(ReboundCalibration::applySideSpin(outgoing, normal, 0.6f, 2)) - before;
    CHECK_NEAR(std::abs(thirdCheck) / std::abs(third), 0.2751 / 0.1379, 1e-3);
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
    const auto table = referenceTable();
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
