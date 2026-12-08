#include "TrajectoryErrorAnalyzer.h"

#include "LivePhysicsCalibrator.h"
#include "ReboundCalibration.h"
#include "TrajectoryPrecision.h"
#include "TrajectoryValidator.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace
{
    using TrajectoryValidator::ContactCheck;
    using TrajectoryValidator::ContactStatus;
    using TrajectoryValidator::ObservedCushion;

    constexpr std::string_view replayHeader =
        "clip,partition,table_x,table_y,table_width,table_height,ball_radius,"
        "launch_x,launch_y,aim_dx,aim_dy,observed_x,observed_y,shot_power,"
        "wall1,x1,y1,in1_deg,out1_deg,wall2,x2,y2,in2_deg,out2_deg,wall3,x3,y3,in3_deg,out3_deg";
    constexpr std::string_view pocketHeader =
        ",p0_x,p0_y,p0_r,p1_x,p1_y,p1_r,p2_x,p2_y,p2_r,"
        "p3_x,p3_y,p3_r,p4_x,p4_y,p4_r,p5_x,p5_y,p5_r";
    constexpr double degreesToRadians = 0.017453292519943295;

    struct Replay
    {
        std::string_view clip;
        std::string_view partition;
        cv::Rect table;
        DetectedBall cue;
        DetectedAim aim;
        cv::Point2f observedStart;
        std::optional<float> power;
        float sideSpin = 0.0f;
        std::vector<ObservedCushion> contacts;
        std::vector<DetectedPocket> pockets;
    };

    template<class T>
    bool parse(std::string_view text, T& value)
    {
        if (text.empty())
            return false;

        const auto* end = text.data() + text.size();
        const auto [ptr, error] = std::from_chars(text.data(), end, value);
        return error == std::errc{} && ptr == end && std::isfinite(value);
    }

    std::optional<cv::Point2f> normalForWall(std::string_view wall)
    {
        if (wall == "left") return cv::Point2f(1, 0);
        if (wall == "right") return cv::Point2f(-1, 0);
        if (wall == "top") return cv::Point2f(0, 1);
        if (wall == "bottom") return cv::Point2f(0, -1);
        return std::nullopt;
    }

    std::string_view wallForNormal(const cv::Point2f& normal)
    {
        if (normal.x > 0) return "left";
        if (normal.x < 0) return "right";
        if (normal.y > 0) return "top";
        return "bottom";
    }

    cv::Point2f bearing(cv::Point2f normal, float degrees, bool incoming)
    {
        const auto ideal = normal * (incoming ? -1.0f : 1.0f);
        const cv::Point2f tangent(std::abs(normal.y), std::abs(normal.x));
        const double radians = degrees * degreesToRadians;
        return ideal * static_cast<float>(std::cos(radians)) +
            tangent * static_cast<float>(std::sin(radians));
    }

    bool parseReplay(std::string_view line, Replay& replay, bool livePockets, bool withSpin)
    {
        std::array<std::string_view, 48> fields;
        constexpr std::size_t contactEnd = 29;
        const auto pocketEnd = livePockets ? contactEnd + 18 : contactEnd;
        const auto count = pocketEnd + static_cast<int>(withSpin);
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto comma = line.find(',');
            if ((i + 1 < count) != (comma != std::string_view::npos))
                return false;
            fields[i] = line.substr(0, comma);
            if (comma != std::string_view::npos)
                line.remove_prefix(comma + 1);
        }

        if (fields[0].empty() || fields[1].empty() ||
            !parse(fields[2], replay.table.x) || !parse(fields[3], replay.table.y) ||
            !parse(fields[4], replay.table.width) || !parse(fields[5], replay.table.height) ||
            replay.table.empty() ||
            !parse(fields[6], replay.cue.radius) || replay.cue.radius <= 0 ||
            !parse(fields[7], replay.cue.center.x) || !parse(fields[8], replay.cue.center.y) ||
            !parse(fields[9], replay.aim.direction.x) || !parse(fields[10], replay.aim.direction.y) ||
            cv::norm(replay.aim.direction) <= 0.001 ||
            !parse(fields[11], replay.observedStart.x) || !parse(fields[12], replay.observedStart.y))
            return false;

        replay.clip = fields[0];
        replay.partition = fields[1];
        replay.cue.isCueBall = true;
        replay.aim.valid = true;
        replay.aim.start = replay.cue.center;
        if (!fields[13].empty())
        {
            float power;
            if (!parse(fields[13], power) || power < 0 || power > 1)
                return false;
            replay.power = power;
        }

        bool ended = false;
        for (std::size_t j = 14; j < contactEnd; j += 5)
        {
            if (std::all_of(fields.begin() + j, fields.begin() + j + 5,
                [](std::string_view field) { return field.empty(); }))
            {
                ended = true;
                continue;
            }

            const auto normal = normalForWall(fields[j]);
            cv::Point2f point;
            float incoming, outgoing;
            if (ended || !normal || !parse(fields[j + 1], point.x) ||
                !parse(fields[j + 2], point.y) || !parse(fields[j + 3], incoming) ||
                !parse(fields[j + 4], outgoing) || std::abs(incoming) >= 90 ||
                std::abs(outgoing) >= 90)
                return false;

            replay.contacts.push_back({point, *normal, bearing(*normal, incoming, true),
                bearing(*normal, outgoing, false)});
        }
        if (withSpin && !fields[pocketEnd].empty() &&
            (!parse(fields[pocketEnd], replay.sideSpin) || std::abs(replay.sideSpin) > 1.0f))
            return false;
        for (std::size_t j = contactEnd; j < pocketEnd; j += 3)
        {
            DetectedPocket pocket{};
            if (!parse(fields[j], pocket.center.x) || !parse(fields[j + 1], pocket.center.y) ||
                !parse(fields[j + 2], pocket.radius) || pocket.radius <= 0.0f)
                return false;
            pocket.confidence = 1.0f;
            replay.pockets.push_back(pocket);
        }
        return !replay.contacts.empty();
    }

    TableModel buildReplayTable(const Replay& replay, const LivePhysicsProfile* profile)
    {
        if (!replay.pockets.empty())
            return TableGeometry{}.build(replay.table, replay.pockets, TableGeometry::drawnBallRadius(replay.table), profile);

        // This format describes open-table clips using the six pocket anchors.
        // Replays with an observed pocket or object-ball contact are excluded upstream.
        const auto& rect = replay.table;
        const float x = static_cast<float>(rect.x), y = static_cast<float>(rect.y);
        const float w = static_cast<float>(rect.width), h = static_cast<float>(rect.height);
        const float shortSide = (std::min)(w, h);
        const float corner = shortSide * 0.058f, middle = shortSide * 0.049f;
        const bool vertical = h > w;
        return TableGeometry{}.build(rect, {
            {{x, y}, corner, 1}, {{x + w, y}, corner, 1},
            {{x, y + h}, corner, 1}, {{x + w, y + h}, corner, 1},
            {vertical ? cv::Point2f(x, y + h / 2) : cv::Point2f(x + w / 2, y), middle, 1},
            {vertical ? cv::Point2f(x + w, y + h / 2) : cv::Point2f(x + w / 2, y + h), middle, 1}},
            TableGeometry::drawnBallRadius(replay.table), profile);
    }

    std::string_view statusName(ContactStatus status)
    {
        switch (status)
        {
        case ContactStatus::Matched: return "matched";
        case ContactStatus::MissingPrediction: return "missing_prediction";
        case ContactStatus::WrongEvent: return "wrong_event";
        case ContactStatus::WrongWall: return "wrong_wall";
        case ContactStatus::InvalidSegment: return "invalid_segment";
        case ContactStatus::AfterMismatch: return "after_mismatch";
        }
        return {};
    }

    double planeError(const cv::Rect2f& bounds, const ObservedCushion& measured)
    {
        const auto n = measured.normal;
        const cv::Point2f plane(n.x < 0 ? bounds.x + bounds.width : bounds.x,
            n.y < 0 ? bounds.y + bounds.height : bounds.y);
        return (plane - measured.position).dot(n);
    }

    void printDiagnostic(const Replay& replay, const LivePhysicsProfile* profile)
    {
        if (profile && !profile->matches(replay.table, replay.cue.radius))
            profile = nullptr;
        const auto table = buildReplayTable(replay, profile);
        PhysicsEngine engine;
        auto predict = [&](const DetectedBall& cue, const DetectedAim& aim)
        {
            const auto scope = replay.pockets.empty() ? PredictionScope::CueCushions :
                PredictionScope::CueAndObject;
            return engine.predict(table, {cue}, aim, replay.power, scope, profile, replay.sideSpin);
        };

        const auto predicted = predict(replay.cue, replay.aim);
        auto measuredCue = replay.cue;
        measuredCue.center = replay.observedStart;
        auto measuredAim = replay.aim;
        measuredAim.start = replay.observedStart;
        const auto centerCorrected = predict(measuredCue, measuredAim);
        measuredAim.direction = replay.contacts.front().incoming;
        const auto launchCorrected = predict(measuredCue, measuredAim);
        auto compare = [&](const PhysicsResult& result)
        {
            return TrajectoryValidator::compareCueContacts(
                result.cuePath, replay.observedStart, replay.contacts);
        };
        const auto checks = compare(predicted);
        const auto visible = TrajectoryPrecision::visibleCuePath(predicted.cuePath, table);
        const auto centerChecks = compare(centerCorrected);
        const auto launchChecks = compare(launchCorrected);
        const auto centerError = cv::norm(replay.cue.center - replay.observedStart);
        const double aimError = TrajectoryValidator::signedDirectionError(
            measuredAim.direction, replay.aim.direction);
        ReboundCalibration::ReboundState state;

        for (std::size_t i = 0; i < replay.contacts.size(); ++i)
        {
            const auto& observed = replay.contacts[i];
            const auto reflected = observed.incoming -
                observed.normal * (2.0f * observed.incoming.dot(observed.normal));
            std::optional<cv::Point2f> profiled;
            if (profile)
                profiled = profile->rebound(reflected, observed.normal, static_cast<int>(i + 1),
                    i == 0 ? cv::Point2f{} : replay.contacts[i - 1].normal, replay.power);
            // As the engine draws it: cushion friction, unless a profile rule
            // replaces the spin-free rebound.
            auto isolated = ReboundCalibration::cueRebound(
                observed.incoming, observed.normal, replay.sideSpin, state).direction;
            if (profiled)
                isolated = ReboundCalibration::applySideSpin(*profiled, observed.normal, replay.sideSpin, static_cast<int>(i));
            const auto& check = checks[i];
            const auto printComparison = [](const ContactCheck& item)
            {
                std::cout << ',' << statusName(item.status);
                if (item.status == ContactStatus::Matched)
                    std::cout << ',' << item.error.endpointPixels << ',' << item.error.crossTrackPixels
                        << ',' << item.error.directionDegrees;
                else
                    std::cout << ",,,";
            };

            std::cout << replay.clip << ',' << replay.partition << ',' << (i + 1)
                << ',' << wallForNormal(observed.normal) << ',' << replay.cue.radius
                << ',' << centerError << ',' << aimError << ',';
            if (table.valid)
                std::cout << planeError(table.bounds, observed);
            std::cout << ',' << TrajectoryValidator::signedDirectionError(observed.outgoing, isolated);
            printComparison(check);
            printComparison(centerChecks[i]);
            printComparison(launchChecks[i]);
            if (check.status == ContactStatus::Matched)
            {
                const auto& leg = predicted.cuePath[i];
                const auto delta = leg.end - leg.start;
                const auto offset = (i == 0 ? replay.observedStart :
                    replay.contacts[i - 1].position) - leg.start;
                const auto length = cv::norm(delta);
                const double startCross = (static_cast<double>(delta.x) * offset.y -
                    static_cast<double>(delta.y) * offset.x) / length;
                const auto measuredStart = i == 0 ? replay.observedStart :
                    replay.contacts[i - 1].position;
                const double error = TrajectoryValidator::signedDirectionError(
                    delta, observed.position - measuredStart);
                const double signedGrowth = std::sin(error * degreesToRadians);
                const double visibleLength = i < visible.fullLegs ? length :
                    i == visible.fullLegs && visible.partialLeg
                    ? cv::norm(visible.partialLeg->end - visible.partialLeg->start) : 0.0;
                std::cout << ',' << length << ',' << startCross << ','
                    << signedGrowth << ',' << visibleLength << ',';
                if (visibleLength > 0.0)
                    std::cout << (std::max)(std::abs(startCross),
                        std::abs(startCross + visibleLength * signedGrowth));
            }
            else
                std::cout << ",,,,,";
            std::cout << '\n';
        }
    }
}

