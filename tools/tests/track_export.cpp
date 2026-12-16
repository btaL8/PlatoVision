// Export the measured path of every ball in every shot of a recorded game.
//
//   track_export <recording.mp4> > tracks.csv
//
// The rebound recorder keeps only clean cushion legs of the cue ball. This
// keeps everything a physical model can be checked against: each ball's
// position in every frame from the moment the cue ball leaves its rest
// position until all balls stop, the charge and the spin dial read before
// the stroke, and where balls disappear (pockets). Rows:
//
//   shot,id,launch_s,table_x,table_y,table_w,table_h,radius,power,tip_x,tip_y,dial_age_s
//   ball,shot,ball,is_cue,rest_x,rest_y,b,g,r      color inside the ball at rest
//   pos,shot,ball,time_s,x,y,source               one per frame the ball was seen;
//                                                   source h: circle, b: image change
//   end,shot,ball,state,time_s,x,y                  state: rest, lost
//
// Balls are matched frame to frame by the nearest detection to the position
// predicted from the last two observations, with a gate that grows with the
// ball's speed, and the cue ball keeps the white-ball detection.

#include "AimDetector.h"
#include "BallDetector.h"
#include "ReboundCalibration.h"
#include "SpinIndicator.h"
#include "TrajectoryPipeline.h"
#include "TrajectoryPrecision.h"
#include "VideoReplay.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>


#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <iostream>
#include <optional>
#include <vector>

namespace
{
    struct Track
    {
        int id = 0;
        bool cue = false;
        cv::Point2f rest;
        cv::Vec3f color;
        std::vector<std::pair<double, cv::Point2f>> samples;
        double lastSeen = 0.0;
        double stillSince = -1.0;
        bool lost = false;
    };

    cv::Vec3f meanColor(const cv::Mat& frame, cv::Point2f center, float radius)
    {
        cv::Mat mask = cv::Mat::zeros(frame.size(), CV_8U);
        cv::circle(mask, center, (std::max)(1, cvRound(0.6f * radius)), 255, cv::FILLED);
        const auto mean = cv::mean(frame, mask);
        return {float(mean[0]), float(mean[1]), float(mean[2])};
    }

    cv::Point2f predict(const Track& t, double now)
    {
        const auto& s = t.samples;
        if (s.empty())
            return t.rest;
        if (s.size() < 2)
            return s.back().second;
        const double dt = s.back().first - s[s.size() - 2].first;
        if (dt <= 0.0)
            return s.back().second;
        const auto velocity = (s.back().second - s[s.size() - 2].second) * float(1.0 / dt);
        return s.back().second + velocity * float(now - s.back().first);
    }

    float colorDistance(cv::Vec3f a, cv::Vec3f b)
    {
        return (std::abs(a[0] - b[0]) + std::abs(a[1] - b[1]) + std::abs(a[2] - b[2])) / 3.0f;
    }

    // The cue ball and the stick's ferrule: bright and nearly gray.
    bool isWhite(cv::Vec3f bgr)
    {
        const float low = (std::min)({bgr[0], bgr[1], bgr[2]}), high = (std::max)({bgr[0], bgr[1], bgr[2]});
        return low > 170.0f && high - low < 50.0f;
    }

    // The share of the ball's inside that is white. The cue ball is white
    // throughout; a striped ball has a colored band across its middle.
    float whiteShare(const cv::Mat& frame, cv::Point2f center, float radius)
    {
        const int r = (std::max)(2, cvRound(0.8f * radius));
        const cv::Rect box = cv::Rect(cvRound(center.x) - r, cvRound(center.y) - r, 2 * r + 1, 2 * r + 1) &
            cv::Rect({}, frame.size());
        if (box.empty())
            return 0.0f;
        cv::Mat hsv;
        cv::cvtColor(frame(box), hsv, cv::COLOR_BGR2HSV);
        int inside = 0, white = 0;
        for (int y = 0; y < hsv.rows; ++y)
            for (int x = 0; x < hsv.cols; ++x)
            {
                const float dx = float(x + box.x) - center.x, dy = float(y + box.y) - center.y;
                if (dx * dx + dy * dy > float(r * r))
                    continue;
                ++inside;
                const auto& p = hsv.at<cv::Vec3b>(y, x);
                if (p[1] <= 50 && p[2] >= 170)
                    ++white;
            }
        return inside ? float(white) / float(inside) : 0.0f;
    }

