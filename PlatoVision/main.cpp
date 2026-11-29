#define NOMINMAX

#include <windows.h>
#include <d3d11.h>
#include <dxgi.h>
#include <iostream>
#include <chrono>
#include <memory>
#include <cerrno>
#include <atomic>
#include <thread>
#include <mutex>
#include <condition_variable>
#include <cstdint>
#include <optional>
#include <utility>

#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Graphics.Capture.h>
#include <winrt/Windows.Graphics.DirectX.h>
#include <winrt/Windows.Graphics.DirectX.Direct3D11.h>

#include <windows.graphics.capture.interop.h>
#include <windows.graphics.directx.direct3d11.interop.h>

#include <opencv2/opencv.hpp>
#include "BallDetector.h"
#include "PocketDetector.h"
#include "TableGeometry.h"
#include "CueDetector.h"
#include "AimDetector.h"
#include "PhysicsEngine.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libswscale/swscale.h>
}
#pragma comment(lib, "d3d11.lib")
#pragma comment(lib, "dxgi.lib")
#pragma comment(lib, "windowsapp.lib")
#pragma comment(lib, "user32.lib")

namespace WGC = winrt::Windows::Graphics::Capture;
namespace WDX = winrt::Windows::Graphics::DirectX;
namespace WD3D = winrt::Windows::Graphics::DirectX::Direct3D11;

// Live analysis uses the same detectors and drawing logic as the original WGC path.
// No game-physics constants or detector thresholds are changed in this test.
struct LiveAnalysisStats
{
    cv::Rect tableRect{};
    std::size_t ballCount = 0;
    std::size_t pocketCount = 0;
    bool cueFound = false;
    bool aimValid = false;
    float aimConfidence = 0.0f;
    bool geometryValid = false;
    bool predictionValid = false;
};

static std::optional<float> readShotPower(
    const cv::Mat& frame,
    const cv::Rect2f& bounds)
{
    if (frame.type() != CV_8UC3 || bounds.width <= 0 || bounds.height <= 0)
        return std::nullopt;

    // Positions relative to the calibrated cushion bounds in the reference capture.
    constexpr int barRows = 308;
    const float centerX = bounds.x - 76.0f / 298.0f * bounds.width;
    const float topY = bounds.y + 302.0f / 602.0f * bounds.height;
    const float scaleY = bounds.height / 602.0f;
    const float scaleX = bounds.width / 298.0f;
    const int left = cvRound(centerX - 3.0f * scaleX);
    const int right = cvRound(centerX + 3.0f * scaleX);
    if (left < 0 || right >= frame.cols || cvRound(topY) < 0 ||
        cvRound(topY + (barRows - 1) * scaleY) >= frame.rows)
        return std::nullopt;

    int litRows = 0;
    int markerStart = -1;
    int markerRun = 0;
    for (int row = 0; row < barRows; ++row)
    {
        const auto* pixels = frame.ptr<cv::Vec3b>(cvRound(topY + row * scaleY));
        int litPixels = 0;
        bool markerPixel = false;
        for (int x = left; x <= right; ++x)
        {
            const auto& pixel = pixels[x];
            litPixels += pixel[2] > 170;
            markerPixel |= pixel[0] > 120 && pixel[2] > 155;
        }
        litRows += litPixels * 2 >= right - left + 1;

        markerRun = markerPixel && row >= 30 ? markerRun + 1 : 0;
        if (markerRun == 3 && markerStart < 0)
            markerStart = row - 2;
    }

    if (litRows < 190 || markerStart < 0)
        return std::nullopt;

    return static_cast<float>(markerStart) / (barRows - 1);
}

