#include "VideoReplay.h"

#include "LivePhysicsCalibrator.h"
#include "TrajectoryPipeline.h"
#include "LiveLearning.h"

#include <opencv2/highgui.hpp>

#include <cstdint>
#include <iostream>
#include <string>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libswscale/swscale.h>
}

long long decodeRecording(const std::filesystem::path& video, const RecordedFrameHandler& handle)
{
    const std::string videoPath = video.string();
    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, videoPath.c_str(), nullptr, nullptr) < 0 ||
        avformat_find_stream_info(input, nullptr) < 0)
    {
        std::cerr << "cannot open " << videoPath << '\n';
        avformat_close_input(&input);
        return -1;
    }
    const AVCodec* codec = nullptr;
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, &codec, 0);
    AVCodecContext* decoder = index >= 0 ? avcodec_alloc_context3(codec) : nullptr;
    if (!decoder || avcodec_parameters_to_context(decoder, input->streams[index]->codecpar) < 0 ||
        avcodec_open2(decoder, codec, nullptr) < 0)
    {
        std::cerr << "cannot decode the video stream\n";
        avcodec_free_context(&decoder);
        avformat_close_input(&input);
        return -1;
    }
    const AVRational timeBase = input->streams[index]->time_base;

    AVPacket* packet = av_packet_alloc();
    AVFrame* frame = av_frame_alloc();
    SwsContext* scale = nullptr;
    long long frames = 0;
    std::int64_t first = AV_NOPTS_VALUE, last = -1;
    bool stopped = false;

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
            stopped = !handle(bgr, std::chrono::microseconds(media));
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

    sws_freeContext(scale);
    av_frame_free(&frame);
    av_packet_free(&packet);
    avcodec_free_context(&decoder);
    avformat_close_input(&input);
    return frames;
}

int replayRecording(const std::filesystem::path& video,
    const std::filesystem::path& outputDirectory, bool show, bool learn)
{
    long long frames = 0, withTable = 0;
    std::chrono::microseconds last{};
    {
        LivePhysicsCalibrator calibrator(outputDirectory, "replay recording=" + video.filename().string());
        TrajectoryPipeline pipeline(&calibrator);
        // Learn from the recording the way live play does, shot by shot.
        LiveShotLearner learner;
        if (learn)
            pipeline.setReboundLearning(&learner.rebounds());
        std::cout << "Replaying " << video.string() << " into "
                  << calibrator.sessionDirectory().string()
                  << (learn ? "" : " (learning off: the lines use the rebound laws alone)") << '\n';
        frames = decodeRecording(video, [&](cv::Mat& frame, std::chrono::microseconds media)
        {
            last = media;
            const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media);
            learner.observe(stats, media);
            withTable += !stats.tableRect.empty();
            if (show)
            {
                cv::imshow("PlatoVision replay", frame);
                return cv::waitKey(1) != 27;
            }
            return true;
        });
        const auto& learned = learner.view();
        std::cout << "Learned from " << learned.learnedContacts << " clean rail contacts of "
                  << learned.shot << " shots: law error " << learned.lawError << " deg, learned "
                  << learned.learnedError << " deg (each judged before it was learned), "
                  << learned.activeCells << " cells in use.\n";
        calibrator.setEndReason(frames < 0 ? "replay-failed" : "replay-finished");
        // Destroying the calibrator saves the last finished shot.
    }
    if (frames < 0)
        return 1;
    std::cout << "Replayed " << frames << " frames (" << withTable << " with a table, "
              << last.count() / 1e6 << " s).\n";
    return frames > 0 ? 0 : 1;
}
