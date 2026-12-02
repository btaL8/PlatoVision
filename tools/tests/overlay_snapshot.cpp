// Save the drawn preview at chosen times of a recorded game.
//
//   overlay_snapshot <recording.mp4> <output-prefix> <seconds>... [--raw] [--legs]
//   overlay_snapshot <recording.mp4> <output-prefix> --every <start> <end> <step> [--raw] [--legs]
//
// The recording is decoded once with its exact capture timestamps. Before each
// snapshot the pipeline runs on the half second of frames leading up to it,
// so the aim stabilization sees the same history as live, and the frame is
// written to <output-prefix>_<seconds>.png. --raw also writes the frame
// without the overlay to <output-prefix>_<seconds>_raw.png. --legs prints the
// predicted path coordinates.

#include "TrajectoryPipeline.h"
#include "VideoReplay.h"

#include <opencv2/imgcodecs.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    const char* ending(const std::vector<TrajectorySegment>& legs)
    {
        if (legs.empty())
            return "-";
        switch (legs.back().endType)
        {
        case CollisionType::Pocket: return "pocket";
        case CollisionType::Ball: return "ball";
        case CollisionType::Cushion: return "cushion";
        case CollisionType::Rest: return "rest";
        default: return "open";
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::cerr << "usage: overlay_snapshot <recording.mp4> <output-prefix> <seconds>... [--raw]\n"
                     "       overlay_snapshot <recording.mp4> <output-prefix> --every <start> <end> <step> [--raw]\n";
        return 2;
    }

    bool raw = false, legs = false;
    std::vector<double> times;
    for (int i = 3; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--raw") == 0)
            raw = true;
        else if (std::strcmp(argv[i], "--legs") == 0)
            legs = true;
        else if (std::strcmp(argv[i], "--every") == 0 && i + 3 < argc)
        {
            const double start = std::atof(argv[i + 1]), end = std::atof(argv[i + 2]);
            const double step = std::atof(argv[i + 3]);
            for (double t = start; step > 0.0 && t <= end + 1e-9; t += step)
                times.push_back(t);
            i += 3;
        }
        else
            times.push_back(std::atof(argv[i]));
    }
    std::sort(times.begin(), times.end());
    if (times.empty())
        return 2;

    TrajectoryPipeline pipeline;
    std::size_t next = 0;
    double lastProcessed = -1.0;
    const auto frames = decodeRecording(argv[1], [&](cv::Mat& frame, std::chrono::microseconds media)
    {
        const double now = media.count() / 1e6;
        if (now < times[next] - 0.5)
            return true;
        // A gap longer than the warm-up starts the history again.
        if (lastProcessed >= 0.0 && now - lastProcessed > 0.6)
            pipeline = TrajectoryPipeline();
        lastProcessed = now;
        const cv::Mat original = raw ? frame.clone() : cv::Mat();
        const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);
        while (next < times.size() && now >= times[next])
        {
            char stamp[32];
            std::snprintf(stamp, sizeof(stamp), "%.2f", times[next]);
            const std::string path = std::string(argv[2]) + "_" + stamp;
            cv::imwrite(path + ".png", frame);
            if (raw)
                cv::imwrite(path + "_raw.png", original);
            std::printf("%s.png frame %.3f s prediction %s target %s cue %s aim %.2f\n", path.c_str(), now,
                stats.predictionValid ? "drawn" : "none", ending(stats.prediction.objectPath),
                ending(stats.prediction.cuePath), stats.aimConfidence);
            if (legs)
            {
                for (const auto* path : {&stats.prediction.cuePath, &stats.prediction.objectPath})
                {
                    std::printf("  %s:", path == &stats.prediction.cuePath ? "cue" : "target");
                    for (const auto& leg : *path)
                        std::printf(" (%.1f,%.1f)->(%.1f,%.1f)", leg.start.x, leg.start.y, leg.end.x, leg.end.y);
                    std::printf("\n");
                }
            }
            ++next;
        }
        return next < times.size();
    });
    return frames < 0 ? 1 : 0;
}
