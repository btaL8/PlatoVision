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

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cmath>
#include <cstdlib>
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
    // Shot power changes how far the ball runs and how it leaves a contact,
    // so both summaries are also split by the charge reading.
    std::vector<std::pair<double, double>> ratioByPower, throwByPower;

    void summarizeByPower(const char* title, const std::vector<std::pair<double, double>>& values);

    void finishObject(const char* recording, const Tracked& shot)
    {
        if (shot.offsets.size() < 2)
        {
            std::fprintf(stderr, "%.2f s: object ball not followed (%zu samples)\n",
                shot.launched, shot.offsets.size());
            return;
        }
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
        if (shot.aim.power)
            throwByPower.emplace_back(*shot.aim.power, error);
        // The engine's distance between centers at the contact, on the scale
        // of a felt 697 pixels across.
        const double contact = 2.0 * shot.aim.radius * 697.0 /
            (std::min)(shot.aim.table.width, shot.aim.table.height);
        std::printf("object,%s,%.3f,%.3f,cut_deg=%.2f,error_deg=%.3f,samples=%zu,travel_r=%.2f,contact_px697=%.2f\n",
            recording, shot.launched, shot.aim.power.value_or(-1.0f), cut, error,
            shot.offsets.size(), travel / shot.aim.radius, contact);
    }

    void finishRest(const char* recording, const Tracked& shot)
    {
        const char* skipped = shot.lost ? "lost or near another ball"
            : shot.track.size() < 5 ? "too few positions"
            : !shot.aim.power ? "no charge reading"
            : shot.aim.cuePath.empty() || shot.aim.cuePath.back().endType != CollisionType::Rest
                ? "prediction does not end at rest" : nullptr;
        if (skipped)
        {
            std::fprintf(stderr, "%.2f s: cue ball stop skipped (%s)\n", shot.launched, skipped);
            return;
        }
        const auto& path = shot.aim.cuePath;
        double predicted = 0.0, observed = cv::norm(shot.track.front() - shot.aim.cue);
        for (const auto& leg : path)
            predicted += cv::norm(leg.end - leg.start);
        for (std::size_t i = 1; i < shot.track.size(); ++i)
            observed += cv::norm(shot.track[i] - shot.track[i - 1]);
        const double r = shot.aim.radius;
        const double restError = cv::norm(shot.track.back() - path.back().end) / r;
        travelRatios.push_back(observed / predicted);
        ratioByPower.emplace_back(*shot.aim.power, observed / predicted);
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

    void summarizeByPower(const char* title, const std::vector<std::pair<double, double>>& values)
    {
        if (values.empty())
            return;
        std::fprintf(stderr, "\n%s by power\npower       shots  median\n", title);
        for (const auto [low, high] : {std::pair{0.0, 0.4}, {0.4, 0.7}, {0.7, 0.9}, {0.9, 1.01}})
        {
            std::vector<double> bin;
            for (const auto& [power, value] : values)
                if (power >= low && power < high)
                    bin.push_back(value);
            if (!bin.empty())
                std::fprintf(stderr, "%.1f-%-4.1f  %6zu  %6.3f\n", low, (std::min)(high, 1.0), bin.size(), median(bin));
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: shot_outcome_check <recording.mp4> [more recordings...]\n";
        return 2;
    }

    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    // Optional: PLATO_DEBUG_DIR saves the first frames of each followed object
    // ball; PLATO_UNTIL stops each recording after that many seconds;
    // PLATO_NEAR="t1,t2,..." analyzes only the frames from 4 s before to 3 s
    // after those times (for example the launches of chosen shots);
    // PLATO_CONTACTS prints the engine's ball-contact distance on every aimed
    // frame whose prediction meets a ball first.
    const bool listContacts = std::getenv("PLATO_CONTACTS") != nullptr;
    const char* debugDir = std::getenv("PLATO_DEBUG_DIR");
    const char* untilText = std::getenv("PLATO_UNTIL");
    const double until = untilText ? std::atof(untilText) : 1e12;
    std::vector<double> near;
    if (const char* nearText = std::getenv("PLATO_NEAR"))
        for (const char* p = nearText; *p; )
        {
            char* end = nullptr;
            const double t = std::strtod(p, &end);
            if (end == p)
                break;
            near.push_back(t);
            p = *end == ',' ? end + 1 : end;
        }
    const auto wanted = [&](double now)
    {
        return near.empty() || std::any_of(near.begin(), near.end(),
            [&](double t) { return now >= t - 4.0 && now <= t + 3.0; });
    };
    std::printf("kind,recording,time_s,power,values...\n");
    for (int file = 1; file < argc; ++file)
    {
        TrajectoryPipeline pipeline;
        BallDetector detector;
        std::optional<Aimed> aimed;
        std::optional<Tracked> tracked;
        const char* recording = argv[file];

        decodeRecording(recording, [&](cv::Mat& frame, std::chrono::microseconds media)
        {
            const double now = media.count() / 1e6;
            if (now > until)
                return false;
            if (!wanted(now))
                return true;
            const cv::Mat raw = tracked ? frame.clone() : cv::Mat();
            const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);

            if (tracked)
            {
                auto& shot = *tracked;
                const auto& aim = shot.aim;
                // The detected table can shift by a pixel between frames.
                const auto shift = stats.tableRect.tl() - aim.table.tl();
                bool done = stats.tableRect.empty() ||
                    std::abs(shift.x) + std::abs(shift.y) > aim.radius ||
                    std::abs(stats.tableRect.width - aim.table.width) > aim.radius ||
                    std::abs(stats.tableRect.height - aim.table.height) > aim.radius;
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
                    if (debugDir && now - shot.launched < 0.4)
                    {
                        cv::Mat view = raw.clone();
                        for (const auto& ball : detector.detect(raw, aim.table))
                            cv::circle(view, ball.center, cvRound(ball.radius), {255, 0, 255}, 2);
                        cv::line(view, aim.object, aim.object + aim.predicted * aim.freeTravel, {0, 255, 255}, 2);
                        cv::circle(view, aim.object, cvRound(aim.radius), {0, 0, 255}, 2);
                        char name[128];
                        std::snprintf(name, sizeof(name), "/object_%.2f_%+.3f.png", shot.launched, now - shot.launched);
                        cv::imwrite(std::string(debugDir) + name, view);
                    }
                    done = shot.offsets.size() >= 8 || now - shot.launched > 1.5;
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
                        // The refined center wobbles by a few tenths of a radius
                        // even on a resting ball.
                        const bool still = !shot.track.empty() &&
                            cv::norm(position - shot.track.back()) < 0.25 * aim.radius;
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
                    if (listContacts)
                        std::printf("contact,%s,%.3f,contact_px697=%.2f\n", recording, now,
                            2.0 * aim.radius * 697.0 / (std::min)(aim.table.width, aim.table.height));
                    // Fast balls cross a short window in a frame or two, so
                    // follow the whole straight first leg.
                    aim.freeTravel = static_cast<float>(cv::norm(leg.end - leg.start)) - 1.5f * aim.radius;
                }
                else if (!aim.ballFirst)
                {
                    aim.cuePath = prediction.cuePath;
                    aim.radius = stats.cueRadius;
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
                if (debugDir)
                    std::fprintf(stderr, "launch at %.2f s, %s first\n", now, aimed->ballFirst ? "ball" : "cushion");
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
    summarizeByPower("cue ball observed/predicted travel", ratioByPower);
    summarizeByPower("object ball direction error (deg)", throwByPower);
    return 0;
}
