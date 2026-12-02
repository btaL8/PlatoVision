// Compare recorded games with what the preview predicted at the moment of the shot.
//
//   shot_outcome_check <recording.mp4> [more recordings...] > outcomes.csv
//
// Each recording is replayed through the live analysis. The last aimed
// prediction before the cue ball moves is kept, and after the shot:
//
//   object rows: when the first contact is a ball, that ball is followed from
//   its resting place. The engine sends it along the line of centers; real
//   friction can "throw" it toward the cue ball's travel. error_deg is
//   positive toward the cue ball's direction of travel.
//
//   rest rows: when the cue ball meets no ball, it is followed until it stops.
//   The observed travel and resting point are compared with the predicted
//   path, whose length comes from the charge bar. Shots where the ball is
//   lost (pocketed) or comes near another ball are skipped.
//
// Distances are in ball radii. A summary goes to stderr.

#include "BallDetector.h"
#include "TrajectoryPipeline.h"
#include "VideoReplay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <iostream>
#include <optional>
#include <string>
#include <vector>

namespace
{
    constexpr double pi = 3.14159265358979323846;

    double degrees(cv::Point2f from, cv::Point2f to)
    {
        return std::atan2(from.x * to.y - from.y * to.x, from.dot(to)) * 180.0 / pi;
    }

    cv::Point2f unit(cv::Point2f v)
    {
        const auto length = static_cast<float>(cv::norm(v));
        return length > 0.0f ? v * (1.0f / length) : cv::Point2f{};
    }

    struct Aimed
    {
        double time = 0.0;
        cv::Rect table;
        cv::Point2f cue;
        float radius = 0.0f;
        std::optional<float> power;
        bool ballFirst = false;
        // Ball contact.
        cv::Point2f object, ghost, predicted;
        float freeTravel = 0.0f;
        // Cushion-only path.
        std::vector<TrajectorySegment> cuePath;
    };

    struct Tracked
    {
        Aimed aim;
        double launched = 0.0;
        std::vector<cv::Point2f> offsets;   // object ball, from its start
        std::vector<cv::Point2f> track;     // cue ball, in order
        double lastSeen = 0.0, stillSince = -1.0;
        bool lost = false;
    };

    std::vector<std::pair<double, double>> throws;
    std::vector<double> travelRatios, restErrors;

    void finishObject(const char* recording, const Tracked& shot)
    {
        if (shot.offsets.size() < 3)
            return;
        cv::Point2f sum{};
        float travel = 0.0f;
        for (const auto& offset : shot.offsets)
        {
            sum += offset;
            travel = (std::max)(travel, static_cast<float>(cv::norm(offset)));
        }
        const auto observed = unit(sum);
        const auto cueTravel = unit(shot.aim.ghost - shot.aim.cue);
        const double cut = std::abs(degrees(cueTravel, shot.aim.predicted));
        const double side = degrees(shot.aim.predicted, cueTravel) >= 0.0 ? 1.0 : -1.0;
        const double error = side * degrees(shot.aim.predicted, observed);
        throws.emplace_back(cut, error);
        std::printf("object,%s,%.3f,%.3f,cut_deg=%.2f,error_deg=%.3f,samples=%zu,travel_r=%.2f\n",
            recording, shot.launched, shot.aim.power.value_or(-1.0f), cut, error,
            shot.offsets.size(), travel / shot.aim.radius);
    }

    void finishRest(const char* recording, const Tracked& shot)
    {
        if (shot.lost || shot.track.size() < 5 || !shot.aim.power || shot.aim.cuePath.empty())
            return;
        const auto& path = shot.aim.cuePath;
        if (path.back().endType != CollisionType::Rest)
            return;
        double predicted = 0.0, observed = cv::norm(shot.track.front() - shot.aim.cue);
        for (const auto& leg : path)
            predicted += cv::norm(leg.end - leg.start);
        for (std::size_t i = 1; i < shot.track.size(); ++i)
            observed += cv::norm(shot.track[i] - shot.track[i - 1]);
        const double r = shot.aim.radius;
        const double restError = cv::norm(shot.track.back() - path.back().end) / r;
        travelRatios.push_back(observed / predicted);
        restErrors.push_back(restError);
        std::printf("rest,%s,%.3f,%.3f,predicted_travel_r=%.2f,observed_travel_r=%.2f,"
            "ratio=%.3f,rest_error_r=%.2f,legs=%zu\n", recording, shot.launched, *shot.aim.power,
            predicted / r, observed / r, observed / predicted, restError, path.size());
    }

    double median(std::vector<double> values)
    {
        std::sort(values.begin(), values.end());
        return values.empty() ? 0.0 : values[values.size() / 2];
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: shot_outcome_check <recording.mp4> [more recordings...]\n";
        return 2;
    }