    // A ball's disk in the color of the dark: no white is left there.
    void paintOut(cv::Mat& frame, cv::Point2f center, float radius)
    {
        cv::circle(frame, center, cvRound(1.05f * radius), {}, cv::FILLED);
    }

    float speedOf(const Track& t)
    {
        const auto& s = t.samples;
        if (s.size() < 2)
            return 0.0f;
        const double dt = s.back().first - s[s.size() - 2].first;
        return dt > 0.0 ? float(cv::norm(s.back().second - s[s.size() - 2].second) / dt) : 0.0f;
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: track_export <recording.mp4> > tracks.csv\n";
        return 2;
    }
    std::setvbuf(stdout, nullptr, _IOFBF, 1 << 16);
    std::printf("kind,values...\n");

    TrajectoryPipeline pipeline;
    BallDetector detector;
    cv::Rect table;
    float radius = 0.0f;
    // Balls at rest, refreshed while nothing moves.
    std::vector<DetectedBall> resting;
    cv::Mat restingFrame, background;
    std::optional<cv::Point2f> restCue;
    // A cue ball seen once away from its rest spot: the first frame of a
    // stroke, or the ball put somewhere else. The next frame tells.
    std::optional<std::pair<double, cv::Point2f>> away;
    std::vector<float> radii;
    std::optional<float> power;
    double powerTime = -1.0;
    SpinIndicatorHistory dial;
    std::vector<Track> tracks;
    bool inShot = false;
    int shotId = 0;
    double launch = 0.0;
    std::optional<cv::Point2f> cueAtLaunch;
    cv::Mat previousFrame;
    double previousTime = -1.0;
    double restTime = 0.0;
    long long frameIndex = 0, quietFrames = 0;
    // PLATO_UNTIL stops after that many seconds, for a quick look.
    const char* untilText = std::getenv("PLATO_UNTIL");
    const double until = untilText ? std::atof(untilText) : 1e12;
    // PLATO_DUMP=<dir> with PLATO_DUMP_FROM/PLATO_DUMP_TO (seconds) writes
    // annotated frames of that span, for checking the tracking by eye.
    const char* dumpDir = std::getenv("PLATO_DUMP");
    const double dumpFrom = std::getenv("PLATO_DUMP_FROM") ? std::atof(std::getenv("PLATO_DUMP_FROM")) : 0.0;
    const double dumpTo = std::getenv("PLATO_DUMP_TO") ? std::atof(std::getenv("PLATO_DUMP_TO")) : -1.0;

    auto finishShot = [&](double now)
    {
        for (auto& t : tracks)
        {
            const auto last = t.samples.empty() ? t.rest : t.samples.back().second;
            std::printf("end,%d,%d,%s,%.6f,%.3f,%.3f\n", shotId, t.id, t.lost ? "lost" : "rest",
                t.samples.empty() ? now : t.samples.back().first, last.x, last.y);
        }
        tracks.clear();
        inShot = false;
        resting.clear();
        restCue.reset();
        away.reset();
    };

