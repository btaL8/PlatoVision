// Re-measure the cushion contacts of recorded live-calibration shots with the
// current MotionTracker and compare them with the contacts stored at capture.
//
//   remeasure_contacts <live-calibration-data/sessions> [contacts.csv]
//
// Each shot file stores the cue-ball samples the tracker used. Replaying them
// through observeCue shows how the cushion-contact fix changes the measured
// incoming and outgoing directions, and how the built-in ReboundCalibration
// response compares with each measurement. Nothing is refitted.

#include "ShotFile.h"

#include "MotionTracker.h"
#include "ReboundCalibration.h"
#include "TableGeometry.h"
#include "TrajectoryValidator.h"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <map>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

namespace
{
    using shotfile::StoredContact;
    using shotfile::angleFromNormal;
    using shotfile::normalForWall;
    using shotfile::wallIndex;
    using shotfile::wallName;
    using ShotFile = shotfile::Shot;

    // Same acceptance as LivePhysicsCalibrator::observe.
    std::vector<ObservedCushionContact> remeasure(const ShotFile& shot, const TableModel& table)
    {
        MotionTracker tracker;
        std::vector<ObservedCushionContact> contacts;
        for (const auto& point : shot.points)
        {
            const auto motion = tracker.observeCue(point.position, point.timestamp, table);
            if (motion.contact && wallIndex(motion.contact->sample.cushionNormal) >= 0 &&
                motion.contact->timestamp > shot.launch &&
                (contacts.empty() || motion.contact->timestamp > contacts.back().timestamp))
            {
                contacts.push_back(*motion.contact);
                if (contacts.size() == 4)
                    break;
            }
        }
        return contacts;
    }

    // Built-in response for one contact, given the measured incoming direction.
    cv::Point2f predictOutgoing(cv::Point2f incoming, cv::Point2f normal, int ordinal,
        cv::Point2f firstNormal, const ShotFile& shot, ReboundCalibration::ReboundState& state)
    {
        const auto reflected = incoming - normal * (2.0f * incoming.dot(normal));
        auto predicted = ReboundCalibration::adjustDirection(
            reflected, normal, ordinal, &firstNormal, shot.power, state);
        return ReboundCalibration::applySideSpin(predicted, normal, shot.sideSpin, ordinal);
    }

    struct Stats
    {
        int count = 0;
        double inShift = 0.0, outShift = 0.0, outShiftAbs = 0.0;
        double oldError = 0.0, newError = 0.0, oldAbs = 0.0, newAbs = 0.0;
        double speedRatio = 0.0;

