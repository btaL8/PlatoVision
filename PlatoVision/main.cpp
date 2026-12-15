#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <fstream>
#include <locale>
#include <cstdint>
#include <cstring>
#include <iostream>
#include <memory>
#include <mutex>
#include <optional>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

#include <opencv2/opencv.hpp>
#include "TrajectoryPipeline.h"
#include "LiveLearning.h"
#include "TrajectoryValidator.h"
#include "TrajectoryErrorAnalyzer.h"
#include "LivePhysicsCalibrator.h"
#include "ShotCoverage.h"
#include "StreamRecorder.h"
#include "StrokePredictions.h"
#include "VideoReplay.h"
extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/error.h>
#include <libavutil/intreadwrite.h>
#include <libswscale/swscale.h>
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

// The live values over the top of one half of the window: the shot, its last
// rail against the law and what play has taught, and the learning so far. With
// lines played in the game's own steps nothing is learned: the rail as
// measured, and the chance of the pot at the charge now held.
static void drawLivePanel(cv::Mat& half, const LiveLearningView& view, bool gameSteps, const PowerAdvice& advice)
{
    const double scale = half.cols / 720.0;
    const int line = std::max(14, cvRound(30 * scale));
    const auto percent = [](double v) { return std::to_string(std::lround(100.0 * v)) + "%"; };
    const auto fixed = [](double v, int digits)
        {
            char text[32];
            std::snprintf(text, sizeof text, "%+.*f", digits, v);
            return std::string(text);
        };
    const auto plain = [](double v, int digits)
        {
            char text[32];
            std::snprintf(text, sizeof text, "%.*f", digits, v);
            return std::string(text);
        };

    std::vector<std::pair<std::string, cv::Scalar>> rows;
    const cv::Scalar white(255, 255, 255), green(120, 230, 120), amber(80, 200, 255), grey(190, 190, 190);
    rows.push_back({(view.moving ? "Shot " + std::to_string(view.shot) + " moving" : std::string("Aiming"))
        + "  Power " + (view.power ? percent(*view.power) : std::string("--"))
        + "  Spin " + fixed(view.spin, 2), white});
    if (view.moving || view.shot > 0)
        rows.push_back({"Speed " + plain(view.speed, 2) + " H/s  Travel " + plain(view.travelled, 2)
            + " H  Rails " + std::to_string(view.contactsThisShot) + (view.afterBall ? "  ball hit" : "")
            + "  Turn " + turnName(view.turn), white});
    if (view.lastContact)
    {
        const auto& c = *view.lastContact;
        rows.push_back({"Rail " + std::to_string(c.index + 1) + " " + c.rail + "  in " + plain(c.angleIn, 1)
            + "  out " + fixed(c.measured, 1) + "  speed kept " + percent(c.speedKept), white});
        if (gameSteps)
            ;
        else if (view.turn != TurnOwner::Mine)
            rows.push_back({std::string("turn ") + turnName(view.turn) + ": not learned", grey});
        else if (c.afterBall)
            rows.push_back({"after a ball: not learned", grey});
        else if (c.firstRailMissed)
            rows.push_back({"first rail not seen: not learned", grey});
        else
            rows.push_back({"law " + fixed(c.law, 1) + " (" + fixed(c.measured - c.law, 1) + ")  learned "
                + fixed(c.learned, 1) + " (" + fixed(c.measured - c.learned, 1) + ")",
                std::abs(c.measured - c.learned) <= std::abs(c.measured - c.law) ? green : amber});
    }
    if (gameSteps)
    {
        if (!view.moving && advice.valid && advice.current.chance >= 0.0f)
            rows.push_back({"Pot chance " + percent(advice.current.chance)
                + (advice.best ? "  best charge " + percent(*advice.best) : std::string()),
                advice.current.chance >= PowerAdvisor::confidentChance ? green : amber});
        if (!view.moving && advice.valid)
            rows.push_back({"Line holds " + percent(advice.steady), advice.steady >= 0.8f ? green : amber});
        rows.push_back({"Lines: the game's own steps", grey});
    }
    else
        rows.push_back({view.learnedContacts == 0 ? std::string("Learning: waiting for clean rail contacts")
        : "Learning " + std::to_string(view.learnedContacts) + " rails: law " + plain(view.lawError, 2)
            + " -> learned " + plain(view.learnedError, 2) + " deg, " + std::to_string(view.activeCells) + " cells",
        view.learnedError <= view.lawError ? green : amber});

    const int height = line * static_cast<int>(rows.size()) + line / 2;
    cv::Mat band = half(cv::Rect(0, 0, half.cols, std::min(height, half.rows)));
    band *= 0.35;
    const double font = 0.62 * scale;
    const int thickness = std::max(1, cvRound(1.6 * scale));
    for (std::size_t i = 0; i < rows.size(); ++i)
        cv::putText(half, rows[i].first, {cvRound(10 * scale), line * static_cast<int>(i + 1)},
            cv::FONT_HERSHEY_SIMPLEX, font, rows[i].second, thickness, cv::LINE_AA);
}