    const auto frames = decodeRecording(argv[1], [&](cv::Mat& frame, std::chrono::microseconds media)
    {
        const double now = media.count() / 1e6;
        if (now > until)
            return false;
        ++frameIndex;
        // Before the shot the live pipeline measures the table, the cue ball
        // (not the white tip of the stick) and the stick itself, and reports
        // when the cue ball starts to move.
        std::optional<cv::Point2f> cueNow;
        bool cueMoving = false;
        CueStickAxis stick;
        cv::Point2f aimStart;
        // While the cue ball sits white in its rest spot no shot can start;
        // two of three such frames need only the charge and the dial.
        if (!inShot && restCue && radius > 0.0f && !table.empty() && frameIndex % 3 != 0 &&
            whiteShare(frame, *restCue, radius) >= 0.8f)
        {
            ++quietFrames;
            if (const auto reading = TrajectoryPipeline::readShotPower(frame, table))
            {
                power = reading;
                powerTime = now;
            }
            dial.observe(readTableSpinIndicator(frame, table, now));
            return true;
        }
        if (!inShot)
        {
            cv::Mat copy = frame.clone();
            const auto stats = pipeline.process(copy, TrajectoryPipeline::Clock::now(), media);
            if (!stats.tableRect.empty())
                table = stats.tableRect;
            // One circle fit varies by several pixels; the ball size does not.
            if (stats.cueRadius > 0.0f && !stats.motion.moving)
            {
                radii.push_back(stats.cueRadius);
                if (radii.size() > 401)
                    radii.erase(radii.begin());
                auto sorted = radii;
                std::nth_element(sorted.begin(), sorted.begin() + sorted.size() / 2, sorted.end());
                radius = sorted[sorted.size() / 2];
            }
            cueNow = stats.measuredCue;
            cueMoving = stats.motion.moving;
            if (stats.aim.valid)
            {
                stick = stats.aim.stick;
                aimStart = stats.aim.start;
            }
        }
        if (table.empty() || radius <= 0.0f)
            return true;

        auto balls = detector.detect(frame, table);
        if (!inShot)
        {
            if (const auto reading = TrajectoryPipeline::readShotPower(frame, table))
            {
                power = reading;
                powerTime = now;
            }
            dial.observe(readTableSpinIndicator(frame, table, now));

            bool cueMoved = cueNow && restCue && cueMoving &&
                cv::norm(*cueNow - *restCue) > 0.5 * radius &&
                cv::norm(*cueNow - *restCue) < 6.0 * radius;
            // A hard hit can move the cue ball several radii before the
            // pipeline's motion tracker sees two moving frames: its rest
            // spot is empty and its white disk is somewhere it could reach.
            if (!cueMoved && restCue && whiteShare(frame, *restCue, radius) < 0.5f)
            {
                const float reach = 7.0f * float(table.height) * float(now - restTime) + 1.5f * radius;
                cv::Mat alone = frame.clone();
                for (const auto& b : resting)
                    if (!b.isCueBall)
                        paintOut(alone, b.center, radius);
                if (const auto white = detector.trackCue(alone, table, {*restCue, radius, 1.0f, true}, reach))
                    if (whiteShare(frame, white->center, radius) >= 0.8f && cv::norm(white->center - *restCue) > 0.5 * radius)
                    {
                        cueMoved = true;
                        cueNow = TrajectoryPrecision::trackedCueCenter(frame, *white, radius);
                    }
            }
            if (!cueMoved)
            {
                // The rest spot must hold the white ball, not the stick's tip.
                if (!cueNow || cueMoving || whiteShare(frame, *cueNow, radius) < 0.8f)
                    return true;
                // On a stroke's first frame the stick's tip can cover the rest
                // spot, and the ball in flight was taken for a ball at rest:
                // the track then began 50 px late (قيم-0049 at 6.91 s).
                if (restCue && cv::norm(*cueNow - *restCue) > 0.5 * radius &&
                    (!away || cv::norm(*cueNow - away->second) > 0.15 * radius))
                {
                    away = std::pair{now, *cueNow};
                    return true;
                }
                away.reset();
                // The still layout: the measured cue ball and every other
                // detection that is not the stick read as a ball.
                const auto bounds = ReboundCalibration::contactBounds(table).measured;
                std::erase_if(balls, [&](const DetectedBall& b)
                {
                    return b.isCueBall || cv::norm(b.center - *cueNow) < radius ||
                        (stick.valid && AimDetector::isStickArtifact(frame, stick, aimStart, b.center, radius, bounds));
                });
                balls.push_back({*cueNow, radius, 1.0f, true});
                resting = balls;
                restCue = cueNow;
                restTime = now;
                restingFrame = frame.clone();
                return true;
            }

            // Launch: start a track for every ball of the still layout.
            inShot = true;
            ++shotId;
            launch = now;
            cueAtLaunch = cueNow;
            // The stick lies behind the cue ball along the shot: a circle
            // found there at rest is its ferrule, not a ball.
            {
                const cv::Point2f d = (*cueNow - *restCue) * float(1.0 / cv::norm(*cueNow - *restCue));
                std::erase_if(resting, [&](const DetectedBall& b)
                {
                    if (b.isCueBall)
                        return false;
                    const cv::Point2f offset = b.center - *restCue;
                    const float behind = -offset.dot(d), across = std::abs(offset.x * d.y - offset.y * d.x);
                    return behind > 0.0f && behind < 4.0f * radius && across < 0.8f * radius;
                });
            }
            const bool freshPower = power && now - powerTime <= 1.0;
            const auto tip = dial.latest(now);
            std::printf("shot,%d,%.6f,%d,%d,%d,%d,%.3f,%.4f,%s,%s,%.3f\n", shotId, now,
                table.x, table.y, table.width, table.height, radius,
                freshPower ? *power : -1.0f,
                tip ? std::to_string(tip->tip.x).c_str() : "nan",
                tip ? std::to_string(tip->tip.y).c_str() : "nan",
                tip ? now - tip->timestamp : -1.0);
            // The felt and rails behind the balls: the still frame with each
            // ball painted out.
            cv::Mat ballMask = cv::Mat::zeros(restingFrame.size(), CV_8U);
            for (const auto& b : resting)
                cv::circle(ballMask, b.center, cvRound(1.25f * radius), 255, cv::FILLED);
            // Normalized averaging fills each disk from the felt around it.
            {
                cv::Mat keep, weights, sum;
                cv::bitwise_not(ballMask, keep);
                keep.convertTo(weights, CV_32F, 1.0 / 255.0);
                restingFrame.convertTo(sum, CV_32FC3);
                cv::Mat weights3;
                cv::merge(std::vector<cv::Mat>{weights, weights, weights}, weights3);
                sum = sum.mul(weights3);
                const int k = 2 * cvCeil(2.5f * radius) + 1;
                cv::Mat blurredSum, blurredWeights;
                cv::blur(sum, blurredSum, {k, k});
                cv::blur(weights3, blurredWeights, {k, k});
                cv::Mat filled = blurredSum / (blurredWeights + 1e-6);
                filled.convertTo(filled, CV_8UC3);
                background = restingFrame.clone();
                filled.copyTo(background, ballMask);
            }
            int id = 0;
            for (const auto& b : resting)
            {
                Track t;
                t.id = id++;
                t.cue = b.isCueBall;
                t.rest = b.center;
                t.color = meanColor(restingFrame, b.center, radius);
                t.lastSeen = now;
                std::printf("ball,%d,%d,%d,%.3f,%.3f,%.1f,%.1f,%.1f\n", shotId, t.id, t.cue ? 1 : 0,
                    t.rest.x, t.rest.y, t.color[0], t.color[1], t.color[2]);
                tracks.push_back(t);
            }
        }

        // Locate each ball. The game draws sharp balls, but a hard shot moves
        // the cue ball up to seven radii between frames, the stick follows
        // through behind it, and touching balls merge into one image change.
        // Candidates are the circle detections and the compact changes
        // against the felt (the still frame with the balls painted out); a
        // stick or a guide line is long, not compact. Each ball first looks
        // near where its motion puts it, then, if it is not there, anywhere
        // it could have reached at the fastest shot speed, for a candidate of
        // its own color. The cue ball is the one white disk on the table.
        // The capture repeats a frame when the game skips one; a repeat
        // carries no new position, only a later time stamp.
        const cv::Rect felt = table & cv::Rect({}, frame.size());
        const bool duplicate = launch != now && !previousFrame.empty() &&
            cv::norm(frame(felt), previousFrame(felt), cv::NORM_L1) < 0.5 * double(felt.area());
        previousFrame = frame.clone();
        if (duplicate)
            for (auto& t : tracks)
                if (!t.lost && !t.samples.empty() && t.lastSeen == previousTime)
                    t.lastSeen = now;
        previousTime = now;
        if (!duplicate) {
        const float tableHeight = float(table.height);
        const float fastest = 7.0f * tableHeight;
        const float cueWhiteShare = std::getenv("PLATO_WHITE") ? float(std::atof(std::getenv("PLATO_WHITE"))) : 0.8f;
        const float ballArea = float(CV_PI) * radius * radius;
        struct Candidate { cv::Point2f center; bool circle; };
        std::vector<Candidate> candidates;
        {
            const cv::Rect area = table & cv::Rect({}, frame.size());
            cv::Mat difference, channels[3], total, changed;
            cv::absdiff(frame(area), background(area), difference);
            cv::split(difference, channels);
            cv::add(channels[0], channels[1], total, cv::noArray(), CV_16U);
            cv::add(total, channels[2], total, cv::noArray(), CV_16U);
            changed = total > 60;
            cv::morphologyEx(changed, changed, cv::MORPH_OPEN, cv::getStructuringElement(cv::MORPH_ELLIPSE, {3, 3}));
            cv::Mat labels, stats, centroids;
            const int count = cv::connectedComponentsWithStats(changed, labels, stats, centroids, 8, CV_32S);
            for (int c = 1; c < count; ++c)
            {
                const float size = float(stats.at<int>(c, cv::CC_STAT_AREA));
                const int extent = (std::max)(stats.at<int>(c, cv::CC_STAT_WIDTH), stats.at<int>(c, cv::CC_STAT_HEIGHT));
                if (size < 0.35f * ballArea || size > 1.8f * ballArea || extent > 2.8f * radius)
                    continue;
                candidates.push_back({cv::Point2f(float(centroids.at<double>(c, 0)) + area.x,
                    float(centroids.at<double>(c, 1)) + area.y), false});
            }
        }
        for (const auto& b : balls)
            if (!b.isCueBall)
                candidates.push_back({b.center, true});

        struct Found { int track; cv::Point2f position; bool circle; float distance; };
        std::vector<cv::Point2f> claimed;
        std::vector<bool> seen(tracks.size(), false);
        auto isClaimed = [&](cv::Point2f p)
        {
            return std::any_of(claimed.begin(), claimed.end(), [&](cv::Point2f c) { return cv::norm(c - p) < radius; });
        };
        auto record = [&](int ti, cv::Point2f position, bool circle)
        {
            auto& t = tracks[ti];
            seen[ti] = true;
            claimed.push_back(position);
            const auto previous = t.samples.empty() ? t.rest : t.samples.back().second;
            if (cv::norm(position - previous) > 0.15 * radius)
                t.stillSince = -1.0;
            else if (t.stillSince < 0.0)
                t.stillSince = now;
            t.samples.emplace_back(now, position);
            t.lastSeen = now;
            std::printf("pos,%d,%d,%.6f,%.3f,%.3f,%c\n", shotId, t.id, now, position.x, position.y, circle ? 'h' : 'b');
        };
        // The launch frame: the measured cue ball, after the frame before it
        // when that already saw the ball away from its rest spot.
        if (launch == now)
            for (int ti = 0; ti < int(tracks.size()); ++ti)
                if (tracks[ti].cue && cueAtLaunch)
                {
                    if (away && now - away->first < 0.1 && cv::norm(*cueAtLaunch - away->second) > 0.5 * radius)
                    {
                        tracks[ti].samples.push_back(*away);
                        std::printf("pos,%d,%d,%.6f,%.3f,%.3f,h\n", shotId, tracks[ti].id, away->first, away->second.x, away->second.y);
                    }
                    record(ti, *cueAtLaunch, true);
                }

        // A striped ball at rest with its white side up is as white as the cue
        // ball, and the search for the one white disk stopped on it: from the
        // frame the search reached it the cue ball was lost (14 strokes of
        // قيم-0048 and قيم-0049). Balls still at rest are painted out of it.
        cv::Mat cueFrame = frame.clone();
        for (const auto& t : tracks)
            if (!t.cue && (t.samples.empty() || cv::norm(t.samples.back().second - t.rest) < 0.3 * radius))
                paintOut(cueFrame, t.rest, radius);
        const auto cueSeen = [&]
        {
            for (std::size_t ti = 0; ti < tracks.size(); ++ti)
                if (tracks[ti].cue)
                    return bool(seen[ti]);
            return false;
        };

        // The cue ball first, near and then wide: nothing else may claim it.
        const auto near = [&](const Track& t, bool wide)
        {
            // Near: where the motion puts it, allowing a full stop or
            // reversal. Wide: anywhere the fastest shot could take it.
            const double since = now - (t.samples.empty() ? launch : t.samples.back().first);
            return std::pair{wide ? (t.samples.empty() ? t.rest : t.samples.back().second) : predict(t, now),
                wide ? 1.5f * radius + fastest * float(since) : 1.5f * radius + speedOf(t) * float(since)};
        };
        for (const bool wide : {false, true})
            for (int ti = 0; ti < int(tracks.size()); ++ti)
            {
                const auto& t = tracks[ti];
                if (!t.cue || t.lost || seen[ti])
                    continue;
                const auto [center, gate] = near(t, wide);
                if (const auto white = detector.trackCue(cueFrame, table, {center, radius, 1.0f, true}, gate))
                    if (whiteShare(frame, white->center, radius) >= cueWhiteShare)
                        // The rest position is the outline center (the
                        // pipeline's measured cue); so is every sample.
                        record(ti, TrajectoryPrecision::trackedCueCenter(frame, *white, radius), false);
            }
        for (const bool wide : {false, true})
        {
            std::vector<Found> found;
            for (int ti = 0; ti < int(tracks.size()); ++ti)
            {
                const auto& t = tracks[ti];
                if (t.cue || t.lost || seen[ti])
                    continue;
                const auto [center, gate] = near(t, wide);
                std::optional<Found> best;
                for (const auto& c : candidates)
                {
                    const float d = float(cv::norm(c.center - center));
                    if (d > gate || isClaimed(c.center))
                        continue;
                    // A white candidate is the cue ball, its stick's ferrule or
                    // a striped ball's white side: the last only where the
                    // cue ball was found elsewhere, or where the ball lay white.
                    const auto color = meanColor(frame, c.center, radius);
                    if ((isWhite(color) && !cueSeen() && !(isWhite(t.color) && cv::norm(c.center - t.rest) < 0.3 * radius)) ||
                        (wide && colorDistance(color, t.color) > 45.0f))
                        continue;
                    // A circle is the precise center; prefer it over a
                    // change blob at about the same place.
                    const float score = d - (c.circle ? 0.5f * radius : 0.0f);
                    if (!best || score < best->distance)
                        best = Found{ti, c.center, c.circle, score};
                }
                if (best)
                    found.push_back(*best);
            }
            // One candidate per ball: the closest claims it.
            std::sort(found.begin(), found.end(), [](const Found& a, const Found& b) { return a.distance < b.distance; });
            for (const auto& f : found)
                if (!seen[f.track] && !isClaimed(f.position))
                    record(f.track, f.position, f.circle);
        }

        }

        if (dumpDir && now >= dumpFrom && now <= dumpTo)
        {
            cv::Mat view = frame.clone();
            for (const auto& b : balls)
                cv::circle(view, b.center, cvRound(radius), b.isCueBall ? cv::Scalar(255, 0, 255) : cv::Scalar(255, 255, 0), 1);
            for (const auto& t : tracks)
            {
                cv::circle(view, predict(t, now), 3, {0, 255, 255}, cv::FILLED);
                for (std::size_t k = 1; k < t.samples.size(); ++k)
                    cv::line(view, t.samples[k - 1].second, t.samples[k].second, t.cue ? cv::Scalar(255, 255, 255) : cv::Scalar(0, 0, 255), 1, cv::LINE_AA);
                if (!t.samples.empty() && t.samples.back().first == now)
                    cv::circle(view, t.samples.back().second, cvRound(radius), {0, 255, 0}, 2);
                cv::putText(view, std::to_string(t.id), t.rest, cv::FONT_HERSHEY_SIMPLEX, 0.5, {0, 0, 255}, 1);
            }
            if (cueNow)
                cv::drawMarker(view, *cueNow, {255, 0, 0}, cv::MARKER_CROSS, 20, 2);
            char name[512];
            std::snprintf(name, sizeof(name), "%s/f_%09.3f%s.png", dumpDir, now, inShot ? "_shot" : "");
            cv::imwrite(name, view);
            if (inShot && launch == now)
            {
                std::snprintf(name, sizeof(name), "%s/bg_%09.3f.png", dumpDir, now);
                cv::imwrite(name, background);
            }
        }

        bool allStill = true;
        for (auto& t : tracks)
        {
            if (t.lost)
                continue;
            if (now - t.lastSeen > 0.5)
            {
                t.lost = true; // Pocketed, or hidden by the cue.
                continue;
            }
            if (t.stillSince < 0.0 || now - t.stillSince < 0.5)
                allStill = false;
        }
        if (allStill || now - launch > 15.0)
            finishShot(now);
        return true;
    });
    if (inShot)
        finishShot(0.0);
    std::fprintf(stderr, "%lld frames (%lld quiet), %d shots\n", frames, quietFrames, shotId);
    return frames < 0 ? 1 : 0;
}
