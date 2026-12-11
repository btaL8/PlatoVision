// Where did the struck ball really go: into which pocket, or not?
//
//   pocket_check <recording.mp4> <strokes.csv> > outcomes.csv
//
// strokes.csv has one line per stroke: id,launch s,object x,object y,dx,dy,
// table x,y,width,height: when the cue ball started to move, where the struck
// ball stood, and the way the drawn line sent it (the match logs give all of
// these). From 0.3 s before the launch, the ball is followed from frame to
// frame until it drops into a pocket, stops, or is lost, for at most 7 s.
// Detections where a ball stood still before the launch are never taken for
// it, so a resting ball or a mark the detector finds in a pocket cannot
// capture its track.
//
//   pockets,x:y:r;...                         the six detected pockets
//   outcome,<id>,<outcome>,<pocket>,<found at start>,<balls 0.3 s before x:y;...>,<track t:x:y;...>
//
// Outcome: pocket (the ball vanished at a pocket and was not seen again),
// stopped, lost (vanished away from every pocket), unmoved (never left its
// place), timeout.
//
// Only the frames around the strokes are decoded: the reader seeks to the key
// frame before each window and turns frames into images only inside it. Frame
// times count from the first frame, as in decodeRecording.

#include "BallDetector.h"
#include "PocketDetector.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <functional>
#include <iostream>
#include <optional>
#include <sstream>
#include <string>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

namespace
{
    using FrameHandler = std::function<bool(cv::Mat& frame, double seconds)>;