static LiveAnalysisStats analyzeLiveFrame(
    cv::Mat& output,
    BallDetector& ballDetector,
    PocketDetector& pocketDetector,
    TableGeometry& tableGeometry,
    AimDetector& aimDetector,
    PhysicsEngine& physicsEngine)
{
    LiveAnalysisStats stats;
    cv::Mat hsv;
    cv::cvtColor(output, hsv, cv::COLOR_BGR2HSV);

    cv::Mat greenMask;

    cv::inRange(
        hsv,
        cv::Scalar(35, 50, 40),
        cv::Scalar(90, 255, 255),
        greenMask
    );
    std::vector<std::vector<cv::Point>> contours;

    cv::findContours(
        greenMask,
        contours,
        cv::RETR_EXTERNAL,
        cv::CHAIN_APPROX_SIMPLE
    );

    double maxArea = 0;
    cv::Rect tableRect;

    for (const auto& contour : contours)
    {
        double area = cv::contourArea(contour);

        if (area > maxArea)
        {
            maxArea = area;
            tableRect = cv::boundingRect(contour);
        }
    }

    if (maxArea > 1000)
    {
        const cv::Mat cleanFrame = output.clone();
        cv::rectangle(
            output,
            tableRect,
            cv::Scalar(0, 0, 255),
            2
        );
        auto balls = ballDetector.detect(cleanFrame, tableRect);
        auto pockets = pocketDetector.detect(cleanFrame, tableRect);
        stats.tableRect = tableRect;
        stats.ballCount = balls.size();
        stats.pocketCount = pockets.size();
        float ballRadius = 0.0f;

        cv::Point2f cueBallCenter;
        bool cueBallFound = false;

        for (const auto& ball : balls)
        {
            if (ball.isCueBall)
            {
                ballRadius = ball.radius;
                cueBallCenter = ball.center;
                cueBallFound = true;
                break;
            }
        }
        stats.cueFound = cueBallFound;
        static int calibrationCounter = 0;

        if (cueBallFound && ++calibrationCounter % 30 == 0)
        {
            std::cout
                << "[Calibration]"
                << " | Left: " << tableRect.x
                << " | Right: " << tableRect.x + tableRect.width
                << " | Top: " << tableRect.y
                << " | Bottom: " << tableRect.y + tableRect.height
                << " | Ball radius: " << ballRadius
                << std::endl;
        }
        DetectedAim aim;

        if (cueBallFound && ballRadius > 0.0f)
        {
            aim = aimDetector.detect(
                cleanFrame,
                tableRect,
                cueBallCenter,
                ballRadius
            );
        }
        if (aim.valid)
        {
            cv::line(
                output,
                aim.start,
                aim.end,
                cv::Scalar(0, 0, 255),
                2,
                cv::LINE_AA
            );
        }
        stats.aimValid = aim.valid;
        stats.aimConfidence = aim.confidence;
        TableModel tableModel = tableGeometry.build(
            tableRect,
            pockets,
            ballRadius
        );

        stats.geometryValid = tableModel.valid;
        PhysicsResult prediction;

        if (tableModel.valid && aim.valid && cueBallFound)
        {
            prediction = physicsEngine.predict(
                tableModel,
                balls,
                aim,
                readShotPower(cleanFrame, tableModel.bounds)
            );
        }

        stats.predictionValid = prediction.valid;
        if (prediction.valid)
        {
            // Cue ball trajectory
            for (const auto& segment : prediction.cuePath)
            {
                cv::line(
                    output,
                    segment.start,
                    segment.end,
                    cv::Scalar(255, 255, 255),
                    2,
                    cv::LINE_AA
                );
            }

            // Object ball trajectory
            for (const auto& segment : prediction.objectPath)
            {
                cv::line(
                    output,
                    segment.start,
                    segment.end,
                    cv::Scalar(0, 255, 0),
                    2,
                    cv::LINE_AA
                );
            }

            // First collision position
            if (prediction.firstCollision.valid)
            {
                cv::circle(
                    output,
                    prediction.firstCollision.position,
                    4,
                    cv::Scalar(0, 165, 255),
                    -1,
                    cv::LINE_AA
                );
            }

            // Ghost ball
            if (prediction.ghostBallValid)
            {
                cv::circle(
                    output,
                    prediction.ghostBall,
                    cvRound(ballRadius),
                    cv::Scalar(255, 0, 255),
                    1,
                    cv::LINE_AA
                );
            }
        }

        for (const auto& pocket : pockets)
        {
            cv::circle(
                output,
                cv::Point(
                    cvRound(pocket.center.x),
                    cvRound(pocket.center.y)
                ),
                cvRound(pocket.radius),
                cv::Scalar(255, 0, 255),
                2
            );
        }
        for (const auto& ball : balls)
        {
            cv::Point center(
                cvRound(ball.center.x),
                cvRound(ball.center.y)
            );

            cv::circle(
                output,
                center,
                cvRound(ball.radius),
                ball.isCueBall
                ? cv::Scalar(255, 255, 0)
                : cv::Scalar(0, 255, 255),
                2
            );

            cv::circle(
                output,
                center,
                2,
                cv::Scalar(0, 0, 255),
                -1
            );
        }
    }
    return stats;
}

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
    BallDetector ballDetector;
    PocketDetector pocketDetector;
    TableGeometry tableGeometry;
    AimDetector aimDetector;
    PhysicsEngine physicsEngine;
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
                        stats = analyzeLiveFrame(bgr, ballDetector, pocketDetector,
                            tableGeometry, aimDetector, physicsEngine);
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


