#define NOMINMAX

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <algorithm>
#include <iostream>
#include <chrono>
#include <cmath>
#include <memory>
#include <cerrno>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <fstream>
#include <locale>
#include <cstdint>
#include <cstring>
#include <optional>
#include <utility>
#include <string_view>
#include <vector>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <opencv2/opencv.hpp>
#include "TrajectoryPipeline.h"
#include "TrajectoryValidator.h"
#include "TrajectoryErrorAnalyzer.h"
#include "LivePhysicsCalibrator.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/intreadwrite.h>
#include <libswscale/swscale.h>
}
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "user32.lib")

namespace WGC = winrt::Windows::Graphics::Capture;
namespace WDX = winrt::Windows::Graphics::DirectX;
namespace WD3D = winrt::Windows::Graphics::DirectX::Direct3D11;

// Continuous H264 preview test. Existing capture and one-frame test remain below.
static int runLivePreview()
{
    constexpr const char* windowName = "PlatoVision Live H264";
    constexpr const char* url = "tcp://127.0.0.1:27184";

    auto printError = [](const char* label, int code)
        {
            char message[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(code, message, sizeof(message));
            std::cerr << label << ": " << message << " (" << code << ")\n";
        };

    const AVCodec* decoder = avcodec_find_decoder(AV_CODEC_ID_H264);
    const AVInputFormat* input = av_find_input_format("h264");
    if (!decoder || !input)
    {
        std::cerr << "H264 decoder or demuxer not available.\n";
        return 1;
    }

    auto closeFormat = [](AVFormatContext* p) { avformat_close_input(&p); };
    auto closeCodec = [](AVCodecContext* p) { avcodec_free_context(&p); };
    auto freePacket = [](AVPacket* p) { av_packet_free(&p); };
    auto freeFrame = [](AVFrame* p) { av_frame_free(&p); };

    AVFormatContext* rawFormat = nullptr;
    AVDictionary* options = nullptr;
    av_dict_set(&options, "rw_timeout", "10000000", 0);

    std::cout << "FFmpeg Version: " << av_version_info() << '\n'
        << "Connecting to live H264 stream..." << std::endl;

    int ret = avformat_open_input(&rawFormat, url, input, &options);
    av_dict_free(&options);
    if (ret < 0)
    {
        printError("Open stream failed", ret);
        return 1;
    }
    std::unique_ptr<AVFormatContext, decltype(closeFormat)> format(rawFormat, closeFormat);

    ret = avformat_find_stream_info(format.get(), nullptr);
    if (ret < 0)
    {
        printError("Stream info failed", ret);
        return 1;
    }

    int index = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO,
        -1, -1, nullptr, 0);
    if (index < 0)
    {
        printError("Video stream not found", index);
        return 1;
    }

    std::unique_ptr<AVCodecContext, decltype(closeCodec)> ctx(
        avcodec_alloc_context3(decoder), closeCodec);
    std::unique_ptr<AVPacket, decltype(freePacket)> packet(
        av_packet_alloc(), freePacket);
    std::unique_ptr<AVFrame, decltype(freeFrame)> frame(
        av_frame_alloc(), freeFrame);
    std::unique_ptr<SwsContext, decltype(&sws_freeContext)> sws(
        nullptr, &sws_freeContext);

    if (!ctx || !packet || !frame)
    {
        std::cerr << "FFmpeg allocation failed.\n";
        return 1;
    }

    ret = avcodec_parameters_to_context(ctx.get(), format->streams[index]->codecpar);
    if (ret < 0)
    {
        printError("Codec parameters failed", ret);
        return 1;
    }
    ret = avcodec_open2(ctx.get(), decoder, nullptr);
    if (ret < 0)
    {
        printError("Decoder open failed", ret);
        return 1;
    }

    using Clock = std::chrono::steady_clock;
    auto fpsStart = Clock::now();
    unsigned long long totalFrames = 0;
    unsigned int intervalFrames = 0;
    cv::Size lastSize;
    cv::Mat bgr;
    // Set false to return to the original preview-only benchmark.
    constexpr bool enableLiveAnalysis = true;
    TrajectoryPipeline trajectoryPipeline;
    LiveAnalysisStats stats;
    double intervalAnalysisMs = 0.0;
    unsigned int analyzedFrames = 0;
    bool stop = false;
    bool failed = false;

    try
    {
        cv::namedWindow(windowName, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO);
        cv::resizeWindow(windowName, 350, 790);

        // Drain all available decoded frames before submitting another packet.
        auto drain = [&]() -> int
            {
                while (!stop)
                {
                    int r = avcodec_receive_frame(ctx.get(), frame.get());
                    if (r == AVERROR(EAGAIN) || r == AVERROR_EOF)
                        return r;
                    if (r < 0)
                        return r;

                    const int width = frame->width;
                    const int height = frame->height;
                    if (width <= 0 || height <= 0)
                        return AVERROR_INVALIDDATA;

                    sws.reset(sws_getCachedContext(
                        sws.release(), width, height,
                        static_cast<AVPixelFormat>(frame->format),
                        width, height, AV_PIX_FMT_BGR24,
                        SWS_BILINEAR, nullptr, nullptr, nullptr));
                    if (!sws)
                        return AVERROR(ENOMEM);

                    bgr.create(height, width, CV_8UC3);
                    uint8_t* dst[] = { bgr.data, nullptr, nullptr, nullptr };
                    int stride[] = { static_cast<int>(bgr.step), 0, 0, 0 };
                    int rows = sws_scale(sws.get(), frame->data, frame->linesize,
                        0, height, dst, stride);
                    av_frame_unref(frame.get());
                    if (rows != height)
                        return AVERROR_INVALIDDATA;

                    if (bgr.size() != lastSize)
                    {
                        std::cout << "Decoded Resolution: " << width << " x "
                            << height << std::endl;
                        lastSize = bgr.size();
                    }

                    if (enableLiveAnalysis)
                    {
                        const auto analysisStart = Clock::now();
                        stats = trajectoryPipeline.process(bgr);
                        intervalAnalysisMs += std::chrono::duration<double, std::milli>(
                            Clock::now() - analysisStart).count();
                        ++analyzedFrames;
                    }

                    cv::imshow(windowName, bgr);
                    ++totalFrames;
                    ++intervalFrames;
                    auto now = Clock::now();
                    double elapsed = std::chrono::duration<double>(now - fpsStart).count();
                    if (elapsed >= 1.0)
                    {
                        std::cout << "Preview FPS: " << intervalFrames / elapsed
                            << " | Total Frames: " << totalFrames << std::endl;
                        if (enableLiveAnalysis && analyzedFrames > 0)
                        {
                            std::cout << "Analysis avg: " << intervalAnalysisMs / analyzedFrames
                                << " ms | Balls: " << stats.ballCount
                                << " | Pockets: " << stats.pocketCount
                                << " | Cue: " << stats.cueFound
                                << " | Aim: " << stats.aimValid
                                << " | Confidence: " << stats.aimConfidence
                                << " | Geometry: " << stats.geometryValid
                                << " | Prediction: " << stats.predictionValid
                                << " | Table: " << stats.tableRect.x << ","
                                << stats.tableRect.y << ","
                                << stats.tableRect.width << "x" << stats.tableRect.height
                                << std::endl;
                        }
                        intervalAnalysisMs = 0.0;
                        analyzedFrames = 0;
                        fpsStart = now;
                        intervalFrames = 0;
                    }

                    if (cv::waitKey(1) == 27 ||
                        cv::getWindowProperty(windowName, cv::WND_PROP_VISIBLE) < 1)
                        stop = true;
                }
                return 0;
            };

        while (!stop)
        {
            ret = av_read_frame(format.get(), packet.get());
            if (ret < 0)
            {
                if (ret == AVERROR(EAGAIN))
                {
                    if (cv::waitKey(1) == 27 ||
                        cv::getWindowProperty(windowName, cv::WND_PROP_VISIBLE) < 1)
                        stop = true;
                    continue;
                }
                if (ret == AVERROR_EOF)
                    std::cout << "Stream ended.\n";
                else
                {
                    printError("Read stream stopped", ret);
                    failed = true;
                }
                break;
            }

            if (packet->stream_index == index)
            {
                ret = avcodec_send_packet(ctx.get(), packet.get());
                if (ret == AVERROR(EAGAIN))
                {
                    int r = drain();
                    if (!stop && r == AVERROR(EAGAIN))
                        ret = avcodec_send_packet(ctx.get(), packet.get());
                    else
                        ret = r;
                }
                av_packet_unref(packet.get());

                if (stop)
                    break;
                if (ret < 0)
                {
                    printError("Send packet failed", ret);
                    failed = true;
                    break;
                }

                ret = drain();
                if (ret == AVERROR_EOF)
                    break;
                if (ret < 0 && ret != AVERROR(EAGAIN))
                {
                    printError("Decode frame failed", ret);
                    failed = true;
                    break;
                }
            }
            else
                av_packet_unref(packet.get());
        }

        cv::destroyAllWindows();
    }
    catch (const std::exception& e)
    {
        std::cerr << "Preview error: " << e.what() << std::endl;
        failed = true;
    }

    std::cout << "Total decoded preview frames: " << totalFrames << std::endl;
    return (failed || totalFrames == 0) ? 1 : 0;
}


