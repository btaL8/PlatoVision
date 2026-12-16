#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "LivePhysicsCalibrator.h"
#include "MotionLog.h"
#include "MotionTracker.h"
#include "TableGeometry.h"

#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace
{
    std::vector<std::string> readLines(const std::filesystem::path& path)
    {
        std::vector<std::string> lines;
        std::ifstream in(path);
        for (std::string line; std::getline(in, line);)
            lines.push_back(line);
        return lines;
    }

    std::vector<std::string> fields(const std::string& line)
    {
        std::vector<std::string> out;
        std::string field;
        std::stringstream stream(line);
        while (std::getline(stream, field, ','))
            out.push_back(field);
        return out;
    }

    // A still cue ball observed from 0 to `until` seconds at 60 frames per second.
    // `between` runs after the frame at `callAfter`.
    template <typename Between>
    std::filesystem::path stillFrames(const char* name, const std::string& source, double until,
        double callAfter, Between between)
    {
        const auto directory = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(directory);
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
        const cv::Point2f start(540.0f, 1000.0f);
        std::filesystem::path session;
        {
            LivePhysicsCalibrator calibrator(directory, source);
            session = calibrator.sessionDirectory();
            MotionTracker tracker;
            bool called = false;
            for (int i = 0; i <= static_cast<int>(until * 60.0 + 0.5); ++i)
            {
                const double t = i / 60.0;
                const auto motion = tracker.observeCue(start, t, table);
                calibrator.observe(t, rect, table, DetectedBall{start, radius, 1.0f, true}, start,
                    {}, DetectedAim{}, std::nullopt, motion);
                if (!called && t >= callAfter)
                {
                    between(calibrator);
                    called = true;
                }
            }
        }
        return session;
    }
}

