// Record, frame by frame, the aim and the lines the live preview draws on a
// recorded game, to measure how steady, how lasting and how accurate the
// drawn guide is.
//
//   aim_trace <recording.mp4> [from_s to_s] [--windows file] [--snap prefix t1,t2,...] > trace.csv
//
// --windows: only frames inside the "from,to" second ranges listed one per
// line are analyzed (the rest are decoded and skipped). --snap: the frame
// nearest each listed time is saved raw and with the drawn preview, as
// <prefix>_<t>_raw.png and <prefix>_<t>.png.
//
// One row per frame with a table: whose turn the player bar shows, the cue
// ball (found, held under the ghost ring, moving), the aim as detected on
// that frame (valid, held from an earlier frame, steadied by the stick,
// guide length) and as drawn (the first cue segment and the struck ball's
// path). The pipeline runs as in the live preview without a calibrator: the
// spin is read from the dial on the frame.

#include "TrajectoryPipeline.h"
#include "VideoReplay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

#include <opencv2/imgcodecs.hpp>

namespace
{
int typeCode(CollisionType type) { return static_cast<int>(type); }

double degrees(cv::Point2f v) { return std::atan2(v.y, v.x) * 180.0 / CV_PI; }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: aim_trace <recording.mp4> [from_s to_s] [--windows file] [--snap prefix t1,t2,...]\n";
        return 2;
    }
    double from = 0.0, to = 1e18;
    std::vector<std::pair<double, double>> windows;
    std::string snapPrefix;
    std::vector<double> snaps;
    for (int i = 2; i < argc; ++i)
    {
        const std::string option = argv[i];
        if (option == "--windows" && i + 1 < argc)
        {
            std::ifstream in(argv[++i]);
            std::string line;
            while (std::getline(in, line))
            {
                std::replace(line.begin(), line.end(), ',', ' ');
                std::istringstream fields(line);
                double a = 0.0, b = 0.0;
                if (fields >> a >> b)
                    windows.emplace_back(a, b);
            }
        }
        else if (option == "--snap" && i + 2 < argc)
        {
            snapPrefix = argv[++i];
            std::string list = argv[++i];
            std::replace(list.begin(), list.end(), ',', ' ');
            std::istringstream fields(list);
            double t = 0.0;
            while (fields >> t)
                snaps.push_back(t);
        }
        else if (i + 1 < argc && option.find_first_not_of("0123456789.") == std::string::npos)
        {
            from = std::atof(argv[i]);
            to = std::atof(argv[++i]);
        }
        else
        {
            std::cerr << "unknown option " << option << "\n";
            return 2;
        }
    }
    double lastEnd = from;
    for (const auto& w : windows)
        lastEnd = (std::max)(lastEnd, w.second);
    if (!windows.empty())
        to = (std::min)(to, lastEnd);
    for (double t : snaps)
        to = (std::max)(to == 1e18 ? 0.0 : to, t + 0.1);
    std::printf("time_s,turn,cue_found,cue_held,cue_x,cue_y,moving,radius,"
                "aim_valid,aim_held,aim_steady,stick,stick_span_r,guide_r,detected_deg,"
                "drawn,drawn_deg,cue_end_x,cue_end_y,cue_end_type,cue_segments,"
                "ghost,ghost_x,ghost_y,object_segments,object_deg,object_end_x,object_end_y,object_end_type,"
                "power,side_spin,vertical_spin,analysis_ms\n");
    TrajectoryPipeline pipeline;
    const auto frames = decodeRecording(argv[1], [&](cv::Mat& frame, std::chrono::microseconds media)
    {
        const double t = media.count() / 1e6;
        if (t < from)
            return true;
        if (t > to)
            return false;
        bool inside = windows.empty();
        for (const auto& w : windows)
            inside = inside || (t >= w.first && t <= w.second);
        std::vector<double> due;
        for (double s : snaps)
            if (std::abs(s - t) <= 0.0085)
                due.push_back(s);
        if (!inside && due.empty())
            return true;
        const cv::Mat raw = due.empty() ? cv::Mat() : frame.clone();
        const auto start = TrajectoryPipeline::Clock::now();
        const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);
        const double ms = std::chrono::duration<double, std::milli>(TrajectoryPipeline::Clock::now() - start).count();
        for (double s : due)
        {
            char name[64];
            std::snprintf(name, sizeof(name), "_%.3f", s);
            cv::imwrite(snapPrefix + name + "_raw.png", raw);
            cv::imwrite(snapPrefix + name + ".png", frame);
        }
        if (stats.tableRect.empty())
            return true;
        const auto& aim = stats.aim;
        const auto& p = stats.prediction;
        const float r = stats.cueRadius > 0.0f ? stats.cueRadius : 1.0f;
        const cv::Point2f cue = stats.measuredCue.value_or(cv::Point2f(NAN, NAN));
        const bool drawn = stats.predictionValid && !p.cuePath.empty();
        const auto& first = drawn ? p.cuePath.front() : TrajectorySegment{};
        const bool object = drawn && !p.objectPath.empty();
        const auto& objectFirst = object ? p.objectPath.front() : TrajectorySegment{};
        const auto& objectLast = object ? p.objectPath.back() : TrajectorySegment{};
        std::printf("%.4f,%d,%d,%d,%.3f,%.3f,%d,%.2f,%d,%d,%d,%d,%.2f,%.2f,%.4f,"
                    "%d,%.4f,%.3f,%.3f,%d,%zu,%d,%.3f,%.3f,%zu,%.4f,%.3f,%.3f,%d,%s,%.4f,%.4f,%.2f\n",
            t, static_cast<int>(stats.turn), stats.cueFound ? 1 : 0, stats.cueHeld ? 1 : 0, cue.x, cue.y,
            stats.motion.moving ? 1 : 0, stats.cueRadius,
            aim.valid ? 1 : 0, stats.aimHeld ? 1 : 0, stats.aimSteady ? 1 : 0, aim.stick.valid ? 1 : 0,
            aim.stick.valid ? aim.stick.span / r : 0.0f, aim.valid ? cv::norm(aim.end - aim.start) / r : 0.0,
            aim.valid ? degrees(aim.direction) : 0.0,
            drawn ? 1 : 0, drawn ? degrees(first.end - first.start) : 0.0, first.end.x, first.end.y,
            typeCode(first.endType), drawn ? p.cuePath.size() : std::size_t{0},
            p.ghostBallValid ? 1 : 0, p.ghostBall.x, p.ghostBall.y,
            object ? p.objectPath.size() : std::size_t{0}, object ? degrees(objectFirst.end - objectFirst.start) : 0.0,
            objectLast.end.x, objectLast.end.y, typeCode(objectLast.endType),
            stats.shotPower ? std::to_string(*stats.shotPower).c_str() : "",
            stats.previewSideSpin, stats.previewVerticalSpin, ms);
        return true;
    });
    return frames < 0 ? 1 : 0;
}
