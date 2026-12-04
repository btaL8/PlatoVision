#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "LivePhysicsCalibrator.h"
#include "MotionTracker.h"
#include "TableGeometry.h"

#include <filesystem>
#include <fstream>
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
                calibrator.observe(t, rect, table, DetectedBall{position, radius, 1.0f, true}, position,
                    {}, DetectedAim{}, std::nullopt, motion);
            }
        }
        return session;
    }

    // The scene of chargeAfterStroke (LiveRecorderTests.cpp): a guide line
    // and a 0.65 charge until 0.30 s, launch at `launch` toward the right
    // rail, a rebound, and the table shifting 0.40 s after the contact.
    std::filesystem::path aimedStroke(const char* name, double launch)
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
                const auto frameRect = t > contact + 0.40 ? rect + cv::Point(12, 0) : rect;
                const auto motion = tracker.observeCue(position, t, table);
                const bool shown = t <= 0.30;
                calibrator.observe(t, frameRect, table, DetectedBall{position, radius, 1.0f, true}, position, {},
                    shown ? aim : DetectedAim{}, shown ? std::optional<float>(0.65f) : std::nullopt, motion);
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
