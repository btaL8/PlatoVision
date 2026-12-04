// Time each TrajectoryPipeline stage on a recorded video.
//
//   pipeline_benchmark <video> [max_frames] [--no-media-time] [--serial-aim]
//                      [--from <seconds>] [--csv <per_frame.csv>]
//
// --from starts at that video time; --csv writes each frame's stage times.
//
// Frames are processed as fast as possible with the video timestamps as
// media time, as in the timed scrcpy preview. Decoding is timed separately.
// The digest covers every drawn frame and the per-frame results, so two runs
// with equal digests produced identical previews.

#include "TrajectoryPipeline.h"

#include <opencv2/videoio.hpp>

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstring>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    double percentile(std::vector<double> values, double fraction)
    {
        if (values.empty())
            return 0.0;
        const auto index = static_cast<std::size_t>(fraction * (values.size() - 1));
        std::nth_element(values.begin(), values.begin() + index, values.end());
        return values[index];
    }

    // FNV-1a over raw bytes.
    void digest(std::uint64_t& hash, const void* data, std::size_t size)
    {
        const auto* bytes = static_cast<const unsigned char*>(data);
        for (std::size_t i = 0; i < size; ++i)
        {
            hash ^= bytes[i];
            hash *= 1099511628211ull;
        }
    }
}

int main(int argc, char** argv)
{
    if (argc < 2)
    {
        std::cerr << "usage: pipeline_benchmark <video> [max_frames] [--no-media-time] [--serial-aim]\n";
        return 2;
    }
    int maxFrames = 1 << 30;
    bool mediaTime = true, parallelAim = true;
    double from = 0.0;
    std::ofstream perFrame;
    for (int i = 2; i < argc; ++i)
    {
        if (std::strcmp(argv[i], "--no-media-time") == 0)
            mediaTime = false;
        else if (std::strcmp(argv[i], "--serial-aim") == 0)
            parallelAim = false;
        else if (std::strcmp(argv[i], "--from") == 0 && i + 1 < argc)
            from = std::stod(argv[++i]);
        else if (std::strcmp(argv[i], "--csv") == 0 && i + 1 < argc)
            perFrame.open(argv[++i]);
        else
            maxFrames = std::stoi(argv[i]);
    }

    cv::VideoCapture video(argv[1]);
    if (!video.isOpened())
    {
        std::cerr << "cannot open " << argv[1] << '\n';
        return 1;
    }
    if (from > 0.0)
        video.set(cv::CAP_PROP_POS_MSEC, from * 1000.0);
    if (perFrame)
    {
        perFrame << "media_s,total_ms";
        for (std::size_t i = 0; i < static_cast<std::size_t>(PipelineStage::Count); ++i)
            perFrame << ',' << PipelineTimings::name(static_cast<PipelineStage>(i));
        perFrame << ",ball_count,aim_valid,prediction_valid,local_track,table_x,table_y,table_w,table_h,pockets\n";
    }

    constexpr auto stageCount = static_cast<std::size_t>(PipelineStage::Count);
    std::vector<std::vector<double>> stages(stageCount);
    std::vector<double> totals, decodes;
    int frames = 0, tracked = 0, predicted = 0, noTable = 0, reused = 0;
    std::uint64_t hash = 1469598103934665603ull;
    TrajectoryPipeline pipeline;
    pipeline.setParallelAim(parallelAim);
    cv::Mat frame;
    cv::Size size;
    for (; frames < maxFrames; ++frames)
    {
        const auto start = std::chrono::steady_clock::now();
        if (!video.read(frame) || frame.empty())
            break;
        const auto decoded = std::chrono::steady_clock::now();
        decodes.push_back(std::chrono::duration<double, std::micro>(decoded - start).count());
        size = frame.size();
        std::optional<std::chrono::microseconds> time;
        if (mediaTime)
            time = std::chrono::microseconds(static_cast<long long>(video.get(cv::CAP_PROP_POS_MSEC) * 1000.0));
        const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), time);
        totals.push_back(std::chrono::duration<double, std::micro>(
            std::chrono::steady_clock::now() - decoded).count());
        for (std::size_t i = 0; i < stageCount; ++i)
            stages[i].push_back(stats.timings.microseconds[i]);
        if (perFrame)
        {
            perFrame << video.get(cv::CAP_PROP_POS_MSEC) / 1000.0 << ',' << totals.back() / 1000.0;
            for (std::size_t i = 0; i < stageCount; ++i)
                perFrame << ',' << stats.timings.microseconds[i] / 1000.0;
            perFrame << ',' << stats.ballCount << ',' << stats.aimValid << ',' << stats.predictionValid
                << ',' << stats.localCueTrack << ',' << stats.tableRect.x << ',' << stats.tableRect.y
                << ',' << stats.tableRect.width << ',' << stats.tableRect.height << ',' << stats.pocketCount << '\n';
        }
        tracked += stats.localCueTrack;
        predicted += stats.predictionValid;
        noTable += stats.tableRect.empty();
        reused += stats.aimReused;
        for (int row = 0; row < frame.rows; ++row)
            digest(hash, frame.ptr(row), frame.cols * frame.elemSize());
        const float summary[] = {float(stats.ballCount), float(stats.aimValid), stats.aimConfidence,
            float(stats.predictionValid), stats.shotPower.value_or(-1.0f), stats.previewSideSpin};
        digest(hash, summary, sizeof(summary));
    }
    if (!frames)
    {
        std::cerr << "no frames decoded\n";
        return 1;
    }

    double sum = 0.0;
    for (const double t : totals)
        sum += t;
    std::cout << std::fixed << std::setprecision(1)
        << "frames " << frames << " (" << size.width << "x" << size.height << "), local track " << tracked
        << ", prediction " << predicted << ", no table " << noTable << ", parallel aim used " << reused
        << "\ndigest " << std::hex << hash << std::dec << "\n"
        << "pipeline mean " << sum / frames / 1000.0 << " ms, p95 " << percentile(totals, 0.95) / 1000.0
        << " ms, max " << *std::max_element(totals.begin(), totals.end()) / 1000.0 << " ms ("
        << 1e6 * frames / sum << " fps); decode median " << percentile(decodes, 0.5) / 1000.0 << " ms\n\n"
        << std::left << std::setw(12) << "stage" << std::right << std::setw(12) << "mean_ms"
        << std::setw(12) << "p95_ms" << std::setw(12) << "max_ms" << std::setw(10) << "share\n";
    for (std::size_t i = 0; i < stageCount; ++i)
    {
        double stageSum = 0.0;
        for (const double t : stages[i])
            stageSum += t;
        std::cout << std::left << std::setw(12) << PipelineTimings::name(static_cast<PipelineStage>(i))
            << std::right << std::setw(12) << stageSum / frames / 1000.0
            << std::setw(12) << percentile(stages[i], 0.95) / 1000.0
            << std::setw(12) << *std::max_element(stages[i].begin(), stages[i].end()) / 1000.0
            << std::setw(9) << 100.0 * stageSum / sum << "%\n";
    }
    return 0;
}