// Diagnostic stage: independent capture, analysis and UI.
// The original runLivePreview() and all detector/physics code remain unchanged.
static int runThreadedLivePreview()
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
    };

    std::mutex mutex;
    std::condition_variable frameReady;
    Snapshot latest;
    Snapshot annotated;
    LiveAnalysisStats latestStats;
    double lastAnalysisMs = 0.0;
    std::atomic<std::uint64_t> decodedCount{ 0 };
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

            AVFormatContext* rawFormat = avformat_alloc_context();
            if (!rawFormat)
                return 1;

            // Interrupt a blocking FFmpeg read when the UI requests shutdown.
            rawFormat->interrupt_callback.callback = [](void* opaque) -> int
                {
                    return static_cast<std::stop_token*>(opaque)->stop_requested() ? 1 : 0;
                };
            rawFormat->interrupt_callback.opaque = &stop;

            std::cout << "FFmpeg Version: " << av_version_info()
                << "\nConnecting to live H264 stream (threaded)...\n"
                << std::flush;

            // No fixed read timeout: scrcpy may stop sending new frames when
            // the screen is static. The interrupt callback handles UI shutdown.
            int ret = avformat_open_input(&rawFormat, url, input, nullptr);
            if (ret < 0)
            {
                if (!stop.stop_requested())
                    printError("Open stream failed", ret);
                return stop.stop_requested() ? 0 : 1;
            }

            auto closeFormat = [](AVFormatContext* p) { avformat_close_input(&p); };
            auto closeCodec = [](AVCodecContext* p) { avcodec_free_context(&p); };
            auto freePacket = [](AVPacket* p) { av_packet_free(&p); };
            auto freeFrame = [](AVFrame* p) { av_frame_free(&p); };
            std::unique_ptr<AVFormatContext, decltype(closeFormat)> format(rawFormat, closeFormat);

            ret = avformat_find_stream_info(format.get(), nullptr);
            if (ret < 0)
            {
                if (!stop.stop_requested())
                    printError("Stream info failed", ret);
                return stop.stop_requested() ? 0 : 1;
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
                return 1;

            ret = avcodec_parameters_to_context(ctx.get(), format->streams[index]->codecpar);
            if (ret < 0)
            {
                printError("Codec parameters failed", ret);
                return 1;
            }

            // Keep the existing software decode path for this isolation test.
            ret = avcodec_open2(ctx.get(), decoder, nullptr);
            if (ret < 0)
            {
                printError("Decoder open failed", ret);
                return 1;
            }

            cv::Size lastSize;
            auto drain = [&]() -> int
                {
                    while (!stop.stop_requested())
                    {
                        int r = avcodec_receive_frame(ctx.get(), frame.get());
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

                        // Allocate a fresh image: readers may still own the previous
                        // cv::Mat. Published images are immutable.
                        cv::Mat bgr(height, width, CV_8UC3);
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

                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            latest.image = std::move(bgr);
                            latest.received = Clock::now();
                            ++latest.sequence;
                            ++decodedCount;
                        }
                        frameReady.notify_one();
                    }
                    return AVERROR_EXIT;
                };

            while (!stop.stop_requested())
            {
                ret = av_read_frame(format.get(), packet.get());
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

                if (packet->stream_index != index)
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
                    BallDetector ballDetector;
                    PocketDetector pocketDetector;
                    TableGeometry tableGeometry;
                    AimDetector aimDetector;
                    PhysicsEngine physicsEngine;
                    std::uint64_t lastSequence = 0;

                    while (!stop.stop_requested())
                    {
                        Snapshot source;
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
                            lastSequence = source.sequence;
                        }

                        // Analyze a private copy, never the live preview image.
                        const auto start = Clock::now();
                        cv::Mat output = source.image.clone();
                        auto stats = analyzeLiveFrame(output, ballDetector, pocketDetector,
                            tableGeometry, aimDetector, physicsEngine);
                        double ms = std::chrono::duration<double, std::milli>(
                            Clock::now() - start).count();

                        {
                            std::lock_guard<std::mutex> lock(mutex);
                            annotated.image = std::move(output);
                            annotated.sequence = source.sequence;
                            annotated.received = source.received;
                            latestStats = stats;
                            lastAnalysisMs = ms;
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
        std::uint64_t displayCount = 0;
        std::uint64_t lastDecoded = 0, lastAnalyzed = 0, lastDisplayed = 0;
        auto fpsStart = Clock::now();

        while (true)
        {
            Snapshot live, result;
            LiveAnalysisStats stats;
            double analysisMs = 0.0;
            {
                std::lock_guard<std::mutex> lock(mutex);
                live = latest;
                result = annotated;
                stats = latestStats;
                analysisMs = lastAnalysisMs;
            }

            if (live.sequence != shownLive && !live.image.empty())
            {
                cv::imshow(liveWindow, live.image);
                shownLive = live.sequence;
                ++displayCount;
            }
            if (result.sequence != shownAnalysis && !result.image.empty())
            {
                cv::imshow(analysisWindow, result.image);
                shownAnalysis = result.sequence;
            }

            auto now = Clock::now();
            double elapsed = std::chrono::duration<double>(now - fpsStart).count();
            if (elapsed >= 1.0)
            {
                auto decoded = decodedCount.load();
                auto analyzed = analyzedCount.load();
                std::cout << "Decode FPS: " << (decoded - lastDecoded) / elapsed
                    << " | Display FPS: " << (displayCount - lastDisplayed) / elapsed
                    << " | Analysis FPS: " << (analyzed - lastAnalyzed) / elapsed
                    << " | Total decoded: " << decoded
                    << " | Total analyzed: " << analyzed << '\n';

                if (result.sequence != 0)
                {
                    // This is time since local BGR publication, NOT USB or
                    // phone-to-screen latency. It also grows on a static scene.
                    double resultAge = std::chrono::duration<double, std::milli>(
                        now - result.received).count();
                    std::cout << "Analysis last: " << analysisMs
                        << " ms | Result age (host): " << resultAge
                        << " ms | Balls: " << stats.ballCount
                        << " | Pockets: " << stats.pocketCount
                        << " | Cue: " << stats.cueFound
                        << " | Aim: " << stats.aimValid
                        << " | Geometry: " << stats.geometryValid
                        << " | Prediction: " << stats.predictionValid << '\n';
                }
                std::cout << std::flush;
                lastDecoded = decoded;
                lastAnalyzed = analyzed;
                lastDisplayed = displayCount;
                fpsStart = now;
            }

            if (cv::waitKey(1) == 27 ||
                cv::getWindowProperty(liveWindow, cv::WND_PROP_VISIBLE) < 1 ||
                cv::getWindowProperty(analysisWindow, cv::WND_PROP_VISIBLE) < 1 ||
                captureDone.load() || analysisFailed.load())
                break;
        }

        captureThread.request_stop();
        analysisThread.request_stop();
        frameReady.notify_all();
        captureThread.join();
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

int main()
{
    constexpr bool livePreviewTest = true;
    if (livePreviewTest)
        return runThreadedLivePreview();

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
    BallDetector ballDetector;
    PocketDetector pocketDetector;
    TableGeometry tableGeometry;
    AimDetector aimDetector;
    PhysicsEngine physicsEngine;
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
                cv::Mat hsv;
                cv::cvtColor(output, hsv, cv::COLOR_BGR2HSV);

                cv::Mat greenMask;

                cv::inRange(
                    hsv,
                    cv::Scalar(35, 50, 40),
                    cv::Scalar(90, 255, 255),
                    greenMask
                );
                std::vector<std::vector<cv::Point>> contours;

                cv::findContours(
                    greenMask,
                    contours,
                    cv::RETR_EXTERNAL,
                    cv::CHAIN_APPROX_SIMPLE
                );

                double maxArea = 0;
                cv::Rect tableRect;

                for (const auto& contour : contours)
                {
                    double area = cv::contourArea(contour);

                    if (area > maxArea)
                    {
                        maxArea = area;
                        tableRect = cv::boundingRect(contour);
                    }
                }

                if (maxArea > 1000)
                {
                    const cv::Mat cleanFrame = output.clone();
                    cv::rectangle(
                        output,
                        tableRect,
                        cv::Scalar(0, 0, 255),
                        2
                    );
                    static cv::Rect lastRect;

                    auto balls = ballDetector.detect(cleanFrame, tableRect);
                    auto pockets = pocketDetector.detect(cleanFrame, tableRect);
                    float ballRadius = 0.0f;

                    cv::Point2f cueBallCenter;
                    bool cueBallFound = false;

                    for (const auto& ball : balls)
                    {
                        if (ball.isCueBall)
                        {
                            ballRadius = ball.radius;
                            cueBallCenter = ball.center;
                            cueBallFound = true;
                            break;
                        }
                    }
                    DetectedAim aim;

                    if (cueBallFound && ballRadius > 0.0f)
                    {
                        aim = aimDetector.detect(
                            cleanFrame,
                            tableRect,
                            cueBallCenter,
                            ballRadius
                        );
                    }
                    if (aim.valid)
                    {
                        cv::line(
                            output,
                            aim.start,
                            aim.end,
                            cv::Scalar(0, 0, 255),
                            2,
                            cv::LINE_AA
                        );
                    }
                    static int aimDebugCounter = 0;

                    if (++aimDebugCounter % 30 == 0)
                    {
                        std::cout
                            << "Aim Valid: " << aim.valid
                            << " | Angle: " << aim.angle
                            << " | Confidence: " << aim.confidence
                            << std::endl;
                    }
                    TableModel tableModel = tableGeometry.build(
                        tableRect,
                        pockets,
                        ballRadius
                    );

                    PhysicsResult prediction;

                    if (tableModel.valid && aim.valid && cueBallFound)
                    {
                        prediction = physicsEngine.predict(
                            tableModel,
                            balls,
                            aim,
                            readShotPower(cleanFrame, tableModel.bounds)
                        );
                    }

                    if (prediction.valid)
                    {
                        // Cue ball trajectory
                        for (const auto& segment : prediction.cuePath)
                        {
                            cv::line(
                                output,
                                segment.start,
                                segment.end,
                                cv::Scalar(255, 255, 255),
                                2,
                                cv::LINE_AA
                            );
                        }

                        // Object ball trajectory
                        for (const auto& segment : prediction.objectPath)
                        {
                            cv::line(
                                output,
                                segment.start,
                                segment.end,
                                cv::Scalar(0, 255, 0),
                                2,
                                cv::LINE_AA
                            );
                        }

                        // First collision position
                        if (prediction.firstCollision.valid)
                        {
                            cv::circle(
                                output,
                                prediction.firstCollision.position,
                                4,
                                cv::Scalar(0, 165, 255),
                                -1,
                                cv::LINE_AA
                            );
                        }

                        // Ghost ball
                        if (prediction.ghostBallValid)
                        {
                            cv::circle(
                                output,
                                prediction.ghostBall,
                                cvRound(ballRadius),
                                cv::Scalar(255, 0, 255),
                                1,
                                cv::LINE_AA
                            );
                        }
                    }

                    for (const auto& pocket : pockets)
                    {
                        cv::circle(
                            output,
                            cv::Point(
                                cvRound(pocket.center.x),
                                cvRound(pocket.center.y)
                            ),
                            cvRound(pocket.radius),
                            cv::Scalar(255, 0, 255),
                            2
                        );
                    }
                    for (const auto& ball : balls)
                    {
                        cv::Point center(
                            cvRound(ball.center.x),
                            cvRound(ball.center.y)
                        );

                        cv::circle(
                            output,
                            center,
                            cvRound(ball.radius),
                            ball.isCueBall
                            ? cv::Scalar(255, 255, 0)
                            : cv::Scalar(0, 255, 255),
                            2
                        );

                        cv::circle(
                            output,
                            center,
                            2,
                            cv::Scalar(0, 0, 255),
                            -1
                        );
                    }
                    if (tableRect != lastRect)
                    {
                        std::cout
                            << "Table X: " << tableRect.x
                            << " | Y: " << tableRect.y
                            << " | Width: " << tableRect.width
                            << " | Height: " << tableRect.height
                            << std::endl;

                        lastRect = tableRect;
                    }
                }
                cv::imshow("Table Detection", greenMask);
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