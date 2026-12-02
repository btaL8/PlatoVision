// Check StreamRecorder against an existing H.264 video.
//
//   recorder_check <input.mp4> <output.mp4>
//
// The input packets are converted to Annex B, as scrcpy sends them, with
// microsecond timestamps, and written through StreamRecorder. Both files are
// then read with OpenCV, as the analysis tools read them, and compared frame
// by frame.

#include "StreamRecorder.h"

#include <opencv2/videoio.hpp>

#include <algorithm>
#include <cmath>
#include <iostream>
#include <memory>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavcodec/bsf.h>
#include <libavformat/avformat.h>
}

int main(int argc, char** argv)
{
    if (argc != 3)
    {
        std::cerr << "usage: recorder_check <input.mp4> <output.mp4>\n";
        return 2;
    }

    AVFormatContext* input = nullptr;
    if (avformat_open_input(&input, argv[1], nullptr, nullptr) < 0 ||
        avformat_find_stream_info(input, nullptr) < 0)
    {
        std::cerr << "cannot open " << argv[1] << '\n';
        return 1;
    }
    const int index = av_find_best_stream(input, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
    if (index < 0 || input->streams[index]->codecpar->codec_id != AV_CODEC_ID_H264)
    {
        std::cerr << "no H.264 video stream\n";
        return 1;
    }
    const auto* stream = input->streams[index];

    const AVBitStreamFilter* filter = av_bsf_get_by_name("h264_mp4toannexb");
    AVBSFContext* annexB = nullptr;
    if (!filter || av_bsf_alloc(filter, &annexB) < 0 ||
        avcodec_parameters_copy(annexB->par_in, stream->codecpar) < 0 || av_bsf_init(annexB) < 0)
    {
        std::cerr << "cannot convert to Annex B\n";
        return 1;
    }

    std::vector<double> inputTimes;
    {
        StreamRecorder recorder(argv[2]);
        AVPacket* packet = av_packet_alloc();
        bool sized = false;
        while (av_read_frame(input, packet) >= 0)
        {
            if (packet->stream_index != index)
            {
                av_packet_unref(packet);
                continue;
            }
            av_bsf_send_packet(annexB, packet);
            while (av_bsf_receive_packet(annexB, packet) == 0)
            {
                packet->pts = av_rescale_q(packet->pts, stream->time_base, {1, 1'000'000});
                inputTimes.push_back(packet->pts / 1e3);
                recorder.add(packet);
                // The live path learns the size from the first decoded frame.
                if (!sized)
                {
                    recorder.setFrameSize(stream->codecpar->width, stream->codecpar->height);
                    sized = true;
                }
                av_packet_unref(packet);
            }
        }
        av_packet_free(&packet);
        if (recorder.failed())
        {
            std::cerr << "recorder failed\n";
            return 1;
        }
        std::cout << "recorder wrote " << recorder.packetsWritten() << " of " << inputTimes.size() << " before closing"
                  << " packets\n";
    }
    av_bsf_free(&annexB);
    avformat_close_input(&input);

    // Container timestamps, relative to the first frame. OpenCV's Media
    // Foundation backend reports approximate positions, so compare these.
    auto containerTimes = [](const char* path) -> std::vector<double>
    {
        std::vector<double> times;
        AVFormatContext* file = nullptr;
        if (avformat_open_input(&file, path, nullptr, nullptr) < 0)
            return times;
        const int video = av_find_best_stream(file, AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
        AVPacket* packet = av_packet_alloc();
        while (video >= 0 && av_read_frame(file, packet) >= 0)
        {
            if (packet->stream_index == video)
                times.push_back(packet->pts * av_q2d(file->streams[video]->time_base) * 1e3);
            av_packet_unref(packet);
        }
        av_packet_free(&packet);
        avformat_close_input(&file);
        std::sort(times.begin(), times.end());
        for (auto& time : times)
            time -= times.empty() ? 0.0 : times.front();
        return times;
    };
    const auto before = containerTimes(argv[1]);
    const auto after = containerTimes(argv[2]);
    double worst = 0.0;
    for (std::size_t i = 0; i < (std::min)(before.size(), after.size()); ++i)
        worst = (std::max)(worst, std::abs(before[i] - after[i]));

    // Every frame must also decode through OpenCV, as the benchmark reads it.
    auto openCvFrames = [](const char* path, cv::Size& size)
    {
        std::size_t count = 0;
        cv::VideoCapture video(path);
        cv::Mat frame;
        while (video.isOpened() && video.read(frame))
        {
            size = frame.size();
            ++count;
        }
        return count;
    };
    cv::Size original, recorded;
    const auto openCvBefore = openCvFrames(argv[1], original);
    const auto openCvAfter = openCvFrames(argv[2], recorded);

    std::cout << "container: " << before.size() << " frames in, " << after.size()
              << " recorded, largest timestamp difference " << worst << " ms\n"
              << "OpenCV: " << openCvBefore << " frames in, " << openCvAfter << " recorded ("
              << recorded.width << "x" << recorded.height << ")\n";
    const bool ok = !after.empty() && before.size() == after.size() && worst <= 0.01 &&
        openCvBefore == openCvAfter && original == recorded;
    std::cout << (ok ? "OK\n" : "MISMATCH\n");
    return ok ? 0 : 1;
}