static int readScrcpyBytes(AVIOContext* input, std::uint8_t* buffer, int size)
{
    for (int offset = 0; offset < size;)
    {
        const int count = avio_read(input, buffer + offset, size - offset);
        if (count <= 0)
            return offset == 0 ? (count == 0 ? AVERROR_EOF : count) : AVERROR_INVALIDDATA;
        offset += count;
    }
    return 0;
}

enum class ScrcpyFrameHeader
{
    Undetermined,
    Legacy,
    V5
};

static int readTimedScrcpyPacket(AVIOContext* input, AVPacket* packet,
    std::vector<std::uint8_t>& configuration, ScrcpyFrameHeader& layout)
{
    constexpr std::uint64_t legacyConfigFlag = std::uint64_t{1} << 63;
    constexpr std::uint64_t v5ConfigFlag = std::uint64_t{1} << 62;
    constexpr int maxPayload = 32 * 1024 * 1024;
    constexpr std::size_t maxConfiguration = 64 * 1024;

    for (;;)
    {
        std::uint8_t header[12];
        int ret = readScrcpyBytes(input, header, sizeof(header));
        if (ret < 0)
            return ret;
        const auto taggedTime = AV_RB64(header);
        const auto size = AV_RB32(header + 8);
        if (size == 0 || size > maxPayload)
            return AVERROR_INVALIDDATA;

        // The first codec configuration has a flag and no PTS. scrcpy 5
        // reserved bit 63 for session metadata and moved both frame flags.
        if (layout == ScrcpyFrameHeader::Undetermined)
            layout = taggedTime == legacyConfigFlag ? ScrcpyFrameHeader::Legacy : ScrcpyFrameHeader::V5;
        if (layout == ScrcpyFrameHeader::V5 && (taggedTime & legacyConfigFlag))
            return AVERROR_INVALIDDATA; // The sender must disable stream metadata.

        const auto configFlag = layout == ScrcpyFrameHeader::Legacy ? legacyConfigFlag : v5ConfigFlag;
        const auto keyFlag = configFlag >> 1;
        if (taggedTime & configFlag)
        {
            if (taggedTime != configFlag)
                return AVERROR_INVALIDDATA;
            const auto offset = configuration.size();
            if (offset + size > maxConfiguration)
                return AVERROR_INVALIDDATA;
            configuration.resize(offset + size);
            ret = readScrcpyBytes(input, configuration.data() + offset, size);
            if (ret < 0)
                return ret;
            continue;
        }

        // MediaCodec sends SPS/PPS independently. FFmpeg receives an entire
        // access unit with its capture PTS and any pending configuration.
        const int prefix = static_cast<int>(configuration.size());
        ret = av_new_packet(packet, prefix + static_cast<int>(size));
        if (ret < 0)
            return ret;
        if (prefix != 0)
        {
            std::memcpy(packet->data, configuration.data(), prefix);
            configuration.clear();
        }
        ret = readScrcpyBytes(input, packet->data + prefix, size);
        if (ret < 0)
        {
            av_packet_unref(packet);
            return ret == AVERROR_EOF ? AVERROR_INVALIDDATA : ret;
        }
        packet->pts = static_cast<std::int64_t>(taggedTime & ~(configFlag | keyFlag));
        if (taggedTime & keyFlag)
            packet->flags |= AV_PKT_FLAG_KEY;
        return 0;
    }
}