int TrajectoryErrorAnalyzer::analyzeCsv(const char* path, const LivePhysicsProfile* profile)
{
    std::ifstream input(path);
    std::string line;
    if (!std::getline(input, line))
    {
        std::cerr << "Unable to open replay CSV.\n";
        return 2;
    }
    if (!line.empty() && line.back() == '\r')
        line.pop_back();
    const bool withSpin = line.ends_with(",side_spin");
    if (withSpin)
        line.resize(line.size() - std::string_view(",side_spin").size());
    const bool livePockets = line == std::string(replayHeader) + std::string(pocketHeader);
    if (line != replayHeader && !livePockets)
    {
        std::cerr << "Expected replay CSV header\n" << replayHeader << '\n';
        return 2;
    }

    std::cout << "clip,partition,contact,wall,ball_radius,start_error_px,aim_error_deg,"
        "plane_error_px,isolated_rebound_error_deg,status,endpoint_error_px,cross_track_error_px,"
        "leg_error_deg,measured_center_status,measured_center_endpoint_px,measured_center_cross_px,"
        "measured_center_angle_deg,measured_launch_status,measured_launch_endpoint_px,"
        "measured_launch_cross_px,measured_launch_angle_deg,predicted_length_px,"
        "signed_start_cross_px,signed_cross_px_per_px,visible_length_px,visible_max_lateral_px\n";
    std::cout << std::setprecision(9);

    std::size_t row = 1;
    while (std::getline(input, line))
    {
        ++row;
        if (!line.empty() && line.back() == '\r')
            line.pop_back();
        Replay replay;
        if (!parseReplay(line, replay, livePockets, withSpin))
        {
            std::cerr << "Invalid replay CSV at row " << row << '\n';
            return 2;
        }
        printDiagnostic(replay, profile);
    }
    return input.eof() && row > 1 ? 0 : 2;
}
