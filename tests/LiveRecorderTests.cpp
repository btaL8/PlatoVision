#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "LivePhysicsCalibrator.h"
#include "MotionTracker.h"
#include "TableGeometry.h"
#include "TurnIndicator.h"

#include <cmath>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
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
            // The turn row starts with a word (mine, other, unsettled).
            if (row.kind == "turn")
                continue;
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

namespace
{
    // The guide line and, when `charged`, the charge bar (0.65) are read at
    // rest until 0.30 s, the stroke hides both, and the ball moves at
    // `launch` toward the right rail. Returns the stored charge (-1 when the
    // shot has none), or nullopt when no shot was saved.
    std::optional<double> chargeAfterStroke(double launch, bool charged = true)
    {
        const auto directory = std::filesystem::temp_directory_path() / "platovision-recorder-charge-test";
        std::filesystem::remove_all(directory);
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
        const cv::Point2f start(540.0f, 1000.0f);
        const cv::Point2f incoming(900.0f, -150.0f), outgoing(-700.0f, -120.0f);
        const float wall = table.bounds.x + table.bounds.width;
        const double hidden = 0.30;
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
                const DetectedBall cue{position, radius, 1.0f, true};
                const bool shown = t <= hidden;
                calibrator.observeTurn(t, TurnOwner::Mine);
                calibrator.observe(t, frameRect, table, cue, position, {}, shown ? aim : DetectedAim{},
                    shown && charged ? std::optional<float>(0.65f) : std::nullopt, motion);
            }
        }

        const auto shotFile = session / "1.csv";
        std::optional<double> power;
        if (std::filesystem::exists(shotFile))
            for (const auto& row : readRows(shotFile))
                if (row.kind == "shot" && row.values.size() > 11)
                    power = row.values[11];
        std::filesystem::remove_all(directory);
        return power;
    }
}

TEST(recorder_keeps_the_charge_through_the_stroke)
{
    // On the 2026-12-03 recording the last still aim came 308-386 ms before
    // the ball moved. A gap of 0.30 s kept the shot but lost its charge
    // before; 0.37 s lost the whole shot.
    for (const double launch : {0.60, 0.67})
    {
        const auto power = chargeAfterStroke(launch);
        CHECK(power.has_value());
        CHECK(power && std::abs(*power - 0.65) < 1e-6);
    }
    // Without a charge or a dial an aim this old is not trusted: re-imported
    // games gained shots like this that moved 90-180 degrees off the aim.
    CHECK(!chargeAfterStroke(0.75, false).has_value());
    // A recent aim still records the shot, without a charge.
    const auto recent = chargeAfterStroke(0.60, false);
    CHECK(recent.has_value() && *recent == -1.0);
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
            calibrator.observeTurn(t, TurnOwner::Mine);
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

namespace
{
    struct TurnRecord
    {
        bool saved = false;
        std::string shotTurn;    // the shot file's turn row
        std::string motionTurn;  // motions.csv's turn row for the motion
        std::string outcome;     // the motion's outcome
    };

    // One charged shot into the right rail launched at 0.60 s; `turnAt`
    // gives each frame's player bar reading.
    TurnRecord recordWithTurn(const std::function<TurnOwner(double)>& turnAt)
    {
        const auto directory = std::filesystem::temp_directory_path() / "platovision-recorder-turn-test";
        std::filesystem::remove_all(directory);
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
        const cv::Point2f start(540.0f, 1000.0f);
        const cv::Point2f incoming(900.0f, -150.0f), outgoing(-700.0f, -120.0f);
        const float wall = table.bounds.x + table.bounds.width;
        const double launch = 0.60;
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
            for (int i = 0; i <= 150; ++i)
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
                calibrator.observeTurn(t, turnAt(t));
                calibrator.observe(t, frameRect, table, DetectedBall{position, radius, 1.0f, true}, position,
                    {}, shown ? aim : DetectedAim{}, shown ? std::optional<float>(0.65f) : std::nullopt, motion);
            }
        }

        TurnRecord record;
        const auto shotFile = session / "1.csv";
        record.saved = std::filesystem::exists(shotFile);
        if (record.saved)
        {
            std::ifstream in(shotFile);
            for (std::string line; std::getline(in, line);)
                if (line.rfind("turn,", 0) == 0)
                    record.shotTurn = line;
        }
        std::ifstream motions(session / "motions.csv");
        for (std::string line; std::getline(motions, line);)
        {
            if (line.rfind("turn,1,", 0) == 0)
                record.motionTurn = line;
            else if (line.rfind("motion,1,", 0) == 0)
            {
                // The outcome is the 14th field; it holds no commas.
                std::size_t at = 0;
                for (int field = 0; field < 13 && at != std::string::npos; ++field)
                    at = line.find(',', at + 1);
                if (at != std::string::npos)
                    record.outcome = line.substr(at + 1);
            }
        }
        motions.close();
        std::filesystem::remove_all(directory);
        return record;
    }
}

TEST(recorder_saves_only_shots_taken_on_the_owners_turn)
{
    const auto mine = recordWithTurn([](double) { return TurnOwner::Mine; });
    CHECK(mine.saved);
    CHECK(mine.shotTurn.rfind("turn,mine,", 0) == 0);
    CHECK(mine.motionTurn.rfind("turn,1,mine,", 0) == 0);
    CHECK(mine.outcome.rfind("saved 1", 0) == 0);

    // A teammate's or an opponent's shot is not saved, and says why.
    const auto other = recordWithTurn([](double) { return TurnOwner::Other; });
    CHECK(!other.saved);
    CHECK(other.motionTurn.rfind("turn,1,other,", 0) == 0);
    CHECK(other.outcome.find("not your turn") != std::string::npos);

    // The badge hidden for a moment in the second before the stroke leaves
    // the turn unsettled, and the shot is not learned from.
    const auto hidden = recordWithTurn([](double t)
        { return t > 0.40 && t < 0.45 ? TurnOwner::Unknown : TurnOwner::Mine; });
    CHECK(!hidden.saved);
    CHECK(hidden.motionTurn.rfind("turn,1,unsettled,", 0) == 0);
    CHECK(hidden.outcome.find("turn is not settled") != std::string::npos);
}
