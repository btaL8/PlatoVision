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