    // Hand over the frames whose time lies in one of the windows (seconds from the first frame, sorted and
    // not overlapping), in order. Returns false when the video cannot be read.
    bool decodeWindows(const char* path, const std::vector<std::pair<double, double>>& windows,
        const FrameHandler& handle)
    {
        AVFormatContext* input = nullptr;
        if (avformat_open_input(&input, path, nullptr, nullptr) < 0 || avformat_find_stream_info(input, nullptr) < 0)
        {
            avformat_close_input(&input);
            return false;
        }
        const AVCodec* codec = nullptr;
        const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
        AVCodecContext* decoder = index >= 0 ? avcodec_alloc_context3(codec) : nullptr;
        if (!decoder || avcodec_parameters_to_context(decoder, input->streams[index]->codecpar) < 0 ||
            avcodec_open2(decoder, codec, nullptr) < 0)
        {
            avcodec_free_context(&decoder);
            avformat_close_input(&input);
            return false;
        }
        const AVRational timeBase = input->streams[index]->time_base;
        AVPacket* packet = av_packet_alloc();
        AVFrame* frame = av_frame_alloc();
        SwsContext* scale = nullptr;
        std::int64_t first = AV_NOPTS_VALUE;
        std::size_t window = 0;
        std::int64_t last = -1;
        bool stopped = false;
        // 0: looking for the first frame's time; 1: inside the windows.
        int phase = 0;
        const auto seekTo = [&](std::size_t w)
        {
            const std::int64_t micros = first + static_cast<std::int64_t>(windows[w].first * 1e6);
            av_seek_frame(input, index, av_rescale_q(micros, {1, 1'000'000}, timeBase), AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(decoder);
            last = -1;
        };
        const auto drain = [&]() -> bool
        {
            while (avcodec_receive_frame(decoder, frame) == 0)
            {
                std::int64_t stamp = frame->best_effort_timestamp;
                if (stamp == AV_NOPTS_VALUE)
                    stamp = frame->pts;
                const auto micros = stamp == AV_NOPTS_VALUE ? -1 : av_rescale_q(stamp, timeBase, {1, 1'000'000});
                if (micros < 0)
                {
                    av_frame_unref(frame);
                    continue;
                }
                if (phase == 0)
                {
                    first = micros;
                    phase = 1;
                    av_frame_unref(frame);
                    return true;                      // seek to the first window
                }
                const auto media = micros - first;
                const double seconds = media / 1e6;
                if (media <= last || seconds < windows[window].first)
                {
                    av_frame_unref(frame);
                    continue;
                }
                if (seconds > windows[window].second)
                {
                    av_frame_unref(frame);
                    ++window;
                    return true;                      // seek to the next window
                }
                last = media;
                scale = sws_getCachedContext(scale, frame->width, frame->height,
                    static_cast<AVPixelFormat>(frame->format), frame->width, frame->height, AV_PIX_FMT_BGR24,
                    SWS_BILINEAR, nullptr, nullptr, nullptr);
                cv::Mat bgr(frame->height, frame->width, CV_8UC3);
                std::uint8_t* planes[] = {bgr.data, nullptr, nullptr, nullptr};
                int strides[] = {static_cast<int>(bgr.step), 0, 0, 0};
                sws_scale(scale, frame->data, frame->linesize, 0, frame->height, planes, strides);
                av_frame_unref(frame);
                if (!handle(bgr, seconds))
                {
                    stopped = true;
                    return false;
                }
            }
            return false;
        };
        while (!stopped && window < windows.size())
        {
            if (av_read_frame(input, packet) < 0)
                break;
            bool jump = false;
            if (packet->stream_index == index && avcodec_send_packet(decoder, packet) >= 0)
                jump = drain();
            av_packet_unref(packet);
            if (jump && window < windows.size())
                seekTo(window);
        }
        if (!stopped && window < windows.size())
        {
            avcodec_send_packet(decoder, nullptr);
            drain();
        }
        sws_freeContext(scale);
        av_frame_free(&frame);
        av_packet_free(&packet);
        avcodec_free_context(&decoder);
        avformat_close_input(&input);
        return true;
    }

    constexpr double pi = 3.14159265358979323846;
    constexpr float radius = 20.4f;

    double degrees(cv::Point2f from, cv::Point2f to)
    {
        return std::atan2(from.x * to.y - from.y * to.x, from.dot(to)) * 180.0 / pi;
    }

    struct Stroke
    {
        std::string id;
        double launch = 0.0;
        cv::Point2f object, direction;
        cv::Rect table;
        // Following.
        bool started = false, done = false, foundAtStart = false, moving = false;
        std::vector<cv::Point2f> still, before;
        cv::Point2f position, velocity;
        double seen = 0.0, missingSince = -1.0, slowSince = -1.0;
        std::vector<std::tuple<double, float, float>> track;
    };

    void finish(Stroke& s, const char* outcome, int pocket)
    {
        std::ostringstream track;
        track.setf(std::ios::fixed);
        track.precision(3);
        for (const auto& [t, x, y] : s.track)
        {
            if (track.tellp() > 0)
                track << ';';
            track << (t - s.launch) << ':';
            track.precision(1);
            track << x << ':' << y;
            track.precision(3);
        }
        std::ostringstream before;
        before.setf(std::ios::fixed);
        before.precision(1);
        for (const auto& b : s.before)
            before << (before.tellp() > 0 ? ";" : "") << b.x << ':' << b.y;
        std::printf("outcome,%s,%s,%d,%d,%s,%s\n", s.id.c_str(), outcome, pocket, s.foundAtStart ? 1 : 0,
            before.str().c_str(), track.str().c_str());
        s.done = true;
    }
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "usage: pocket_check <recording.mp4> <strokes.csv>\n";
        return 2;
    }
    std::setvbuf(stdout, nullptr, _IOLBF, 1 << 12);
    std::vector<Stroke> strokes;
    {
        std::ifstream in(argv[2]);
        std::string line;
        while (std::getline(in, line))
        {
            std::stringstream ss(line);
            std::vector<std::string> f;
            std::string v;
            while (std::getline(ss, v, ','))
                f.push_back(v);
            if (f.size() < 10)
                continue;
            Stroke s;
            s.id = f[0];
            s.launch = std::stod(f[1]);
            s.object = {std::stof(f[2]), std::stof(f[3])};
            s.direction = {std::stof(f[4]), std::stof(f[5])};
            s.table = {std::stoi(f[6]), std::stoi(f[7]), std::stoi(f[8]), std::stoi(f[9])};
            strokes.push_back(s);
        }
    }
    BallDetector detector;
    PocketDetector pocketDetector;
    std::vector<DetectedPocket> pockets;
    const float r = radius;

