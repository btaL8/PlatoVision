// Read the spin dial on every frame of a recording.
//
//   dial_readings <recording.mp4> <table x> <table y> <table width> <table height> > readings.csv
//
// The table rectangle is fixed for a recording of one layout (the analysis
// window and shot files report it). Each row has the capture time, whether
// the dial was read, and the tip position in ball radii. Comparing the output
// of two builds shows what a change to the dial reader gains or alters.

#include "SpinIndicator.h"

#include <opencv2/core.hpp>

#include <cstdlib>
#include <iostream>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

int main(int argc, char** argv)
{
    if (argc != 6)
    {
        std::cerr << "usage: dial_readings <recording.mp4> <x> <y> <width> <height>\n";
        return 2;
    }
    const cv::Rect table(std::atoi(argv[2]), std::atoi(argv[3]), std::atoi(argv[4]), std::atoi(argv[5]));

    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, argv[1], nullptr, nullptr) < 0 ||
        avformat_find_stream_info(input, nullptr) < 0)
        return 1;
    const AVCodec* codec = nullptr;
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    AVCodecContext* decoder = index >= 0 ? avcodec_alloc_context3(codec) : nullptr;
    if (!decoder || avcodec_parameters_to_context(decoder, input->streams[index]->codecpar) < 0 ||
        avcodec_open2(decoder, codec, nullptr) < 0)
        return 1;
    const AVRational timeBase = input->streams[index]->time_base;
    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwsContext* scale = nullptr;
    std::int64_t first = AV_NOPTS_VALUE;

    std::cout << "time_s,read,tip_x,tip_y\n";
    auto drain = [&]()
    {
        while (avcodec_receive_frame(decoder, frame) == 0)
        {
            const auto stamp = av_rescale_q(frame->best_effort_timestamp, timeBase, {1, 1'000'000});
            if (first == AV_NOPTS_VALUE)
                first = stamp;
            scale = sws_getCachedContext(scale, frame->width, frame->height,
                static_cast<AVPixelFormat>(frame->format), frame->width, frame->height,
                AV_PIX_FMT_BGR24, SWS_BILINEAR, nullptr, nullptr, nullptr);
            cv::Mat bgr(frame->height, frame->width, CV_8UC3);
            std::uint8_t* planes[] = {bgr.data, nullptr, nullptr, nullptr};
            int strides[] = {static_cast<int>(bgr.step), 0, 0, 0};
            sws_scale(scale, frame->data, frame->linesize, 0, frame->height, planes, strides);
            av_frame_unref(frame);
            const double time = (stamp - first) / 1e6;
            const auto reading = readTableSpinIndicator(bgr, table, time);
            std::cout << time << ',' << reading.has_value() << ',';
            if (reading)
                std::cout << reading->tip.x << ',' << reading->tip.y;
            else
                std::cout << ',';
            std::cout << '\n';
        }
    };
    while (av_read_frame(input, packet) >= 0)
    {
        if (packet->stream_index == index && avcodec_send_packet(decoder, packet) >= 0)
            drain();
        av_packet_unref(packet);
    }
    avcodec_send_packet(decoder, nullptr);
    drain();

    sws_freeContext(scale);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&decoder);
    avformat_close_input(&input);
    return 0;
}
