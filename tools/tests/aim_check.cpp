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
#include "TrajectoryPipeline.h"
#include "VideoReplay.h"

#include <cmath>
#include <cstdio>
#include <iostream>

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: aim_check <recording.mp4> > aim.csv\n";
        return 2;
    }
    std::printf("time_s,cue_x,cue_y,radius,guide_deg,guide_length_r,used_deg,"
                "stick_valid,stick_deg,stick_span_r,stick_residual_r,stick_center_offset_r\n");
    TrajectoryPipeline pipeline;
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
        std::printf("%.4f,%.2f,%.2f,%.2f,%.4f,%.2f,%.4f,%d,%.4f,%.2f,%.3f,%.3f\n",
            media.count() / 1e6, aim.start.x, aim.start.y, r,
            degrees(guide), guideLength / r, degrees(aim.direction), stick.valid ? 1 : 0,
            stick.samples ? degrees(stick.direction) : 0.0, stick.span / r,
            stick.residual / r, stick.centerOffset / r);
        return true;
    });
    return frames < 0 ? 1 : 0;
}