TEST(match_marks_record_start_boundary_and_end)
{
    const auto session = stillFrames("platovision-match-marks-test", "live recording=a.mp4", 0.5, 0.2,
        [](LivePhysicsCalibrator& calibrator)
        {
            calibrator.startNewMatch();
            calibrator.setEndReason("user");
        });
    const auto lines = readLines(session / "matches.csv");
    CHECK(lines.size() == 4);
    if (lines.size() != 4)
        return;
    CHECK(lines[0] == "capture_time_s,local_time,event,detail");
    const auto start = fields(lines[1]), boundary = fields(lines[2]), end = fields(lines[3]);
    CHECK(start.size() == 4 && start[0] == "0.000" && start[2] == "start" && start[3] == "live recording=a.mp4");
    CHECK(start.size() == 4 && start[1].size() == 19 && start[1][10] == 'T');
    // The boundary takes the time of the first frame analysed after the key.
    CHECK(boundary.size() == 4 && boundary[2] == "boundary" && boundary[3] == "key N");
    CHECK(boundary.size() == 4 && std::stod(boundary[0]) > 0.2 && std::stod(boundary[0]) < 0.22);
    CHECK(end.size() == 4 && end[0] == "0.500" && end[2] == "end" && end[3] == "user");
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(match_end_without_reason_is_unknown)
{
    const auto session = stillFrames("platovision-match-unknown-test", "live", 0.2, 1.0,
        [](LivePhysicsCalibrator&) {});
    const auto lines = readLines(session / "matches.csv");
    CHECK(lines.size() == 3);
    CHECK(!lines.empty() && fields(lines.back()).size() == 4 && fields(lines.back())[2] == "end" &&
        fields(lines.back())[3] == "unknown");
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(no_match_marks_without_frames)
{
    const auto directory = std::filesystem::temp_directory_path() / "platovision-match-empty-test";
    std::filesystem::remove_all(directory);
    std::filesystem::path session;
    {
        LivePhysicsCalibrator calibrator(directory, "live");
        session = calibrator.sessionDirectory();
        calibrator.setEndReason("user");
    }
    CHECK(!std::filesystem::exists(session / "matches.csv"));
    std::filesystem::remove_all(directory);
}

namespace
{
    struct Rows
    {
        std::vector<std::vector<std::string>> motions, points, walls, predicted;
        std::string header;
    };

    Rows readMotions(const std::filesystem::path& session)
    {
        Rows rows;
        const auto lines = readLines(session / "motions.csv");
        for (std::size_t i = 0; i < lines.size(); ++i)
        {
            if (i == 0)
            {
                rows.header = lines[i];
                continue;
            }
            auto row = fields(lines[i]);
            if (row.empty())
                continue;
            if (row[0] == "motion")
                rows.motions.push_back(row);
            else if (row[0] == "point")
                rows.points.push_back(row);
            else if (row[0] == "wall")
                rows.walls.push_back(row);
            else if (row[0] == "predicted")
                rows.predicted.push_back(row);
        }
        return rows;
    }

    // Fields of a motion row.
    enum MotionField
    {
        Id = 1, Start, End, Radius, Aim, AimAge, Power, SpinX, SpinY, SpinSource, DialAge, PredictedAge, Outcome
    };

    // The cue rests, then moves at `velocity` from `launch`. Frames at 60 per
    // second up to `until`, skipping (gapFrom, gapTo). No guide line is read.
    std::filesystem::path unaimedMotion(const char* name, double until, double gapFrom = -1, double gapTo = -1)
    {
        const auto directory = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(directory);
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
        const cv::Point2f start(540.0f, 1000.0f), velocity(900.0f, -150.0f);
        std::filesystem::path session;
        {
            LivePhysicsCalibrator calibrator(directory);
            session = calibrator.sessionDirectory();
            MotionTracker tracker;
            for (int i = 0; i <= static_cast<int>(until * 60.0 + 0.5); ++i)
            {
                const double t = i / 60.0;
                if (t > gapFrom && t < gapTo)
                    continue;
                const auto position = t > 0.3 ? start + velocity * static_cast<float>(t - 0.3) : start;
                const auto motion = tracker.observeCue(position, t, table);
                calibrator.observeTurn(t, TurnOwner::Mine);
                calibrator.observe(t, rect, table, DetectedBall{position, radius, 1.0f, true}, position,
                    {}, DetectedAim{}, std::nullopt, motion);
            }
        }
        return session;
    }

    // The scene of chargeAfterStroke (LiveRecorderTests.cpp): a guide line
    // and a 0.65 charge until 0.30 s, launch at `launch` toward the right
    // rail, a rebound, and the table shifting 0.40 s after the contact, or
    // after `shiftAt` when given. `each` runs after every frame with whether
    // the guide line was shown.
    using EachFrame = std::function<void(LivePhysicsCalibrator&, double, bool)>;
    std::filesystem::path aimedStroke(const char* name, double launch,
        std::optional<double> shiftAt = std::nullopt, const EachFrame& each = {})
    {
        const auto directory = std::filesystem::temp_directory_path() / name;
        std::filesystem::remove_all(directory);
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
        const cv::Point2f start(540.0f, 1000.0f);
        const cv::Point2f incoming(900.0f, -150.0f), outgoing(-700.0f, -120.0f);
        const float wall = table.bounds.x + table.bounds.width;
        const double contact = launch + (wall - start.x) / incoming.x;
        const cv::Point2f impact = start + incoming * static_cast<float>(contact - launch);
        DetectedAim aim;
        aim.start = start;
        aim.direction = incoming * (1.0f / static_cast<float>(cv::norm(incoming)));
        aim.end = start + aim.direction * 200.0f;
        aim.confidence = 0.9f;
        aim.valid = true;
        std::filesystem::path session;
        {
            LivePhysicsCalibrator calibrator(directory);
            session = calibrator.sessionDirectory();
            MotionTracker tracker;
            for (int i = 0; i <= 90; ++i)
            {
                const double t = i / 60.0;
                auto position = start;
                if (t > contact)
                    position = impact + outgoing * static_cast<float>(t - contact);
                else if (t > launch)
                    position = start + incoming * static_cast<float>(t - launch);
                const auto frameRect = t > shiftAt.value_or(contact + 0.40) ? rect + cv::Point(12, 0) : rect;
                const auto motion = tracker.observeCue(position, t, table);
                const bool shown = t <= 0.30;
                calibrator.observeTurn(t, TurnOwner::Mine);
                calibrator.observe(t, frameRect, table, DetectedBall{position, radius, 1.0f, true}, position, {},
                    shown ? aim : DetectedAim{}, shown ? std::optional<float>(0.65f) : std::nullopt, motion);
                if (each)
                    each(calibrator, t, shown);
            }
        }
        return session;
    }
}

TEST(motion_without_aim_is_logged_with_reason)
{
    const auto session = unaimedMotion("platovision-motion-unaimed-test", 0.5);
    const auto rows = readMotions(session);
    CHECK(rows.header == "plato-motions-v1");
    CHECK(rows.motions.size() == 1);
    if (rows.motions.size() == 1)
    {
        const auto& m = rows.motions[0];
        CHECK(m.size() == Outcome + 1);
        CHECK(m.size() > Outcome && m[Aim].empty() && m[AimAge].empty() && m[Power].empty() &&
            m[SpinX].empty() && m[SpinY].empty() && m[SpinSource].empty());
        CHECK(m.size() > Outcome &&
            m[Outcome].find("not recorded; the cue moved without a guide line") != std::string::npos);
        CHECK(m.size() > Outcome && std::stod(m[Start]) > 0.3 && std::stod(m[Start]) < 0.4);
        CHECK(m.size() > Outcome && std::abs(std::stod(m[Radius]) - 0.028 * testing::referenceRect().width) < 0.01);
    }
    CHECK(rows.points.size() >= 3);
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(saved_shot_motion_links_to_shot_number)
{
    const auto session = aimedStroke("platovision-motion-saved-test", 0.40);
    CHECK(std::filesystem::exists(session / "1.csv"));
    const auto rows = readMotions(session);
    CHECK(rows.motions.size() == 1);
    if (rows.motions.size() == 1 && rows.motions[0].size() > Outcome)
    {
        const auto& m = rows.motions[0];
        CHECK(m[Outcome] == "saved 1");
        CHECK_NEAR(std::stod(m[Power]), 0.65, 1e-6);
        CHECK_NEAR(std::stod(m[Aim]), 360.0 + std::atan2(-150.0, 900.0) * 180.0 / CV_PI, 0.01);
    }
    CHECK(rows.walls.size() == 1);
    // wall,id,order,wall,time_s,x,y: the right rail has the inward normal (-1, 0).
    CHECK(rows.walls.size() == 1 && rows.walls[0][2] == "1" && rows.walls[0][3] == "1");
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(motion_ends_at_interrupt)
{
    const auto session = unaimedMotion("platovision-motion-gap-test", 1.0, 0.46, 0.76);
    const auto rows = readMotions(session);
    CHECK(rows.motions.size() >= 1);
    if (!rows.motions.empty() && rows.motions[0].size() > Outcome)
        CHECK_NEAR(std::stod(rows.motions[0][End]), 0.45, 1e-6);
    std::filesystem::remove_all(session.parent_path().parent_path());
}

namespace
{
    PhysicsResult guide(cv::Point2f from, cv::Point2f rail, cv::Point2f rest)
    {
        PhysicsResult drawn;
        drawn.valid = true;
        drawn.cuePath.push_back({from, rail, CollisionType::Cushion, {-1.0f, 0.0f}});
        drawn.cuePath.push_back({rail, rest, CollisionType::Rest, {}});
        return drawn;
    }
}

TEST(motion_carries_the_prediction_of_the_armed_aim)
{
    const cv::Point2f start(540.0f, 1000.0f);
    auto armed = guide(start, {700.0f, 960.0f}, {650.0f, 900.0f});
    armed.objectPath.push_back({{600.0f, 800.0f}, {610.0f, 700.0f}, CollisionType::Pocket, {}});
    // Drawn while the ball rolls: the guide is not the aim of this motion.
    const auto rolling = guide({600.0f, 990.0f}, {700.0f, 700.0f}, {500.0f, 650.0f});
    const auto session = aimedStroke("platovision-motion-prediction-test", 0.40, std::nullopt,
        [&](LivePhysicsCalibrator& calibrator, double t, bool shown)
        {
            calibrator.notePrediction(t, shown ? armed : rolling);
            // An invalid prediction never replaces a valid one.
            calibrator.notePrediction(t, PhysicsResult{});
        });
    const auto rows = readMotions(session);
    CHECK(rows.motions.size() == 1);
    using Row = std::vector<std::string>;
    const std::vector<Row> expected{
        {"predicted", "1", "cue", "0", "start", "-1", "540.00", "1000.00"},
        {"predicted", "1", "cue", "1", "wall", "1", "700.00", "960.00"},
        {"predicted", "1", "cue", "2", "rest", "-1", "650.00", "900.00"},
        {"predicted", "1", "object", "0", "start", "-1", "600.00", "800.00"},
        {"predicted", "1", "object", "1", "pocket", "-1", "610.00", "700.00"}};
    CHECK(rows.predicted == expected);
    // The guide was last confirmed at rest at 0.30 s.
    if (rows.motions.size() == 1 && rows.motions[0].size() > Outcome)
        CHECK_NEAR(std::stod(rows.motions[0][PredictedAge]), std::stod(rows.motions[0][Start]) - 0.30, 1e-4);
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(motion_carries_every_rail_of_the_drawn_cue_path)
{
    // The guide draws four rebounds and the leg after the fourth
    // (PhysicsEngine MAX_CUSHION_CONTACTS). The log keeps all of them, so
    // the third rail's exit and the fourth rail can be compared.
    PhysicsResult drawn;
    drawn.valid = true;
    const cv::Point2f a(540.0f, 1000.0f), b(700.0f, 900.0f), c(600.0f, 300.0f), d(200.0f, 500.0f),
        e(400.0f, 1500.0f), rest(600.0f, 1300.0f);
    drawn.cuePath.push_back({a, b, CollisionType::Cushion, {-1.0f, 0.0f}});
    drawn.cuePath.push_back({b, c, CollisionType::Cushion, {0.0f, 1.0f}});
    drawn.cuePath.push_back({c, d, CollisionType::Cushion, {1.0f, 0.0f}});
    drawn.cuePath.push_back({d, e, CollisionType::Cushion, {0.0f, -1.0f}});
    drawn.cuePath.push_back({e, rest, CollisionType::Rest, {}});
    const auto session = aimedStroke("platovision-motion-four-rails-test", 0.40, std::nullopt,
        [&](LivePhysicsCalibrator& calibrator, double t, bool shown)
        {
            if (shown)
                calibrator.notePrediction(t, drawn);
        });
    const auto rows = readMotions(session);
    using Row = std::vector<std::string>;
    const std::vector<Row> expected{
        {"predicted", "1", "cue", "0", "start", "-1", "540.00", "1000.00"},
        {"predicted", "1", "cue", "1", "wall", "1", "700.00", "900.00"},
        {"predicted", "1", "cue", "2", "wall", "2", "600.00", "300.00"},
        {"predicted", "1", "cue", "3", "wall", "0", "200.00", "500.00"},
        {"predicted", "1", "cue", "4", "wall", "3", "400.00", "1500.00"},
        {"predicted", "1", "cue", "5", "rest", "-1", "600.00", "1300.00"}};
    CHECK(rows.predicted == expected);
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(motion_carries_both_balls_drawn_paths_to_their_ends)
{
    // All that was drawn can be held against the tracks after the match: the
    // struck ball past its third rail, and the cue ball's way on after the
    // ball, under a name of its own.
    PhysicsResult drawn;
    drawn.valid = true;
    const cv::Point2f a(540.0f, 1000.0f), b(600.0f, 900.0f), c(700.0f, 800.0f), d(500.0f, 700.0f);
    drawn.cuePath.push_back({a, b, CollisionType::Bend, {}});
    drawn.cuePath.push_back({b, c, CollisionType::Ball, {}});
    drawn.cuePath.push_back({c, d, CollisionType::Cushion, {0.0f, 1.0f}});
    drawn.cuePath.push_back({d, a, CollisionType::Rest, {}});
    for (int i = 0; i < 4; ++i)
        drawn.objectPath.push_back({i % 2 ? c : d, i % 2 ? d : c, CollisionType::Cushion, {1.0f, 0.0f}});
    drawn.objectPath.push_back({d, b, CollisionType::Pocket, {}});
    const auto session = aimedStroke("platovision-motion-whole-line-test", 0.40, std::nullopt,
        [&](LivePhysicsCalibrator& calibrator, double t, bool shown)
        {
            if (shown)
                calibrator.notePrediction(t, drawn);
        });
    std::vector<std::string> kinds;
    for (const auto& row : readMotions(session).predicted)
        if (row.size() > 4)
            kinds.push_back(row[2] + row[3] + row[4]);
    const std::vector<std::string> expected{"cue0start", "cue1bend", "cue2ball", "after0start", "after1wall",
        "after2rest", "object0start", "object1wall", "object2wall", "object3wall", "object4wall", "object5pocket"};
    CHECK(kinds == expected);
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(motion_leaves_out_an_aim_older_than_the_arm_window)
{
    // A guide line at rest until 0.10 s, then the cue moves at 1.00 s:
    // 0.90 s later, past the 0.60 s an aim stays armed.
    const auto directory = std::filesystem::temp_directory_path() / "platovision-motion-old-aim-test";
    std::filesystem::remove_all(directory);
    const auto rect = testing::referenceRect();
    const float radius = 0.028f * rect.width;
    const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
    const cv::Point2f start(540.0f, 1000.0f), velocity(900.0f, -150.0f);
    DetectedAim aim;
    aim.start = start;
    aim.direction = velocity * (1.0f / static_cast<float>(cv::norm(velocity)));
    aim.end = start + aim.direction * 200.0f;
    aim.confidence = 0.9f;
    aim.valid = true;
    const auto drawn = guide(start, {700.0f, 960.0f}, {650.0f, 900.0f});
    std::filesystem::path session;
    {
        LivePhysicsCalibrator calibrator(directory);
        session = calibrator.sessionDirectory();
        MotionTracker tracker;
        for (int i = 0; i <= 72; ++i)
        {
            const double t = i / 60.0;
            const auto position = t > 1.0 ? start + velocity * static_cast<float>(t - 1.0) : start;
            const auto motion = tracker.observeCue(position, t, table);
            const bool shown = t <= 0.10;
            calibrator.observeTurn(t, TurnOwner::Mine);
            calibrator.observe(t, rect, table, DetectedBall{position, radius, 1.0f, true}, position,
                {}, shown ? aim : DetectedAim{}, std::nullopt, motion);
            if (shown)
                calibrator.notePrediction(t, drawn);
        }
    }
    const auto rows = readMotions(session);
    CHECK(rows.motions.size() == 1);
    if (rows.motions.size() == 1 && rows.motions[0].size() > Outcome)
    {
        const auto& m = rows.motions[0];
        CHECK(m[Aim].empty() && m[AimAge].empty() && m[PredictedAge].empty());
        CHECK(m[Outcome].rfind("not recorded;", 0) == 0);
    }
    CHECK(rows.predicted.empty());
    std::filesystem::remove_all(directory);
}

TEST(dropped_shot_motion_says_why)
{
    // The launch is confirmed on the second moving frame (0.433 s) and the
    // table moves on the next one: the track ends with two samples and no
    // rail, so no shot file is written.
    const auto session = aimedStroke("platovision-motion-dropped-test", 0.40, 0.44);
    CHECK(!std::filesystem::exists(session / "1.csv"));
    const auto rows = readMotions(session);
    CHECK(!rows.motions.empty());
    if (!rows.motions.empty() && rows.motions[0].size() > Outcome)
        CHECK(rows.motions[0][Outcome] ==
            "not saved; fewer than three track samples; the table layout changed");
    std::filesystem::remove_all(session.parent_path().parent_path());
}

TEST(motion_log_ignores_jumps_to_another_ball)
{
    // 2026-12-04_14-51-48: while the cue ball rested at (244, 932) the
    // detector reported object ball 10, 18.9 radii away, for single frames,
    // after gaps of up to 0.25 s, and for many frames in a row.
    MotionLog log;
    const float radius = 20.4f;
    const cv::Point2f rest(244.0f, 932.0f), other(467.7f, 1246.4f);
    const TimedCueMotion still;
    double t = 0.0;
    bool started = false;
    const auto see = [&](cv::Point2f position, double step, int frames)
    {
        for (int i = 0; i < frames; ++i)
        {
            t += step;
            started = log.observe(t, position, still, radius, false) || started;
        }
    };
    see(rest, 0.025, 10);
    see(other, 0.025, 1);
    see(rest, 0.025, 1);
    see(other, 0.25, 1);
    see(rest, 0.05, 1);
    see(other, 0.025, 20);
    see(rest, 0.025, 20);
    log.interrupt();
    CHECK(!started);
    CHECK(!log.takeFinished());
}

TEST(motion_log_follows_a_fast_ball_between_sparse_frames)
{
    // 20 frames per second and 200 radii per second: 10 radii per frame,
    // more than a jump, yet each frame moves on from the one before.
    MotionLog log;
    const float radius = 20.0f;
    const cv::Point2f rest(300.0f, 1000.0f), velocity(4000.0f, 0.0f);
    const TimedCueMotion still;
    for (int i = 0; i <= 10; ++i)
    {
        const double t = i * 0.05;
        const auto position = i > 4 ? rest + velocity * static_cast<float>(t - 0.20) : rest;
        log.observe(t, position, still, radius, false);
    }
    log.interrupt();
    const auto record = log.takeFinished();
    CHECK(record.has_value());
    if (record)
    {
        CHECK_NEAR(record->start, 0.25, 1e-9);
        CHECK(record->path.size() == 6);
        CHECK_NEAR(record->path.front().position.x, 500.0, 1e-3);
    }
}

TEST(motion_log_drops_a_point_the_ball_could_not_reach)
{
    // A ball at 200 radii per second, 60 frames per second. One frame reports
    // a point 13 radii ahead, past the 7 radii the ball can cover in a frame.
    // The next real frame is within reach of it, yet it never joins the path.
    MotionLog log;
    const float radius = 20.0f;
    const TimedCueMotion still;
    const auto x = [&](double radii) { return cv::Point2f(300.0f + static_cast<float>(radii) * radius, 1000.0f); };
    for (int i = 0; i < 10; ++i)
        log.observe(i / 60.0, x(0.0), still, radius, false);
    log.observe(10 / 60.0, x(10.0 / 3.0), still, radius, false);
    log.observe(11 / 60.0, x(10.0 / 3.0 + 13.0), still, radius, false);
    for (int i = 12; i <= 16; ++i)
        log.observe(i / 60.0, x((i - 9) * 10.0 / 3.0), still, radius, false);
    log.interrupt();
    const auto record = log.takeFinished();
    CHECK(record.has_value());
    if (record)
    {
        CHECK(record->path.size() == 6);
        for (const auto& point : record->path)
            CHECK(std::abs(point.timestamp - 11 / 60.0) > 1e-9);
    }
}

TEST(motion_log_keeps_the_cue_ball_across_a_gap)
{
    // 2026-12-04_14-51-48 at 124.1 s: after a gap that interrupts the track,
    // the first sample was object ball 10, and a motion began there.
    MotionLog log;
    const float radius = 20.4f;
    const cv::Point2f rest(244.0f, 932.0f), other(467.7f, 1246.4f);
    TimedCueMotion jumped;
    jumped.moving = true;
    jumped.velocity = cv::Point2f(1500.0f, 2100.0f);
    const TimedCueMotion still;
    bool started = false;
    double t = 0.0;
    for (int i = 0; i < 10; ++i)
        started = log.observe(t += 0.025, rest, still, radius, false) || started;
    log.interrupt();
    started = log.observe(t += 0.25, other, jumped, radius, false) || started;
    for (int i = 0; i < 20; ++i)
        started = log.observe(t += 0.025, rest, still, radius, false) || started;
    log.interrupt();
    CHECK(!started);
    CHECK(!log.takeFinished());
}

TEST(motion_log_starts_only_when_the_ball_moves)
{
    // For a few frames after a jump to another ball the tracker still fits
    // the jump: it calls the still cue ball moving, with or without a
    // believable velocity (2026-12-04_14-51-48 at 115.3 and 124.2 s).
    MotionLog log;
    const float radius = 20.4f;
    const cv::Point2f rest(244.0f, 932.0f);
    TimedCueMotion unmeasured, measured;
    unmeasured.moving = measured.moving = true;
    measured.velocity = cv::Point2f(1500.0f, 2100.0f);
    const TimedCueMotion still;
    bool started = false;
    double t = 0.0;
    for (int i = 0; i < 10; ++i)
        started = log.observe(t += 0.025, rest, still, radius, false) || started;
    for (int i = 0; i < 10; ++i)
        started = log.observe(t += 0.025, rest + cv::Point2f(0.8f * (i % 2), 0.0f),
            i < 5 ? unmeasured : measured, radius, false) || started;
    log.interrupt();
    CHECK(!started);
}

TEST(motion_log_drops_a_detour_to_another_ball)
{
    // 2026-12-04_14-51-48 at 97.8 s: the cue ball was lost for 0.068 s, long
    // enough to reach object ball 10, which was reported; the next sample was
    // the cue ball 4 radii from its last point and 22.6 radii from ball 10.
    MotionLog log;
    const float radius = 20.4f;
    const TimedCueMotion still;
    for (int i = 0; i < 10; ++i)
        log.observe(97.55 + 0.02 * i, {246.46f, 933.54f}, still, radius, false);
    log.observe(97.7515, {246.46f, 933.54f}, still, radius, false);
    log.observe(97.8014, {254.46f, 924.22f}, still, radius, false);
    log.observe(97.8695, {467.66f, 1246.39f}, still, radius, false);
    log.observe(97.9743, {244.88f, 842.68f}, still, radius, false);
    log.observe(97.9940, {241.81f, 846.60f}, still, radius, false);
    log.observe(98.0149, {235.64f, 849.44f}, still, radius, false);
    log.interrupt();
    const auto record = log.takeFinished();
    CHECK(record.has_value());
    if (record)
    {
        for (const auto& point : record->path)
            CHECK(std::abs(point.timestamp - 97.8695) > 1e-6);
        CHECK(record->path.size() == 4);
    }
}
