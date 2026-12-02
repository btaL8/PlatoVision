// Save the drawn preview at chosen times of a recorded game.
//
//   overlay_snapshot <video> <output-prefix> <seconds>...
//
// Each snapshot runs the pipeline on the half second of frames before the
// requested time, so the aim stabilization sees the same history as live,
// and writes <output-prefix>_<seconds>.png. Use it to compare overlay styles.

#include "TrajectoryPipeline.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/videoio.hpp>

#include <chrono>
#include <cstdlib>
#include <iostream>
#include <string>

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::cerr << "usage: overlay_snapshot <video> <output-prefix> <seconds>...\n";
        return 2;
    }

    for (int i = 3; i < argc; ++i)
    {
        const double seconds = std::atof(argv[i]);
        cv::VideoCapture video(argv[1]);
        if (!video.isOpened())
        {
            std::cerr << "cannot open " << argv[1] << '\n';
            return 1;
        }
        video.set(cv::CAP_PROP_POS_MSEC, (std::max)(0.0, seconds - 0.5) * 1000.0);

        TrajectoryPipeline pipeline;
        cv::Mat frame, drawn;
        LiveAnalysisStats last;
        while (video.read(frame))
        {
            const double now = video.get(cv::CAP_PROP_POS_MSEC) / 1000.0;
            const auto media = std::chrono::microseconds(static_cast<long long>(now * 1e6));
            last = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);
            drawn = frame;
            if (now >= seconds)
                break;
        }
        if (drawn.empty())
        {
            std::cerr << "no frame at " << seconds << " s\n";
            continue;
        }

        const std::string path = std::string(argv[2]) + "_" + argv[i] + ".png";
        cv::imwrite(path, drawn);
        const auto ends = [](const std::vector<TrajectorySegment>& legs)
        { return legs.empty() ? "-" : legs.back().endType == CollisionType::Pocket ? "pocket" : "other"; };
        std::cout << path << " prediction " << (last.predictionValid ? "drawn" : "none")
                  << " target " << ends(last.prediction.objectPath)
                  << " cue " << ends(last.prediction.cuePath) << '\n';
    }
    return 0;
}