    std::printf("kind,recording,time_s,power,values...\n");
    for (int file = 1; file < argc; ++file)
    {
        TrajectoryPipeline pipeline;
        BallDetector detector;
        std::optional<Aimed> aimed;
        std::optional<Tracked> tracked;
        cv::Rect radiusTable;
        float cueRadius = 0.0f;
        const char* recording = argv[file];

        decodeRecording(recording, [&](cv::Mat& frame, std::chrono::microseconds media)
        {
            const double now = media.count() / 1e6;
            const cv::Mat raw = tracked ? frame.clone() : cv::Mat();
            const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);

            if (tracked)
            {
                auto& shot = *tracked;
                const auto& aim = shot.aim;
                bool done = aim.table != stats.tableRect;
                if (!done && aim.ballFirst)
                {
                    std::optional<cv::Point2f> best;
                    for (const auto& ball : detector.detect(raw, aim.table))
                    {
                        const auto offset = ball.center - aim.object;
                        const double distance = cv::norm(offset);
                        if (distance < 1.5 * aim.radius || distance > aim.freeTravel ||
                            std::abs(degrees(aim.predicted, offset)) > 40.0)
                            continue;
                        if (!best || distance < cv::norm(*best))
                            best = offset;
                    }
                    if (best)
                        shot.offsets.push_back(*best);
                    done = shot.offsets.size() >= 6 || now - shot.launched > 1.5;
                    if (done)
                        finishObject(recording, shot);
                }
                else if (!done)
                {
                    if (stats.measuredCue)
                    {
                        const auto position = *stats.measuredCue;
                        // Another ball nearby means a collision may change the path.
                        for (const auto& ball : detector.detect(raw, aim.table))
                        {
                            const double gap = cv::norm(ball.center - position);
                            if (gap > 0.6 * aim.radius && gap < 2.4 * aim.radius)
                                shot.lost = true;
                        }
                        const bool still = !shot.track.empty() &&
                            cv::norm(position - shot.track.back()) < 0.08 * aim.radius;
                        if (!still)
                            shot.stillSince = -1.0;
                        else if (shot.stillSince < 0.0)
                            shot.stillSince = now;
                        if (!still || shot.track.empty())
                            shot.track.push_back(position);
                        shot.lastSeen = now;
                    }
                    else if (now - shot.lastSeen > 0.3)
                        shot.lost = true;
                    done = shot.lost || now - shot.launched > 12.0 ||
                        (shot.stillSince >= 0.0 && now - shot.stillSince > 0.4);
                    if (done)
                        finishRest(recording, shot);
                }
                if (done)
                    tracked.reset();
                return true;
            }

            const auto& prediction = stats.prediction;
            if (prediction.valid && stats.measuredCue && !stats.motion.moving)
            {
                Aimed aim;
                aim.time = now;
                aim.table = stats.tableRect;
                aim.cue = *stats.measuredCue;
                aim.power = stats.shotPower;
                aim.ballFirst = prediction.firstCollision.type == CollisionType::Ball;
                if (aim.ballFirst && prediction.ghostBallValid && !prediction.objectPath.empty())
                {
                    const auto& leg = prediction.objectPath.front();
                    aim.object = leg.start;
                    aim.ghost = prediction.ghostBall;
                    aim.predicted = unit(leg.end - leg.start);
                    aim.radius = 0.5f * static_cast<float>(cv::norm(leg.start - prediction.ghostBall));
                    aim.freeTravel = (std::min)(8.0f * aim.radius,
                        static_cast<float>(cv::norm(leg.end - leg.start)) - aim.radius);
                }
                else if (!aim.ballFirst)
                {
                    aim.cuePath = prediction.cuePath;
                    // The ball size only changes with the table layout.
                    if (radiusTable != stats.tableRect)
                    {
                        cueRadius = 0.0f;
                        for (const auto& ball : detector.detect(frame, stats.tableRect))
                            if (cv::norm(ball.center - aim.cue) < ball.radius)
                                cueRadius = ball.radius;
                        if (cueRadius > 0.0f)
                            radiusTable = stats.tableRect;
                    }
                    aim.radius = cueRadius;
                }
                if (aim.radius > 0.0f)
                    aimed = aim;
                else if (aimed && now - aimed->time > 0.5)
                    aimed.reset();
            }
            else if (aimed && stats.measuredCue && now - aimed->time < 0.5 &&
                cv::norm(*stats.measuredCue - aimed->cue) > 0.5 * aimed->radius)
            {
                tracked = Tracked{*aimed, now, {}, {}, now, -1.0, false};
                aimed.reset();
            }
            return true;
        });
    }

    if (!throws.empty())
    {
        std::fprintf(stderr, "\nobject ball direction (deg, + = toward the cue ball's travel)\n"
                             "cut range    shots   mean  median\n");
        for (const auto [low, high] : {std::pair{0.0, 15.0}, {15.0, 30.0}, {30.0, 45.0}, {45.0, 90.0}})
        {
            std::vector<double> errors;
            for (const auto& [cut, error] : throws)
                if (cut >= low && cut < high)
                    errors.push_back(error);
            if (errors.empty())
                continue;
            double mean = 0.0;
            for (const double e : errors)
                mean += e;
            std::fprintf(stderr, "%4.0f-%-4.0f  %6zu  %6.2f  %6.2f\n", low, high, errors.size(),
                mean / errors.size(), median(errors));
        }
    }
    if (!travelRatios.empty())
        std::fprintf(stderr, "\ncue ball stops: %zu shots, observed/predicted travel median %.3f, "
            "resting point error median %.2f radii\n", travelRatios.size(), median(travelRatios),
            median(restErrors));
    return 0;
}