// Independent capture, analysis and UI.
static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutput = nullptr)
{
    using Clock = std::chrono::steady_clock;
    constexpr const char* liveWindow = "PlatoVision Live H264";
    constexpr const char* analysisWindow = "PlatoVision Analysis";
    constexpr const char* url = "tcp://127.0.0.1:27184";

    struct Snapshot
    {
        cv::Mat image;
        std::uint64_t sequence = 0;
        Clock::time_point received{};
        std::optional<std::chrono::microseconds> mediaTime;
    };

    // Keep timestamps for training even if analysis misses an image. Capture
    // publishes the newest image without waiting for vision or disk writes.
    struct CaptureStamp
    {
        std::uint64_t sequence;
        std::chrono::microseconds pts;
        bool samePixels;
        cv::Rect powerTable;
        std::optional<float> power;
    };
    std::vector<CaptureStamp> pendingStamps;
    std::mutex mutex;
    std::condition_variable frameReady;
    Snapshot latest;
    Snapshot annotated;
    LiveAnalysisStats latestStats;
    std::optional<ObservedCushionContact> latestContact;
    double lastAnalysisMs = 0.0;
    std::uint64_t skippedAnalysisFrames = 0;
    std::atomic<std::uint64_t> decodedCount{ 0 };
    std::atomic<std::uint64_t> repeatedCount{ 0 };
    std::atomic<std::uint64_t> changedCount{ 0 };
    std::atomic<std::uint64_t> invalidPtsCount{ 0 };
    std::atomic<std::uint64_t> analyzedCount{ 0 };
    std::atomic<bool> captureDone{ false };
    std::atomic<bool> captureFailed{ false };
    std::atomic<bool> analysisFailed{ false };

    auto printError = [](const char* label, int code)
        {
            char message[AV_ERROR_MAX_STRING_SIZE]{};
            av_strerror(code, message, sizeof(message));
            std::cerr << label << ": " << message << " (" << code << ")\n";
        };

    // Leave CPU time for decode and the UI on machines with many logical cores.
    cv::setNumThreads(std::clamp(cv::getNumThreads(), 1, 4));

    // FFmpeg and its buffers are owned exclusively by the capture thread.
    auto capture = [&](std::stop_token stop) -> int
        {
            const AVCodec* decoder = avcodec_find_decoder(AV_CODEC_ID_H264);
            const AVInputFormat* input = av_find_input_format("h264");
            if (!decoder || !input)
            {
                std::cerr << "H264 decoder or demuxer not available.\n";
                return 1;
            }

            // Interrupt a blocking FFmpeg read when the UI requests shutdown.
            AVIOInterruptCB interrupt{};
            interrupt.callback = [](void* opaque) -> int
                {
                    return static_cast<std::stop_token*>(opaque)->stop_requested() ? 1 : 0;
                };
            interrupt.opaque = &stop;

            std::cout << "FFmpeg Version: " << av_version_info()
                << "\nConnecting to live H264 stream ("
                << (timedScrcpy ? "scrcpy capture PTS" : "raw, host timing only") << ")...\n"
                << std::flush;

            auto closeInput = [](AVIOContext* p) { avio_closep(&p); };
            auto closeFormat = [](AVFormatContext* p) { avformat_close_input(&p); };
            auto closeCodec = [](AVCodecContext* p) { avcodec_free_context(&p); };
            auto freePacket = [](AVPacket* p) { av_packet_free(&p); };
            auto freeFrame = [](AVFrame* p) { av_frame_free(&p); };
            std::unique_ptr<AVIOContext, decltype(closeInput)> wire(nullptr, closeInput);
            std::unique_ptr<AVFormatContext, decltype(closeFormat)> format(nullptr, closeFormat);

            // No fixed read timeout: a static screen may produce no packets.
            int ret = 0;
            if (timedScrcpy)
            {
                AVIOContext* connection = nullptr;
                ret = avio_open2(&connection, url, AVIO_FLAG_READ, &interrupt, nullptr);
                wire.reset(connection);
            }
            else
            {
                AVFormatContext* rawFormat = avformat_alloc_context();
                if (!rawFormat)
                    return 1;
                rawFormat->interrupt_callback = interrupt;
                ret = avformat_open_input(&rawFormat, url, input, nullptr);
                format.reset(rawFormat);
            }
            if (ret < 0)
            {
                if (!stop.stop_requested())
                    printError("Open stream failed", ret);
                return stop.stop_requested() ? 0 : 1;
            }

            std::unique_ptr<AVCodecContext, decltype(closeCodec)> ctx(
                avcodec_alloc_context3(decoder), closeCodec);
            std::unique_ptr<AVPacket, decltype(freePacket)> packet(
                av_packet_alloc(), freePacket);
            std::unique_ptr<AVFrame, decltype(freeFrame)> frame(
                av_frame_alloc(), freeFrame);
            std::unique_ptr<SwsContext, decltype(&sws_freeContext)> sws(
                nullptr, &sws_freeContext);
            if (!ctx || !packet || !frame)
                return 1;

            int index = -1;
            if (timedScrcpy)
                ctx->pkt_timebase = {1, 1'000'000};
            else
            {
                ret = avformat_find_stream_info(format.get(), nullptr);
                if (ret < 0)
                {
                    if (!stop.stop_requested())
                        printError("Stream info failed", ret);
                    return stop.stop_requested() ? 0 : 1;
                }
                index = av_find_best_stream(format.get(), AVMEDIA_TYPE_VIDEO, -1, -1, nullptr, 0);
                if (index < 0)
                {
                    printError("Video stream not found", index);
                    return 1;
                }
                ret = avcodec_parameters_to_context(ctx.get(), format->streams[index]->codecpar);
                if (ret < 0)
                {
                    printError("Codec parameters failed", ret);
                    return 1;
                }
            }

            // Keep the existing software decode path for this isolation test.
            ret = avcodec_open2(ctx.get(), decoder, nullptr);
            if (ret < 0)
            {
                printError("Decoder open failed", ret);
                return 1;
            }

            cv::Size lastSize;
            cv::Mat lastPublished;
            std::optional<std::int64_t> mediaEpoch;
            std::optional<std::chrono::microseconds> lastMediaTime;
            std::vector<std::uint8_t> configuration;
            auto scrcpyHeader = ScrcpyFrameHeader::Undetermined;
            auto drain = [&]() -> int
                {
                    while (!stop.stop_requested())
                    {
                        int r = avcodec_receive_frame(ctx.get(), frame.get());
                        if (r < 0)
                            return r;
                        const auto received = Clock::now();
                        std::optional<std::chrono::microseconds> mediaTime;
                        if (timedScrcpy && frame->pts != AV_NOPTS_VALUE && frame->pts >= 0)
                        {
                            if (!mediaEpoch)
                                mediaEpoch = frame->pts;
                            const auto elapsed = std::chrono::microseconds(frame->pts - *mediaEpoch);
                            if (elapsed.count() < 0 || (lastMediaTime && elapsed <= *lastMediaTime))
                            {
                                av_frame_unref(frame.get());
                                ++decodedCount;
                                ++invalidPtsCount;
                                continue;
                            }
                            if (elapsed > std::chrono::duration_cast<std::chrono::microseconds>(
                                Clock::duration::max()))
                                return AVERROR_INVALIDDATA;
                            mediaTime = elapsed;
                        }

                        if (timedScrcpy && !mediaTime)
                        {
                            av_frame_unref(frame.get());
                            ++decodedCount;
                            ++invalidPtsCount;
                            continue;
                        }
                        const int width = frame->width;
                        const int height = frame->height;
                        if (width <= 0 || height <= 0)
                            return AVERROR_INVALIDDATA;

                        sws.reset(sws_getCachedContext(
                            sws.release(), width, height,
                            static_cast<AVPixelFormat>(frame->format),
                            width, height, AV_PIX_FMT_BGR24,
                            SWS_BILINEAR, nullptr, nullptr, nullptr));
                        if (!sws)
                            return AVERROR(ENOMEM);

                        // Allocate a fresh image: readers may still own the previous
                        // cv::Mat. Published images are immutable.
                        // libswscale's vectorized BGR writer needs a padded stride.
                        cv::Mat storage(height, static_cast<int>(cv::alignSize(width, 32)), CV_8UC3);
                        cv::Mat bgr = storage.colRange(0, width);
                        uint8_t* dst[] = { bgr.data, nullptr, nullptr, nullptr };
                        int stride[] = { static_cast<int>(bgr.step), 0, 0, 0 };
                        int rows = sws_scale(sws.get(), frame->data, frame->linesize,
                            0, height, dst, stride);
                        av_frame_unref(frame.get());
                        if (rows != height)
                            return AVERROR_INVALIDDATA;
                        ++decodedCount;

                        if (mediaTime)
                            lastMediaTime = mediaTime;
                        bool samePixels = bgr.size() == lastPublished.size();
                        for (int y = 0; samePixels && y < height; ++y)
                            samePixels = std::memcmp(bgr.ptr(y), lastPublished.ptr(y), width * bgr.elemSize()) == 0;
                        if (samePixels)
                        {
                            ++repeatedCount;
                            if (!calibrationOutput)
                                continue;
                        }
                        else
                            ++changedCount;
                        lastPublished = bgr;

                        if (bgr.size() != lastSize)
                        {
                            std::cout << "Decoded Resolution: " << width << " x "
                                << height << std::endl;
                            lastSize = bgr.size();
                        }

                        cv::Rect powerTable;
                        std::optional<float> power;
                        if (calibrationOutput)
                        {
                            {
                                std::lock_guard lock(mutex);
                                if (annotated.image.size() == bgr.size() && latestStats.pocketCount == 6 &&
                                    annotated.mediaTime && *mediaTime >= *annotated.mediaTime &&
                                    *mediaTime - *annotated.mediaTime <= std::chrono::milliseconds(200))
                                    powerTable = latestStats.tableRect;
                            }
                            if (!powerTable.empty())
                                power = TrajectoryPipeline::readShotPower(bgr, powerTable);
                        }

                        {
                            std::lock_guard lock(mutex);
                            latest.image = std::move(bgr);
                            latest.received = received;
                            latest.mediaTime = mediaTime;
                            ++latest.sequence;
                            if (calibrationOutput)
                                pendingStamps.push_back({latest.sequence, *mediaTime, samePixels, powerTable, power});
                        }
                        frameReady.notify_all();
                    }
                    return AVERROR_EXIT;
                };

            while (!stop.stop_requested())
            {
                ret = timedScrcpy ? readTimedScrcpyPacket(wire.get(), packet.get(), configuration, scrcpyHeader)
                    : av_read_frame(format.get(), packet.get());
                if (ret == AVERROR(EAGAIN))
                {
                    std::this_thread::sleep_for(std::chrono::milliseconds(1));
                    continue;
                }
                if (ret < 0)
                {
                    if (stop.stop_requested())
                        return 0;
                    if (ret == AVERROR_EOF)
                    {
                        // Flush delayed frames at a natural end of stream.
                        int r = avcodec_send_packet(ctx.get(), nullptr);
                        if (r == 0)
                            r = drain();
                        if (r < 0 && r != AVERROR_EOF && r != AVERROR(EAGAIN)
                            && !stop.stop_requested())
                        {
                            printError("Decoder flush failed", r);
                            return 1;
                        }
                        std::cout << "Stream ended.\n";
                        return 0;
                    }
                    printError("Read stream stopped", ret);
                    return 1;
                }

                if (!timedScrcpy && packet->stream_index != index)
                {
                    av_packet_unref(packet.get());
                    continue;
                }

                ret = avcodec_send_packet(ctx.get(), packet.get());
                if (ret == AVERROR(EAGAIN))
                {
                    int r = drain();
                    if (r == AVERROR(EAGAIN) && !stop.stop_requested())
                        ret = avcodec_send_packet(ctx.get(), packet.get());
                    else
                        ret = r;
                }
                av_packet_unref(packet.get());

                if (stop.stop_requested())
                    return 0;
                if (ret < 0)
                {
                    printError("Send packet failed", ret);
                    return 1;
                }

                ret = drain();
                if (stop.stop_requested() || ret == AVERROR_EOF)
                    return 0;
                if (ret < 0 && ret != AVERROR(EAGAIN))
                {
                    printError("Decode frame failed", ret);
                    return 1;
                }
            }
            return 0;
        };

    try
    {
        cv::namedWindow(liveWindow, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO);
        cv::namedWindow(analysisWindow, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO);
        cv::resizeWindow(liveWindow, 350, 790);
        cv::resizeWindow(analysisWindow, 350, 790);
        cv::moveWindow(liveWindow, 30, 40);
        cv::moveWindow(analysisWindow, 420, 40);

        std::unique_ptr<LivePhysicsCalibrator> calibration;
        if (calibrationOutput)
        {
            calibration = std::make_unique<LivePhysicsCalibrator>(calibrationOutput);
            std::cout << "Live physics calibration logging to " << calibrationOutput
                << "\nPortrait spin dial is automatic. Press S to select a custom spin dial."
                << "\nSpin label for next shot (match cue tip; 0 clears):"
                << "\n7 8 9\n4 5 6\n1 2 3\n";
        }

        std::jthread captureThread([&](std::stop_token stop)
            {
                try
                {
                    captureFailed = capture(stop) != 0;
                }
                catch (const std::exception& e)
                {
                    std::cerr << "Capture error: " << e.what() << '\n';
                    captureFailed = true;
                }
                catch (...)
                {
                    std::cerr << "Unknown capture error.\n";
                    captureFailed = true;
                }
                captureDone = true;
                frameReady.notify_all();
            });

        std::jthread analysisThread([&](std::stop_token stop)
            {
                try
                {
                    TrajectoryPipeline trajectoryPipeline(calibration.get());
                    std::uint64_t lastSequence = 0;
                    std::ofstream timing;
                    std::vector<CaptureStamp> stamps;
                    std::uint64_t lastFlush = 0;
                    if (calibration)
                    {
                        const auto dir = calibration->sessionDirectory() / "timing";
                        std::filesystem::create_directories(dir);
                        timing.exceptions(std::ios::badbit | std::ios::failbit);
                        timing.open(dir / "frames.csv");
                        timing.imbue(std::locale::classic());
                        timing << "sequence,capture_pts_us,same_pixels,queue_ms,analysis_ms,"
                            "cue_x_px,cue_y_px,local_cue_track,aim_valid,prediction_valid,analyzed,preview_side_spin,shot_power\n";
                    }

                    while (!stop.stop_requested())
                    {
                        Snapshot source;
                        std::uint64_t skipped = 0;
                        {
                            std::unique_lock<std::mutex> lock(mutex);
                            frameReady.wait_for(lock, std::chrono::milliseconds(25), [&]
                                {
                                    return stop.stop_requested() || captureDone.load()
                                        || latest.sequence != lastSequence;
                                });
                            if (stop.stop_requested())
                                break;
                            if (latest.sequence == lastSequence)
                            {
                                if (captureDone.load())
                                    break;
                                continue;
                            }
                            source = latest;
                            if (calibration)
                                stamps.swap(pendingStamps);
                            skipped = source.sequence - lastSequence - 1;
                            lastSequence = source.sequence;
                        }

                        for (const auto& stamp : stamps)
                            if (stamp.sequence != source.sequence && stamp.power)
                                calibration->observeSkippedPower(std::chrono::duration<double>(stamp.pts).count(),
                                    stamp.powerTable, *stamp.power);

                        // Analyze a private copy, never the live preview image.
                        const auto start = Clock::now();
                        cv::Mat output = source.image.clone();
                        auto stats = trajectoryPipeline.process(output, source.received, source.mediaTime);
                        double ms = std::chrono::duration<double, std::milli>(
                            Clock::now() - start).count();

                        if (calibration)
                        {
                            const double queueMs = std::chrono::duration<double, std::milli>(
                                start - source.received).count();
                            for (const auto& stamp : stamps)
                            {
                                timing << stamp.sequence << ',' << stamp.pts.count() << ',' << stamp.samePixels;
                                if (stamp.sequence != source.sequence)
                                {
                                    timing << ",,,,,,,,0,,";
                                    if (stamp.power)
                                        timing << *stamp.power;
                                    timing << '\n';
                                    continue;
                                }
                                timing << ',' << queueMs << ',' << ms << ',';
                                if (stats.measuredCue)
                                    timing << stats.measuredCue->x << ',' << stats.measuredCue->y;
                                else
                                    timing << ',';
                                timing << ',' << stats.localCueTrack << ',' << stats.aimValid << ','
                                    << stats.predictionValid << ",1,";
                                if (stats.predictionValid)
                                    timing << stats.previewSideSpin;
                                timing << ',';
                                if (stats.shotPower)
                                    timing << *stats.shotPower;
                                timing << '\n';
                            }
                            stamps.clear();
                            if (source.sequence - lastFlush >= 60)
                            {
                                timing.flush();
                                lastFlush = source.sequence;
                            }
                        }
                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            annotated.image = std::move(output);
                            annotated.sequence = source.sequence;
                            annotated.received = source.received;
                            annotated.mediaTime = source.mediaTime;
                            latestStats = stats;
                            if (stats.motion.contact)
                                latestContact = stats.motion.contact;
                            lastAnalysisMs = ms;
                            skippedAnalysisFrames += skipped;
                            ++analyzedCount;
                        }
                    }
                }
                catch (const std::exception& e)
                {
                    std::cerr << "Analysis error: " << e.what() << '\n';
                    analysisFailed = true;
                }
                catch (...)
                {
                    std::cerr << "Unknown analysis error.\n";
                    analysisFailed = true;
                }
            });

        // Only the main thread calls OpenCV HighGUI functions.
        std::uint64_t shownLive = 0, shownAnalysis = 0;
        std::optional<double> shownContact;
        std::uint64_t displayCount = 0;
        std::uint64_t lastDecoded = 0, lastAnalyzed = 0, lastDisplayed = 0;
        std::uint64_t lastPublishedSequence = 0, lastChanged = 0;
        std::optional<std::chrono::microseconds> previousMediaTime;
        auto fpsStart = Clock::now();

        while (true)
        {
            Snapshot live, result;
            LiveAnalysisStats stats;
            std::optional<ObservedCushionContact> contact;
            double analysisMs = 0.0;
            std::uint64_t skipped = 0;
            {
                std::lock_guard<std::mutex> lock(mutex);
                live = latest;
                result = annotated;
                stats = latestStats;
                contact = latestContact;
                analysisMs = lastAnalysisMs;
                skipped = skippedAnalysisFrames;
            }

            if (live.sequence != shownLive && !live.image.empty())
            {
                cv::imshow(liveWindow, live.image);
                shownLive = live.sequence;
                ++displayCount;
            }
            // The live window follows capture. Keep each completed analysis
            // visible in its own window on the exact frame it analyzed.
            if (result.sequence != shownAnalysis && !result.image.empty())
            {
                cv::imshow(analysisWindow, result.image);
                shownAnalysis = result.sequence;
            }

            if (contact && (!shownContact || *shownContact != contact->timestamp))
            {
                const auto& sample = contact->sample;
                const auto heading = [](const cv::Point2f& velocity)
                    { return std::atan2(velocity.y, velocity.x) * 180.0 / CV_PI; };
                std::cout << "Observed cushion at capture t=" << contact->timestamp
                    << " s | center: " << sample.impactPosition.x << ", " << sample.impactPosition.y
                    << " px | in: " << cv::norm(sample.incomingVelocity)
                    << " px/s @ " << heading(sample.incomingVelocity)
                    << " deg | out: " << cv::norm(sample.outgoingVelocity)
                    << " px/s @ " << heading(sample.outgoingVelocity) << " deg\n";
                shownContact = contact->timestamp;
            }

            auto now = Clock::now();
            double elapsed = std::chrono::duration<double>(now - fpsStart).count();
            if (elapsed >= 1.0)
            {
                auto decoded = decodedCount.load();
                auto analyzed = analyzedCount.load();
                const auto changed = changedCount.load();
                std::cout << "Decode FPS: " << (decoded - lastDecoded) / elapsed
                    << " | Changed image FPS: " << (changed - lastChanged) / elapsed
                    << " | Display FPS: " << (displayCount - lastDisplayed) / elapsed
                    << " | Analysis FPS: " << (analyzed - lastAnalyzed) / elapsed
                    << " | Total decoded: " << decoded
                    << " | Repeated pixels: " << repeatedCount.load()
                    << " | Invalid PTS: " << invalidPtsCount.load()
                    << " | Total analyzed: " << analyzed
                    << " | Skipped by analysis: " << skipped;
                if (live.mediaTime && previousMediaTime && *live.mediaTime > *previousMediaTime)
                {
                    const auto mediaSeconds =
                        std::chrono::duration<double>(*live.mediaTime - *previousMediaTime).count();
                    std::cout << " | Capture PTS FPS: "
                        << (live.sequence - lastPublishedSequence) / mediaSeconds;
                }
                std::cout << '\n';
                previousMediaTime = live.mediaTime;
                lastPublishedSequence = live.sequence;

                if (timedScrcpy && live.sequence != 0 && now - live.received >= std::chrono::seconds(1))
                {
                    const auto idle = std::chrono::duration<double>(now - live.received).count();
                    std::cout << "Waiting for a new source frame | Last received " << idle << " s ago\n";
                }
                else if (result.sequence != 0)
                {
                    // Result age on this host, measured from decode to the present.
                    double resultAge = std::chrono::duration<double, std::milli>(
                        now - result.received).count();
                    std::cout << "Analysis last: " << analysisMs
                        << " ms | Result age (host): " << resultAge
                        << " ms | Balls: ";
                    if (stats.localCueTrack)
                        std::cout << "cue track";
                    else
                        std::cout << stats.ballCount;
                    std::cout
                        << " | Pockets: " << stats.pocketCount
                        << " | Cue: " << stats.cueFound
                        << " | Aim: " << stats.aimValid
                        << " | Geometry: " << stats.geometryValid
                        << " | Prediction: " << stats.predictionValid;
                    if (stats.shotPower)
                        std::cout << " | Power: " << std::lround(100.0f * *stats.shotPower) << '%';
                    if (stats.predictionValid)
                        std::cout << " | Preview side spin: " << cvRound(100.0f * stats.previewSideSpin) << "%";
                    if (stats.motion.velocity)
                        std::cout << " | Cue speed: " << cv::norm(*stats.motion.velocity) << " px/s";
                    std::cout << '\n';
                }
                std::cout << std::flush;
                lastChanged = changed;
                lastDecoded = decoded;
                lastAnalyzed = analyzed;
                lastDisplayed = displayCount;
                fpsStart = now;
            }

            const int key = cv::waitKey(1);
            if (calibration && (key == 's' || key == 'S') && !live.image.empty())
            {
                // This frozen, scaled image is only used to choose the on-screen control.
                cv::Mat picker;
                double scale = std::min({1.0, 720.0 / live.image.cols, 800.0 / live.image.rows});
                cv::resize(live.image, picker, {}, scale, scale, cv::INTER_AREA);
                const char* title = "Box the white spin dial, then press Enter";
                const auto box = cv::selectROI(title, picker, false, false);
                cv::destroyWindow(title);
                if (!box.empty())
                {
                    const int spin = calibration->selectSpinIndicator(box, picker.size(), live.image);
                    if (spin)
                        std::cout << "Spin dial visible | Key: " << spin << '\n';
                    else
                        std::cout << "Spin box saved. No marker visible here; press S to reselect.\n";
                }
            }
            if (calibration && key >= '0' && key <= '9')
            {
                calibration->labelNextShot(key - '0');
                std::cout << "Next shot spin label: " << static_cast<char>(key) << '\n';
            }
            if (key == 27 ||
                cv::getWindowProperty(liveWindow, cv::WND_PROP_VISIBLE) < 1 ||
                cv::getWindowProperty(analysisWindow, cv::WND_PROP_VISIBLE) < 1 ||
                captureDone.load() || analysisFailed.load())
                break;
        }

        captureThread.request_stop();
        frameReady.notify_all();
        captureThread.join();
        // Drain the last training snapshot and its remaining timestamps after capture ends.
        if (!calibration)
            analysisThread.request_stop();
        frameReady.notify_all();
        analysisThread.join();
        cv::destroyAllWindows();
    }
    catch (const std::exception& e)
    {
        std::cerr << "Threaded preview error: " << e.what() << '\n';
        cv::destroyAllWindows();
        return 1;
    }

    std::cout << "Total decoded: " << decodedCount.load()
        << " | Total analyzed: " << analyzedCount.load() << std::endl;
    return (captureFailed.load() || analysisFailed.load() ||
        decodedCount.load() == 0) ? 1 : 0;
}