        void add(double dIn, double dOut, double eOld, double eNew, double ratio)
        {
            ++count;
            inShift += dIn;
            outShift += dOut;
            outShiftAbs += std::abs(dOut);
            oldError += eOld;
            newError += eNew;
            oldAbs += std::abs(eOld);
            newAbs += std::abs(eNew);
            speedRatio += ratio;
        }
    };
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: remeasure_contacts <sessions directory> [contacts.csv]\n";
        return 2;
    }
    const std::filesystem::path root = argv[1];
    std::ofstream detail;
    if (argc >= 3)
        detail.open(argv[2]);
    std::ostream& rows = detail.is_open() ? static_cast<std::ostream&>(detail) : std::cout;
    rows << std::setprecision(6)
        << "session,shot,contact,wall,segment,side_spin,power,status,"
           "old_in_deg,new_in_deg,old_out_deg,new_out_deg,out_shift_deg,"
           "old_speed_ratio,new_speed_ratio,old_isolated_error_deg,new_isolated_error_deg\n";

    const auto files = shotfile::list(root);

    int shots = 0, skipped = 0, stored = 0, matched = 0, lost = 0, added = 0;
    std::map<std::string, Stats> groups;
    Stats all;
    for (const auto& file : files)
    {
        const auto shot = shotfile::read(file);
        if (!shot || shot->points.size() < 6)
        {
            ++skipped;
            continue;
        }
        // As live: older shot files hold the circle fit of the launch frame.
        const auto table = TableGeometry{}.build(shot->rect, shot->pockets,
            TableGeometry::drawnBallRadius(shot->rect));
        if (!table.valid)
        {
            ++skipped;
            continue;
        }
        ++shots;
        const auto fresh = remeasure(*shot, table);
        stored += static_cast<int>(shot->contacts.size());

        const auto session = file.parent_path().filename().string();
        const auto shotName = file.stem().string();
        ReboundCalibration::ReboundState oldState, newState;
        const std::size_t count = (std::max)(shot->contacts.size(), fresh.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            const StoredContact* old = i < shot->contacts.size() ? &shot->contacts[i] : nullptr;
            const ObservedCushionContact* now = i < fresh.size() ? &fresh[i] : nullptr;
            // Stored contacts were cut after the validated prefix. A contact
            // is the same event when the wall agrees and the times are close.
            const bool same = old && now && wallIndex(now->sample.cushionNormal) == old->wall &&
                std::abs(now->timestamp - old->timestamp) < 0.05;
            const char* status = same ? "matched" : old && now ? "different" : old ? "lost" : "new";
            rows << session << ',' << shotName << ',' << (i + 1) << ','
                << wallName(old ? old->wall : wallIndex(now->sample.cushionNormal)) << ','
                << (old ? old->segment : now->cushionSegment) << ',' << shot->sideSpin << ','
                << (shot->power ? *shot->power : -1.0f) << ',' << status;
            if (!same)
            {
                rows << ",,,,,,,,,\n";
                if (old && !now) ++lost;
                if (now && !old) ++added;
                // Later contacts no longer share a history; stop comparing.
                if (old && now) ++lost;
                break;
            }
            ++matched;
            const auto normal = normalForWall(old->wall);
            const auto firstNormal = normalForWall(shot->contacts.front().wall);
            const auto oldPrediction = predictOutgoing(old->incoming, normal, int(i), firstNormal, *shot, oldState);
            const auto newPrediction = predictOutgoing(now->sample.incomingVelocity, normal, int(i), firstNormal, *shot, newState);
            const double oldIn = angleFromNormal(old->incoming, normal);
            const double newIn = angleFromNormal(now->sample.incomingVelocity, normal);
            const double oldOut = angleFromNormal(old->outgoing, normal);
            const double newOut = angleFromNormal(now->sample.outgoingVelocity, normal);
            const double oldRatio = cv::norm(old->outgoing) / cv::norm(old->incoming);
            const double newRatio = cv::norm(now->sample.outgoingVelocity) / cv::norm(now->sample.incomingVelocity);
            const double oldError = TrajectoryValidator::signedDirectionError(old->outgoing, oldPrediction);
            const double newError = TrajectoryValidator::signedDirectionError(now->sample.outgoingVelocity, newPrediction);
            rows << ',' << oldIn << ',' << newIn << ',' << oldOut << ',' << newOut << ','
                << (newOut - oldOut) << ',' << oldRatio << ',' << newRatio << ','
                << oldError << ',' << newError << '\n';

            const double inShift = newIn - oldIn, outShift = newOut - oldOut;
            const auto key = std::to_string(i + 1) + " " + wallName(old->wall);
            groups[key].add(inShift, outShift, oldError, newError, newRatio / oldRatio);
            all.add(inShift, outShift, oldError, newError, newRatio / oldRatio);
        }
    }

    std::cout << std::fixed << std::setprecision(2)
        << "shots " << shots << " (skipped " << skipped << "), stored contacts " << stored
        << ", matched " << matched << ", lost " << lost << ", new " << added << "\n\n"
        << "contact wall      n  mean_in_shift  mean_out_shift  mean_|out_shift|  speed_ratio_change"
           "  old_error  new_error  old_|error|  new_|error|\n";
    const auto print = [](const std::string& name, const Stats& s)
    {
        if (!s.count)
            return;
        std::cout << std::left << std::setw(16) << name << std::right << std::setw(4) << s.count
            << std::setw(15) << s.inShift / s.count << std::setw(16) << s.outShift / s.count
            << std::setw(18) << s.outShiftAbs / s.count
            << std::setw(19) << (s.speedRatio / s.count - 1.0) * 100.0 << '%'
            << std::setw(11) << s.oldError / s.count << std::setw(11) << s.newError / s.count
            << std::setw(13) << s.oldAbs / s.count << std::setw(13) << s.newAbs / s.count << '\n';
    };
    for (const auto& [name, stats] : groups)
        print(name, stats);
    print("all", all);
    return 0;
}
