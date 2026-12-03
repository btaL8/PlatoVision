// Put what the preview predicted next to what really happened, as images.
//
//   shot_review <recording.mp4> <output-directory> <launch seconds>...
//
// For each launch time (the moment the cue ball leaves rest, e.g. from the
// shot rows of track_export) the recording runs through the live analysis
// for the 3 s before it. The last frame with a drawn prediction is kept as
// the left image. The right image is a stroboscopic picture of the 8 s after
// the launch: every second frame, pixels that differ from the last frame
// before the launch are copied over that frame, so each moving ball leaves
// its real path as a string of copies. The strobe is split in two pictures,
// the first second and the rest, so the order of events can be read. The predicted legs are drawn over it
// thinly (cue path white, object path amber), so a wrong rebound, a wrong
// stop or a wrong object-ball direction shows as a string of balls away from
// the lines. Both are cropped to the table and written to
// <output-directory>/shot_<launch>.jpg; a line per shot goes to stdout.

#include "TrajectoryPipeline.h"
#include "VideoReplay.h"

#include <opencv2/imgcodecs.hpp>
#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <string>
#include <vector>

namespace
{
    constexpr double historySeconds = 3.0;
    constexpr double trailSeconds = 8.0;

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

    void drawLegs(cv::Mat& image, const std::vector<TrajectorySegment>& legs, cv::Scalar color)
    {
        for (const auto& leg : legs)
            cv::line(image, leg.start, leg.end, color, 2, cv::LINE_AA);
    }

    struct Review
    {
        double launch = 0.0;
        cv::Mat predicted;     // the drawn overlay
        cv::Mat before;        // the last raw frame before the launch
        cv::Mat trail;         // the first second after the launch
        cv::Mat late;          // the rest
        LiveAnalysisStats stats;
        double predictedAt = -1.0;
        int trailFrames = 0;
    };

    void finish(Review& r, const std::filesystem::path& out)
    {
        char stamp[32];
        std::snprintf(stamp, sizeof(stamp), "%.2f", r.launch);
        if (r.predicted.empty() || r.trail.empty() || r.late.empty())
        {
            std::printf("%s prediction none\n", stamp);
            return;
        }
        for (cv::Mat* m : {&r.trail, &r.late})
        {
            drawLegs(*m, r.stats.prediction.cuePath, {240, 246, 248});
            drawLegs(*m, r.stats.prediction.objectPath, {40, 200, 255});
        }
        cv::Rect crop = r.stats.tableRect;
        const int margin = std::max(10, crop.width / 30);
        crop = cv::Rect(crop.x - margin, crop.y - margin, crop.width + 2 * margin, crop.height + 2 * margin)
            & cv::Rect(0, 0, r.trail.cols, r.trail.rows);
        if (crop.area() == 0)
            crop = cv::Rect(0, 0, r.trail.cols, r.trail.rows);
        cv::Mat view;
        cv::hconcat(std::vector<cv::Mat>{r.predicted(crop), r.trail(crop), r.late(crop)}, view);
        const double scale = 900.0 / view.rows;
        cv::resize(view, view, {}, scale, scale, cv::INTER_AREA);
        char label[160];
        std::snprintf(label, sizeof(label), "launch %.2f  prediction at %.2f  aim %.2f  power %s", r.launch,
            r.predictedAt, r.stats.aimConfidence,
            r.stats.shotPower ? std::to_string(*r.stats.shotPower).substr(0, 4).c_str() : "?");
        cv::putText(view, label, {8, 22}, cv::FONT_HERSHEY_SIMPLEX, 0.55, {0, 0, 0}, 4, cv::LINE_AA);
        cv::putText(view, label, {8, 22}, cv::FONT_HERSHEY_SIMPLEX, 0.55, {255, 255, 255}, 1, cv::LINE_AA);
        cv::imwrite((out / ("shot_" + std::string(stamp) + ".jpg")).string(), view, {cv::IMWRITE_JPEG_QUALITY, 90});
        std::printf("%s prediction at %.3f aim %.2f target %s cue %s trail %d\n", stamp, r.predictedAt,
            r.stats.aimConfidence, ending(r.stats.prediction.objectPath), ending(r.stats.prediction.cuePath),
            r.trailFrames);
    }
}

int main(int argc, char** argv)
{
    if (argc < 4)
    {
        std::cerr << "usage: shot_review <recording.mp4> <output-directory> <launch seconds>...\n";
        return 2;
    }
    const std::filesystem::path out = argv[2];
    std::filesystem::create_directories(out);
    std::vector<double> launches;
    for (int i = 3; i < argc; ++i)
        launches.push_back(std::atof(argv[i]));
    std::sort(launches.begin(), launches.end());

    TrajectoryPipeline pipeline;
    std::size_t next = 0;
    double lastProcessed = -1.0;
    Review review;
    review.launch = launches[0];
    int frameIndex = 0;
    cv::Mat diff, mask, gray;
    const auto frames = decodeRecording(argv[1], [&](cv::Mat& frame, std::chrono::microseconds media)
    {
        const double now = media.count() / 1e6;
        if (next >= launches.size())
            return false;
        const double launch = launches[next];
        // The trail stops early when the next shot's history begins.
        const double trailEnd = std::min(launch + trailSeconds,
            next + 1 < launches.size() ? launches[next + 1] - 0.2 : launch + trailSeconds);
        if (now >= launch)
        {
            if (now <= trailEnd && !review.before.empty())
            {
                if (review.trail.empty())
                {
                    review.trail = review.before.clone();
                    review.late = review.before.clone();
                }
                if (frameIndex++ % 2 == 0)
                {
                    cv::absdiff(frame, review.before, diff);
                    cv::cvtColor(diff, gray, cv::COLOR_BGR2GRAY);
                    cv::threshold(gray, mask, 40, 255, cv::THRESH_BINARY);
                    cv::morphologyEx(mask, mask, cv::MORPH_OPEN, cv::Mat::ones(3, 3, CV_8U));
                    frame.copyTo(now < launch + 1.0 ? review.trail : review.late, mask);
                    ++review.trailFrames;
                }
                return true;
            }
            finish(review, out);
            ++next;
            review = Review{};
            frameIndex = 0;
            if (next >= launches.size())
                return false;
            review.launch = launches[next];
        }
        const double start = launches[next] - historySeconds;
        if (now < start)
            return true;
        if (lastProcessed >= 0.0 && now - lastProcessed > 0.6)
            pipeline = TrajectoryPipeline();
        lastProcessed = now;
        cv::Mat raw = frame.clone();
        const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);
        review.before = raw;
        if (stats.predictionValid)
        {
            review.predicted = frame.clone();
            review.stats = stats;
            review.predictedAt = now;
        }
        return true;
    });
    if (next < launches.size())
        finish(review, out);
    return frames < 0 ? 1 : 0;
}