int main(int argc, char* argv[])
{
    if (argc > 1 && std::string_view(argv[1]) == "--validate-trajectories")
    {
        if (argc == 4 || argc == 6)
            return TrajectoryValidator::compareCsv(argv[2], argv[3],
                argc == 6 ? argv[4] : nullptr, argc == 6 ? argv[5] : nullptr);

        std::cerr << "Usage: PlatoVision --validate-trajectories predicted.csv observed.csv"
            " [max_endpoint_error_px max_direction_error_deg]\n";
        return 2;
    }

    if (argc > 1 && std::string_view(argv[1]) == "--analyze-cue-replays")
    {
        if (argc == 3)
            return TrajectoryErrorAnalyzer::analyzeCsv(argv[2]);
        if (argc == 5 && std::string_view(argv[3]) == "--live-profile")
        {
            const auto profile = LivePhysicsProfile::load(argv[4]);
            if (!profile)
            {
                std::cerr << "Invalid live calibration profile.\n";
                return 2;
            }
            return TrajectoryErrorAnalyzer::analyzeCsv(argv[2], profile.get());
        }
        std::cerr << "Usage: PlatoVision --analyze-cue-replays replay.csv [--live-profile path]\n";
        return 2;
    }

    if (argc == 4 && std::string_view(argv[1]) == "--scrcpy-timed" &&
        std::string_view(argv[2]) == "--live-calibrate")
        return runThreadedLivePreview(true, argv[3]);

    constexpr bool livePreviewTest = true;
    if (livePreviewTest)
        return runThreadedLivePreview(argc == 2 && std::string_view(argv[1]) == "--scrcpy-timed");

    std::cout << "FFmpeg Version: "
        << av_version_info() << std::endl;

    const AVCodec* decoder =
        avcodec_find_decoder(AV_CODEC_ID_H264);

    std::cout << "H264 Decoder: "
        << (decoder ? decoder->name : "NOT FOUND")
        << std::endl;
    AVFormatContext* testFormat = nullptr;


    const char* testPath = "tcp://127.0.0.1:27184";

    const AVInputFormat* inputFormat =
        av_find_input_format("h264");

    AVDictionary* options = nullptr;

    av_dict_set(&options, "rw_timeout", "10000000", 0);

    std::cout << "Connecting to live H264 stream..."
        << std::endl;

    int openResult = avformat_open_input(
        &testFormat,
        testPath,
        inputFormat,
        &options
    );

    av_dict_free(&options);

    if (openResult == 0)

    {
        if (avformat_find_stream_info(testFormat, nullptr) >= 0)
        {
            int index = av_find_best_stream(
                testFormat, AVMEDIA_TYPE_VIDEO,
                -1, -1, nullptr, 0);

            if (index >= 0)
            {
                auto* params = testFormat->streams[index]->codecpar;

                std::cout << "Original Video Resolution: "
                    << params->width << " x "
                    << params->height << std::endl;
                AVCodecContext* ctx = avcodec_alloc_context3(decoder);
                AVPacket* packet = av_packet_alloc();
                AVFrame* frame = av_frame_alloc();

                bool decoded = false;

                if (ctx && packet && frame &&
                    avcodec_parameters_to_context(ctx, params) >= 0 &&
                    avcodec_open2(ctx, decoder, nullptr) >= 0)
                {
                    while (av_read_frame(testFormat, packet) >= 0)
                    {
                        if (packet->stream_index == index)
                        {
                            if (avcodec_send_packet(ctx, packet) >= 0)
                            {
                                decoded = avcodec_receive_frame(ctx, frame) == 0;
                            }
                        }

                        av_packet_unref(packet);

                        if (decoded)
                            break;
                    }

                    if (!decoded && avcodec_send_packet(ctx, nullptr) >= 0)
                        decoded = avcodec_receive_frame(ctx, frame) == 0;

                    if (decoded)
                    {
                        cv::Mat bgr(frame->height, frame->width, CV_8UC3);

                        SwsContext* sws = sws_getContext(
                            frame->width,
                            frame->height,
                            static_cast<AVPixelFormat>(frame->format),
                            frame->width,
                            frame->height,
                            AV_PIX_FMT_BGR24,
                            SWS_BILINEAR,
                            nullptr, nullptr, nullptr
                        );

                        if (sws)
                        {
                            uint8_t* dst[] = { bgr.data, nullptr, nullptr, nullptr };
                            int stride[] = { static_cast<int>(bgr.step), 0, 0, 0 };

                            int rows = sws_scale(sws, frame->data, frame->linesize,
                                0, frame->height, dst, stride);

                            if (rows == frame->height)
                            {
                                bool saved = cv::imwrite(
                                    "C:/Users/User/Downloads/plato-live-frame.png", bgr);

                                std::cout << "Decoded Frame: "
                                    << bgr.cols << " x " << bgr.rows << std::endl;

                                std::cout << "Frame Saved: " << saved << std::endl;
                            }

                            sws_freeContext(sws);
                        }
                    }
                }

                if (!decoded)
                    std::cout << "Frame decoding failed" << std::endl;

                av_frame_free(&frame);
                av_packet_free(&packet);
                avcodec_free_context(&ctx);

            }
        }

        avformat_close_input(&testFormat);
    }
    else
    {

        char errorText[256] = {};

        av_strerror(openResult, errorText, sizeof(errorText));

        std::cerr << "FFmpeg Error Code: "
            << openResult << std::endl;

        std::cerr << "FFmpeg Error: "
            << errorText << std::endl;

        return 1;

    }

    return 0; // Temporary test
    TrajectoryPipeline trajectoryPipeline;
    try
    {
        winrt::init_apartment();

        if (!WGC::GraphicsCaptureSession::IsSupported())
        {
            std::cerr << "WGC is not supported!\n";
            return 1;
        }

        HWND hwnd = FindWindowW(
            nullptr, L"Infinix X6827");

        if (!hwnd)
        {
            std::cerr << "Phone window not found!\n";
            return 1;
        }

        winrt::com_ptr<ID3D11Device> device;
        winrt::com_ptr<ID3D11DeviceContext> context;

        winrt::check_hresult(D3D11CreateDevice(
            nullptr,
            D3D_DRIVER_TYPE_HARDWARE,
            nullptr,
            D3D11_CREATE_DEVICE_BGRA_SUPPORT,
            nullptr,
            0,
            D3D11_SDK_VERSION,
            device.put(),
            nullptr,
            context.put()
        ));

        auto dxgiDevice = device.as<IDXGIDevice>();

        winrt::com_ptr<::IInspectable> inspectable;

        winrt::check_hresult(
            CreateDirect3D11DeviceFromDXGIDevice(
                dxgiDevice.get(),
                inspectable.put()
            )
        );

        auto captureDevice =
            inspectable.as<WD3D::IDirect3DDevice>();

        auto factory = winrt::get_activation_factory<
            WGC::GraphicsCaptureItem,
            IGraphicsCaptureItemInterop>();

        WGC::GraphicsCaptureItem item{ nullptr };

        winrt::check_hresult(factory->CreateForWindow(
            hwnd,
            winrt::guid_of<WGC::GraphicsCaptureItem>(),
            winrt::put_abi(item)
        ));

        auto size = item.Size();

        auto pool =
            WGC::Direct3D11CaptureFramePool::CreateFreeThreaded(
                captureDevice,
                WDX::DirectXPixelFormat::B8G8R8A8UIntNormalized,
                2,
                size
            );

        auto session = pool.CreateCaptureSession(item);

        session.IsCursorCaptureEnabled(false);
        session.StartCapture();

        cv::namedWindow(
            "PlatoVision WGC",
            cv::WINDOW_NORMAL
        );

        cv::resizeWindow(
            "PlatoVision WGC", 350, 790);

        std::cout << "WGC Capture Started!\n";

        winrt::com_ptr<ID3D11Texture2D> staging;

        cv::Mat output;

        UINT stagingWidth = 0;
        UINT stagingHeight = 0;

        while (IsWindow(hwnd))
        {
            auto frame = pool.TryGetNextFrame();

            if (frame)
            {
                auto newSize = frame.ContentSize();

                if (newSize.Width <= 0 ||
                    newSize.Height <= 0)
                {
                    frame.Close();
                    Sleep(10);
                    continue;
                }

                if (newSize.Width != size.Width ||
                    newSize.Height != size.Height)
                {
                    frame.Close();

                    size = newSize;
                    staging = nullptr;

                    pool.Recreate(
                        captureDevice,
                        WDX::DirectXPixelFormat::
                        B8G8R8A8UIntNormalized,
                        2,
                        size
                    );

                    continue;
                }

                auto access = frame.Surface().as<
                    ::Windows::Graphics::DirectX::
                    Direct3D11::IDirect3DDxgiInterfaceAccess>();

                winrt::com_ptr<ID3D11Texture2D> texture;

                winrt::check_hresult(
                    access->GetInterface(
                        __uuidof(ID3D11Texture2D),
                        texture.put_void()
                    )
                );

                D3D11_TEXTURE2D_DESC desc{};
                texture->GetDesc(&desc);

                if (!staging ||
                    stagingWidth != desc.Width ||
                    stagingHeight != desc.Height)
                {
                    staging = nullptr;

                    stagingWidth = desc.Width;
                    stagingHeight = desc.Height;

                    desc.Usage = D3D11_USAGE_STAGING;
                    desc.BindFlags = 0;
                    desc.CPUAccessFlags =
                        D3D11_CPU_ACCESS_READ;
                    desc.MiscFlags = 0;

                    winrt::check_hresult(
                        device->CreateTexture2D(
                            &desc,
                            nullptr,
                            staging.put()
                        )
                    );
                }

                context->CopyResource(
                    staging.get(),
                    texture.get()
                );

                D3D11_MAPPED_SUBRESOURCE mapped{};

                winrt::check_hresult(context->Map(
                    staging.get(),
                    0,
                    D3D11_MAP_READ,
                    0,
                    &mapped
                ));

                try
                {
                    const int imageWidth = static_cast<int>(
                        (std::min)(
                            stagingWidth,
                            static_cast<UINT>(size.Width)
                            )
                        );

                    const int imageHeight = static_cast<int>(
                        (std::min)(
                            stagingHeight,
                            static_cast<UINT>(size.Height)
                            )
                        );

                    cv::Mat image(
                        imageHeight,
                        imageWidth,
                        CV_8UC4,
                        mapped.pData,
                        static_cast<size_t>(mapped.RowPitch)
                    );

                    cv::cvtColor(
                        image,
                        output,
                        cv::COLOR_BGRA2BGR
                    );
                }
                catch (...)
                {
                    context->Unmap(staging.get(), 0);
                    throw;
                }

                context->Unmap(staging.get(), 0);

                frame.Close();
                static cv::Size lastCaptureSize;

                if (output.size() != lastCaptureSize)
                {
                    std::cout << "Actual Capture Resolution: "
                        << output.cols << " x "
                        << output.rows << std::endl;

                    lastCaptureSize = output.size();
                }
                trajectoryPipeline.process(output);
                cv::imshow(
                    "PlatoVision WGC",
                    output
                );
            }

            if (cv::waitKey(1) == 27)
                break;

            if (cv::getWindowProperty(
                "PlatoVision WGC",
                cv::WND_PROP_VISIBLE) < 1)
                break;

            Sleep(1);
        }

        session.Close();
        pool.Close();

        cv::destroyAllWindows();

        return 0;
    }
    catch (const winrt::hresult_error& e)
    {
        std::wcerr << L"WGC Error: "
            << e.message().c_str()
            << std::endl;

        return 1;
    }
    catch (const std::exception& e)
    {
        std::cerr << "Error: "
            << e.what()
            << std::endl;

        return 1;
    }
}
