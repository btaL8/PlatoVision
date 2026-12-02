// Measure how steady and how consistent the aim reading is on a recorded game.
//
//   aim_check <recording.mp4> > aim.csv
//
// For every frame with a still cue ball and a detected guide, writes the
// guide direction and length and the cue stick axis measured from the same
// frame. While the player holds the aim still, frame-to-frame changes in a
// direction are measurement noise; tools/tests/aim_check_report.py
// summarizes them by guide length, and the stick-guide difference on long
// guides shows whether the stick lies on the shot line.

#include "AimDetector.h"
#include "BallDetector.h"
#include "ReboundCalibration.h"
#include "TrajectoryPipeline.h"
#include "VideoReplay.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <string>
#include <iostream>

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: aim_check <recording.mp4> > aim.csv\n";
        return 2;
    }
    std::printf("time_s,cue_x,cue_y,radius,guide_deg,guide_length_r,used_deg,"
                "stick_valid,stick_deg,stick_span_r,stick_residual_r,stick_center_offset_r,"
                "stick_near_r,stick_far_r,balls_on_stick,on_stick_behind_r,stick_artifacts\n");
    TrajectoryPipeline pipeline;
    BallDetector balls;
    const char* debugDir = std::getenv("PLATO_DEBUG_DIR");
    int saved = 0;
    const auto frames = decodeRecording(argv[1], [&](cv::Mat& frame, std::chrono::microseconds media)
    {
        const cv::Mat raw = frame.clone();
        const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);
        const auto& aim = stats.aim;
        if (!aim.valid || stats.motion.moving || !stats.measuredCue || stats.cueRadius <= 0.0f)
            return true;
        const float r = stats.cueRadius;
        const auto guide = aim.end - aim.start;
        const double guideLength = cv::norm(guide);
        const auto stick = AimDetector::measureCueStick(raw, aim.start, r, aim.direction);
        auto degrees = [](cv::Point2f v) { return std::atan2(v.y, v.x) * 180.0 / CV_PI; };
        // Detected balls lying on the measured stick, where the stick was
        // read edge to edge over felt: likely the stick itself read as a ball.
        int onStick = 0, artifacts = 0;
        double nearestBehind = 0.0;
        if (stick.valid)
        {
            for (const auto& ball : balls.detect(raw, stats.tableRect))
            {
                if (ball.isCueBall || !stick.covers(aim.start, ball.center, r, r))
                    continue;
                const double behind = (aim.start - ball.center).dot(stick.direction) / r;
                if (!onStick++ || behind < nearestBehind)
                    nearestBehind = behind;
                const bool artifact = AimDetector::isStickArtifact(raw, stick, aim.start, ball.center, r,
                    ReboundCalibration::contactBounds(stats.tableRect).measured);
                artifacts += artifact;
                // Save the ones kept as real balls, for review.
                if (debugDir && !artifact && saved < 60)
                {
                    cv::Mat view = raw.clone();
                    cv::circle(view, ball.center, cvRound(ball.radius), {255, 0, 255}, 2);
                    cv::line(view, aim.start - stick.direction * stick.nearest,
                        aim.start - stick.direction * stick.farthest, {0, 255, 255}, 1);
                    char name[64];
                    std::snprintf(name, sizeof(name), "/on_stick_%.2f.png", media.count() / 1e6);
                    cv::imwrite(std::string(debugDir) + name, view);
                    ++saved;
                }
            }
        }
        std::printf("%.4f,%.2f,%.2f,%.2f,%.4f,%.2f,%.4f,%d,%.4f,%.2f,%.3f,%.3f,%.2f,%.2f,%d,%.2f,%d\n",
            media.count() / 1e6, aim.start.x, aim.start.y, r,
            degrees(guide), guideLength / r, degrees(aim.direction), stick.valid ? 1 : 0,
            stick.samples ? degrees(stick.direction) : 0.0, stick.span / r,
            stick.residual / r, stick.centerOffset / r, stick.nearest / r, stick.farthest / r,
            onStick, nearestBehind, artifacts);
        return true;
    });
    return frames < 0 ? 1 : 0;
}
