// Run a recorded game through the live analysis and calibration recorder.
//
//   replay_video <recording.mp4> <output directory> [--show]
//
// Frames are decoded with FFmpeg, as in the live preview, and analyzed in
// order with the recorded capture timestamps. The calibration recorder
// therefore saves and rejects shots as it would have live, including the
// shot log. Shot files go to <output directory>/sessions. --show displays
// the analysis while it runs (Esc stops).

#include "LivePhysicsCalibrator.h"
#include "TrajectoryPipeline.h"

#include <opencv2/highgui.hpp>

#include <chrono>
#include <cstring>
#include <iostream>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

int main(int argc, char** argv)
{
    if (argc < 3)
    {
        std::cerr << "usage: replay_video <recording.mp4> <output directory> [--show]\n";
        return 2;
    }
    const bool show = argc > 3 && std::strcmp(argv[3], "--show") == 0;

    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, argv[1], nullptr, nullptr) < 0 ||
        avformat_find_stream_info(input, nullptr) < 0)
    {
        std::cerr << "cannot open " << argv[1] << '\n';
        return 1;
    }
    const AVCodec* codec = nullptr;
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    AVCodecContext* decoder = index >= 0 ? avcodec_alloc_context3(codec) : nullptr;
    if (!decoder || avcodec_parameters_to_context(decoder, input->streams[index]->codecpar) < 0 ||
        avcodec_open2(decoder, codec, nullptr) < 0)
    {
        std::cerr << "cannot decode the video stream\n";
        return 1;
    }
    const AVRational timeBase = input->streams[index]->time_base;

    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwsContext* scale = nullptr;
    int frames = 0, withTable = 0;
    std::int64_t first = AV_NOPTS_VALUE, last = -1;
    bool stopped = false;
    {
        LivePhysicsCalibrator calibrator(argv[2]);
        TrajectoryPipeline pipeline(&calibrator);
        std::cout << "Replaying " << argv[1] << " into " << calibrator.sessionDirectory().string() << '\n';

        auto drain = [&]()
        {
            while (!stopped && avcodec_receive_frame(decoder, frame) == 0)
            {
                std::int64_t stamp = frame->best_effort_timestamp;
                if (stamp == AV_NOPTS_VALUE)
                    stamp = frame->pts;
                const auto micros = stamp == AV_NOPTS_VALUE ? -1 :
                    av_rescale_q(stamp, timeBase, {1, 1'000'000});
                if (first == AV_NOPTS_VALUE)
                    first = micros;
                const auto media = micros - first;
                if (micros < 0 || media <= last)
                {
                    av_frame_unref(frame);
                    continue;
                }
                last = media;

                scale = sws_getCachedContext(scale, frame->width, frame->height,
                    static_cast<AVPixelFormat>(frame->format), frame->width, frame->height,
                    AV_PIX_FMT_BGR24, SWS_BILINEAR, nullptr, nullptr, nullptr);
                cv::Mat bgr(frame->height, frame->width, CV_8UC3);
                std::uint8_t* planes[] = {bgr.data, nullptr, nullptr, nullptr};
                int strides[] = {static_cast<int>(bgr.step), 0, 0, 0};
                sws_scale(scale, frame->data, frame->linesize, 0, frame->height, planes, strides);
                av_frame_unref(frame);

                ++frames;
                const auto stats = pipeline.process(bgr, TrajectoryPipeline::Clock::now(),
                    std::chrono::microseconds(media));
                withTable += !stats.tableRect.empty();
                if (show)
                {
                    cv::imshow("PlatoVision replay", bgr);
                    stopped = cv::waitKey(1) == 27;
                }
            }
        };

        while (!stopped && av_read_frame(input, packet) >= 0)
        {
            if (packet->stream_index == index && avcodec_send_packet(decoder, packet) >= 0)
                drain();
            av_packet_unref(packet);
        }
        avcodec_send_packet(decoder, nullptr);
        drain();
        // Destroying the calibrator saves the last finished shot.
    }
    std::cout << "Replayed " << frames << " frames (" << withTable << " with a table, "
              << last / 1e6 << " s).\n";

    sws_freeContext(scale);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&decoder);
    avformat_close_input(&input);
    return frames > 0 ? 0 : 1;
}