    std::vector<std::pair<double, double>> windows;
    {
        std::vector<double> launches;
        for (const auto& s : strokes)
            launches.push_back(s.launch);
        std::sort(launches.begin(), launches.end());
        for (const double t : launches)
        {
            // Strokes closer than a key frame interval share one run of frames.
            if (!windows.empty() && t - 0.35 <= windows.back().second + 10.0)
                windows.back().second = (std::max)(windows.back().second, t + 7.2);
            else
                windows.emplace_back((std::max)(0.0, t - 0.35), t + 7.2);
        }
    }
    decodeWindows(argv[1], windows, [&](cv::Mat& frame, double now)
    {
        bool any = false;
        for (auto& s : strokes)
        {
            if (s.done || now < s.launch - 0.3)
                continue;
            any = true;
            if (pockets.empty())
            {
                pockets = pocketDetector.detect(frame, s.table);
                if (pockets.size() != 6)
                    pockets.clear();
                else
                {
                    std::printf("pockets");
                    for (std::size_t i = 0; i < pockets.size(); ++i)
                        std::printf("%c%.1f:%.1f:%.1f", i ? ';' : ',', pockets[i].center.x, pockets[i].center.y,
                            pockets[i].radius);
                    std::printf("\n");
                }
            }
            const auto detected = detector.detect(frame, s.table);
            if (!s.started)
            {
                s.started = true;
                s.position = s.object;
                s.seen = now;
                for (const auto& b : detected)
                {
                    s.before.push_back(b.center);
                    if (cv::norm(b.center - s.object) < 0.6 * r)
                        s.foundAtStart = true;
                    else
                        s.still.push_back(b.center);
                }
                continue;
            }
            if (now > s.launch + 7.0)
            {
                finish(s, "timeout", -1);
                continue;
            }
            std::vector<cv::Point2f> balls;
            for (const auto& b : detected)
            {
                bool still = false;
                for (const auto& p : s.still)
                    still = still || cv::norm(b.center - p) < 0.5 * r;
                if (!still)
                    balls.push_back(b.center);
            }
            const double dt = (std::max)(now - s.seen, 1.0 / 120.0);
            std::optional<cv::Point2f> found;
            if (!s.moving)
            {
                bool resting = false;
                for (const auto& b : balls)
                    resting = resting || cv::norm(b - s.position) < 0.6 * r;
                if (!resting && now > s.launch)
                    for (const auto& b : balls)
                    {
                        const auto offset = b - s.position;
                        const double d = cv::norm(offset);
                        if (d < 0.6 * r || d > 4000.0 * dt + 2.0 * r || std::abs(degrees(s.direction, offset)) > 50.0)
                            continue;
                        if (!found || d < cv::norm(*found - s.position))
                            found = b;
                    }
                if (found)
                {
                    s.moving = true;
                    s.velocity = (*found - s.position) * static_cast<float>(1.0 / dt);
                }
                else if (resting)
                    s.seen = now;
                if (!found && now - s.launch > 2.5)
                {
                    finish(s, "unmoved", -1);
                    continue;
                }
            }
            else
            {
                const cv::Point2f expected = s.position + s.velocity * static_cast<float>(dt);
                const double gate = (std::max)(2.5 * r, 0.8 * cv::norm(s.velocity) * dt + 1.5 * r);
                for (const auto& b : balls)
                    if (cv::norm(b - expected) < gate && (!found || cv::norm(b - expected) < cv::norm(*found - expected)))
                        found = b;
                if (found)
                {
                    const cv::Point2f step = (*found - s.position) * static_cast<float>(1.0 / dt);
                    s.velocity = std::abs(degrees(s.velocity, step)) > 30.0 ? step : 0.5f * (s.velocity + step);
                }
            }
            if (found)
            {
                s.position = *found;
                s.seen = now;
                s.missingSince = -1.0;
                s.track.emplace_back(now, found->x, found->y);
                if (cv::norm(s.velocity) < 40.0)
                {
                    if (s.slowSince < 0.0)
                        s.slowSince = now;
                    else if (now - s.slowSince > 0.5)
                        finish(s, "stopped", -1);
                }
                else
                    s.slowSince = -1.0;
            }
            else if (s.moving)
            {
                if (s.missingSince < 0.0)
                    s.missingSince = now;
                else if (now - s.missingSince > 0.4)
                {
                    int best = -1;
                    double bestGap = 1e9;
                    for (int i = 0; i < static_cast<int>(pockets.size()); ++i)
                    {
                        const double gap = cv::norm(s.position - pockets[i].center) - pockets[i].radius;
                        if (gap < bestGap)
                            bestGap = gap, best = i;
                    }
                    const bool atPocket = best >= 0 && bestGap < 1.5 * r;
                    finish(s, atPocket ? "pocket" : "lost", atPocket ? best : -1);
                }
            }
        }
        // Stop once every stroke is settled.
        return any || std::any_of(strokes.begin(), strokes.end(), [](const Stroke& s) { return !s.done; });
    });
    for (auto& s : strokes)
        if (!s.done)
            finish(s, s.started ? "timeout" : "not reached", -1);
    return 0;
}
