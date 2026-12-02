#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "LivePhysicsCalibrator.h"
#include "MotionTracker.h"
#include "TableGeometry.h"

#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    struct Row
    {
        std::string kind;
        std::vector<double> values;
    };

    std::vector<Row> readRows(const std::filesystem::path& path)
    {
        std::vector<Row> rows;
        std::ifstream in(path);
        std::string line;
        while (std::getline(in, line))
        {
            std::stringstream stream(line);
            Row row;
            std::getline(stream, row.kind, ',');
            for (std::string field; std::getline(stream, field, ',');)
                row.values.push_back(std::stod(field));
            rows.push_back(std::move(row));
        }
        return rows;
    }
}

TEST(recorder_logs_why_a_shot_was_not_recorded)
{
    const auto directory = std::filesystem::temp_directory_path() / "platovision-recorder-log-test";
    std::filesystem::remove_all(directory);
    const auto rect = testing::referenceRect();
    const float radius = 0.028f * rect.width;
    const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);

    // The cue rests and then moves, but no guide line was ever read.
    const cv::Point2f start(540.0f, 1000.0f), velocity(900.0f, -150.0f);
    std::filesystem::path session;
    {
        LivePhysicsCalibrator calibrator(directory);
        session = calibrator.sessionDirectory();
        MotionTracker tracker;
        for (int i = 0; i <= 30; ++i)
        {
            const double t = i / 60.0;
            const auto position = t > 0.3 ? start + velocity * static_cast<float>(t - 0.3) : start;
            const auto motion = tracker.observeCue(position, t, table);
            calibrator.observe(t, rect, table, DetectedBall{position, radius, 1.0f, true}, position,
                {}, DetectedAim{}, std::nullopt, motion);
        }
    }

    std::ifstream log(session / "events.csv");
    std::vector<std::string> lines;
    for (std::string line; std::getline(log, line);)
        lines.push_back(line);
    CHECK(lines.size() == 2);
    CHECK(lines.size() == 2 && lines[0] == "capture_time_s,event" &&
        lines[1].find("not recorded; the cue moved without a guide line") != std::string::npos);
    log.close();
    std::filesystem::remove_all(directory);
}

TEST(recorder_keeps_samples_after_the_last_contact)
{
    const auto directory = std::filesystem::temp_directory_path() / "platovision-recorder-test";
    std::filesystem::remove_all(directory);
    const auto rect = testing::referenceRect();
    const float radius = 0.028f * rect.width;
    const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
    CHECK(table.valid);

    // Rest, then one rebound from the right rail. The capture layout changes
    // 0.4 s after the contact, which ends the cue-only track there.
    const cv::Point2f start(540.0f, 1000.0f);
    const cv::Point2f incoming(900.0f, -150.0f), outgoing(-700.0f, -120.0f);
    const float wall = table.bounds.x + table.bounds.width;
    const double launch = 0.30;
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
        for (int i = 0; i <= 66; ++i)
        {
            const double t = i / 60.0;
            auto position = start;
            if (t > contact)
                position = impact + outgoing * static_cast<float>(t - contact);
            else if (t > launch)
                position = start + incoming * static_cast<float>(t - launch);
            const auto frameRect = t > contact + 0.40 ? rect + cv::Point(12, 0) : rect;
            const auto motion = tracker.observeCue(position, t, table);
            const DetectedBall cue{position, radius, 1.0f, true};
            calibrator.observe(t, frameRect, table, cue, position, {}, aim, std::nullopt, motion);
        }
    }

    const auto shotFile = session / "1.csv";
    CHECK(std::filesystem::exists(shotFile));
    const auto rows = readRows(shotFile);
    double storedContact = -1.0, lastPoint = 0.0;
    std::optional<double> dialAge;
    std::vector<double> tail;
    for (const auto& row : rows)
    {
        if (row.kind == "spin_age")
            dialAge = row.values[0];
        else if (row.kind == "contact")
            storedContact = row.values[0];
        else if (row.kind == "point")
            lastPoint = row.values[0];
        else if (row.kind == "tail_point")
            tail.push_back(row.values[0]);
    }
    // No dial was drawn, so the shot records that none was read.
    CHECK(dialAge.has_value() && *dialAge == -1.0);
    CHECK_NEAR(storedContact, contact, 0.005);
    // Points used for fitting still end at the contact.
    CHECK(lastPoint <= storedContact);
    // The tail covers the outgoing window MotionTracker needs, and no more.
    CHECK(tail.size() >= 12);
    CHECK(tail.front() > storedContact);
    CHECK(tail.back() - storedContact >= 0.19);
    CHECK(tail.back() - storedContact <= 0.25);

    // Re-measuring from point and tail_point rows recovers the contact.
    MotionTracker replay;
    std::optional<ObservedCushionContact> found;
    for (const auto& row : rows)
        if (row.kind == "point" || row.kind == "tail_point")
            if (const auto motion = replay.observeCue(
                    {float(row.values[1]), float(row.values[2])}, row.values[0], table); motion.contact)
                found = motion.contact;
    CHECK(found.has_value());
    CHECK_NEAR(found->timestamp, contact, 0.005);
    CHECK_NEAR(found->sample.outgoingVelocity.x, outgoing.x, 5.0);
    std::filesystem::remove_all(directory);
}