// The size of one half of the window's image area for a frame of `frame`
// size: the window's current height (790 before it is shown or when it
// reports none), never larger than the frame, at the frame's aspect.
static cv::Size displayHalfSize(const char* window, cv::Size frame)
{
    int height = 790;
    try
    {
        const cv::Rect area = cv::getWindowImageRect(window);
        if (area.height > 0)
            height = area.height;
    }
    catch (const cv::Exception&)
    {
    }
    height = std::clamp(height, std::min(240, frame.height), frame.height);
    const int width = std::max(1, cvRound(frame.width * static_cast<double>(height) / frame.height));
    return {width, height};
}

// Independent capture, analysis and UI.
static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutput = nullptr,
    const char* recordingPath = nullptr)
{
    using Clock = std::chrono::steady_clock;
    // One window: the analyzed frame with the drawn lines on the left, the
    // live frame with nothing drawn on the right, the live values over both.
    constexpr const char* window = "PlatoVision";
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
    LiveLearningView latestLearning;
    std::atomic<bool> resetLearning{ false };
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

            // Owned by this thread. Its destructor finishes the file.
            std::unique_ptr<StreamRecorder> recorder;
            if (recordingPath)
                recorder = std::make_unique<StreamRecorder>(recordingPath);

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
                        if (recorder)
                            recorder->setFrameSize(width, height);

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

                if (recorder)
                    recorder->add(packet.get());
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
        cv::namedWindow(window, cv::WINDOW_NORMAL | cv::WINDOW_KEEPRATIO);
        cv::resizeWindow(window, 700, 790);
        cv::moveWindow(window, 30, 40);
        std::cout << "Left: lines and live values. Right: the clean game and live values."
            << "\nLines are played in the game's own steps on the recorded table shape; on another shape every clean rail contact teaches the next rebound (R forgets it).\n";

        std::unique_ptr<LivePhysicsCalibrator> calibration;
        int matchInRun = 1;
        if (calibrationOutput)
        {
            const std::string source = recordingPath
                ? "live recording=" + std::filesystem::path(recordingPath).filename().string() : "live";
            calibration = std::make_unique<LivePhysicsCalibrator>(calibrationOutput, source);
            std::cout << "Live physics calibration logging to " << calibrationOutput
                << "\nPortrait spin dial is automatic. Press S to select a custom spin dial."
                << "\nPress N when a match ends and the next one starts (each run is its own match too)."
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
                    // Each shot's rail contacts teach the next shot's rebounds.
                    LiveShotLearner learner;
                    trajectoryPipeline.setReboundLearning(&learner.rebounds());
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
                            "cue_x_px,cue_y_px,local_cue_track,aim_valid,prediction_valid,analyzed,preview_side_spin,shot_power,turn\n";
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
                        if (resetLearning.exchange(false))
                            learner.reset();
                        auto stats = trajectoryPipeline.process(output, source.received, source.mediaTime);
                        learner.observe(stats, source.mediaTime);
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
                                    timing << ',';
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
                                // The player bar: mine, other, or none (no ring).
                                timing << ',' << (stats.turn == TurnOwner::Unknown ? "none" : turnName(stats.turn));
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
                            latestLearning = learner.view();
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
        cv::Mat scaledLines;
        std::uint64_t scaledAnalysis = 0;
        std::uint64_t lastDecoded = 0, lastAnalyzed = 0, lastDisplayed = 0;
        std::uint64_t lastPublishedSequence = 0, lastChanged = 0;
        std::optional<std::chrono::microseconds> previousMediaTime;
        auto fpsStart = Clock::now();

        while (true)
        {
            Snapshot live, result;
            LiveAnalysisStats stats;
            LiveLearningView learning;
            std::optional<ObservedCushionContact> contact;
            double analysisMs = 0.0;
            std::uint64_t skipped = 0;
            {
                std::lock_guard<std::mutex> lock(mutex);
                live = latest;
                result = annotated;
                stats = latestStats;
                learning = latestLearning;
                contact = latestContact;
                analysisMs = lastAnalysisMs;
                skipped = skippedAnalysisFrames;
            }

            // The right half follows capture; the left keeps each completed
            // analysis on the exact frame it analyzed. Both halves are copied
            // into one new image, so nothing is drawn on the frames the
            // analysis reads.
            if ((live.sequence != shownLive || result.sequence != shownAnalysis) && !live.image.empty())
            {
                // Both halves are scaled to the height the window shows before
                // they are joined, instead of joining two full phone frames
                // (2160 x 2460) and leaving the window to shrink them: on an
                // idle laptop a displayed frame took 19.3 ms that way and
                // 15.7 ms this way, with imshow itself 4.0 ms -> 0.3 ms. In
                // live play the display ran near 27 FPS against analysis near
                // 38. INTER_AREA keeps one-pixel overlay lines visible; the
                // analyzed half is scaled once per result.
                const cv::Size half = displayHalfSize(window, live.image.size());
                const bool linesMatch = result.image.size() == live.image.size();
                if (!linesMatch || result.sequence != scaledAnalysis || scaledLines.size() != half)
                {
                    cv::resize(linesMatch ? result.image : live.image, scaledLines, half, 0, 0, cv::INTER_AREA);
                    scaledAnalysis = linesMatch ? result.sequence : 0;
                }
                cv::Mat scaledLive;
                cv::resize(live.image, scaledLive, half, 0, 0, cv::INTER_AREA);
                cv::Mat view;
                cv::hconcat(scaledLines, scaledLive, view);
                auto left = view(cv::Rect(0, 0, half.width, half.height));
                auto right = view(cv::Rect(half.width, 0, half.width, half.height));
                drawLivePanel(left, learning, stats.gameSteps, stats.powerAdvice);
                drawLivePanel(right, learning, stats.gameSteps, stats.powerAdvice);
                cv::line(view, {half.width, 0}, {half.width, view.rows - 1}, {40, 40, 40}, 2);
                cv::imshow(window, view);
                if (live.sequence != shownLive)
                    ++displayCount;
                shownLive = live.sequence;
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
            if (calibration && (key == 'n' || key == 'N'))
            {
                calibration->startNewMatch();
                std::cout << "Match " << matchInRun++ << " of this run ended; its folder is written "
                    "when PlatoVision closes.\n";
            }
            if (key == 'r' || key == 'R')
            {
                resetLearning = true;
                std::cout << "Learning cleared: the next shots are drawn with the plain law.\n";
            }
            if (key == 27 ||
                cv::getWindowProperty(window, cv::WND_PROP_VISIBLE) < 1 ||
                captureDone.load() || analysisFailed.load())
            {
                if (calibration)
                    calibration->setEndReason(analysisFailed.load() ? "analysis-failed" :
                        !captureDone.load() ? "user" : captureFailed.load() ? "stream-lost" : "stream-ended");
                break;
            }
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

static void printUsage()
{
    std::cerr << "Usage:\n"
        "  PlatoVision                         live preview of a raw H.264 stream on tcp://127.0.0.1:27184\n"
        "  PlatoVision --scrcpy-timed          live preview using scrcpy capture timestamps\n"
        "  PlatoVision --scrcpy-timed --live-calibrate <directory>\n"
        "  Add --record <file.mp4> to a live mode to save the received video without re-encoding.\n"
        "  PlatoVision --validate-trajectories predicted.csv observed.csv"
        " [max_endpoint_error_px max_direction_error_deg]\n"
        "  PlatoVision --analyze-cue-replays replay.csv [--live-profile path]\n"
        "  PlatoVision --predict-strokes <in.csv> <out.csv>\n"
        "  PlatoVision --replay <recording.mp4> <directory> [--show] [--no-learning]\n"
        "                                      analyze every frame of a recorded game into <directory>/sessions\n"
        "                                      and learn its rebounds as live play does; --no-learning draws\n"
        "                                      with the rebound laws alone\n"
        "  PlatoVision --coverage <directory>  recorded rebounds by tip position and charge, and the next needed\n";
}

int main(int argc, char* argv[])
{
    const std::string_view command = argc > 1 ? argv[1] : "";
    if (command == "--validate-trajectories")
    {
        if (argc == 4 || argc == 6)
            return TrajectoryValidator::compareCsv(argv[2], argv[3],
                argc == 6 ? argv[4] : nullptr, argc == 6 ? argv[5] : nullptr);
        printUsage();
        return 2;
    }

    if (command == "--analyze-cue-replays")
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
        printUsage();
        return 2;
    }

    if (command == "--coverage")
    {
        // Which tip positions and charges the recorded rebounds cover
        // (tools/RecordingPlan.md).
        if (argc == 3)
        {
            ShotCoverage coverage;
            coverage.load(std::filesystem::path(argv[2]) / "sessions");
            std::cout << coverage.table();
            return 0;
        }
        printUsage();
        return 2;
    }

    if (command == "--predict-strokes")
    {
        if (argc == 4)
            return predictStrokes(argv[2], argv[3]);
        printUsage();
        return 2;
    }

    if (command == "--replay")
    {
        bool show = false, learn = true, options = argc >= 4;
        for (int i = 4; i < argc; ++i)
        {
            const std::string_view option = argv[i];
            if (option == "--show")
                show = true;
            else if (option == "--no-learning")
                learn = false;
            else
                options = false;
        }
        if (options)
            return replayRecording(argv[2], argv[3], show, learn);
        printUsage();
        return 2;
    }

    bool timed = false, valid = true;
    const char* calibrationOutput = nullptr;
    const char* recordingPath = nullptr;
    for (int i = 1; i < argc; ++i)
    {
        const std::string_view option = argv[i];
        if (option == "--scrcpy-timed")
            timed = true;
        else if (option == "--live-calibrate" && i + 1 < argc)
            calibrationOutput = argv[++i];
        else if (option == "--record" && i + 1 < argc)
            recordingPath = argv[++i];
        else
            valid = false;
    }
    // Calibration needs the capture timestamps.
    if (valid && (timed || !calibrationOutput))
        return runThreadedLivePreview(timed, calibrationOutput, recordingPath);

    printUsage();
    return command == "--help" || command == "-h" ? 0 : 2;
}
