#pragma once

#include <cstdint>
#include <deque>
#include <filesystem>
#include <memory>

struct AVFormatContext;
struct AVPacket;
struct AVStream;

// Copies the received H.264 access units into an MP4 file without
// re-encoding. Timestamps are the capture PTS in microseconds, so the video
// plays at the phone's real cadence and can be replayed for analysis. While
// recording it writes a fragmented <name>.part.mp4, which stays readable if
// the program stops unexpectedly. Closing converts it to a standard MP4.
// Use from one thread only.
class StreamRecorder
{
public:
    explicit StreamRecorder(std::filesystem::path path);
    ~StreamRecorder();

    StreamRecorder(const StreamRecorder&) = delete;
    StreamRecorder& operator=(const StreamRecorder&) = delete;

    // An Annex B access unit as received. A packet without a timestamp uses
    // the time it is added.
    void add(const AVPacket* packet);

    // The decoded frame size. The file opens at the first call.
    void setFrameSize(int width, int height);

    bool failed() const { return failed_; }
    std::int64_t packetsWritten() const { return written_; }
    const std::filesystem::path& path() const { return path_; }

private:
    void open();
    void write(AVPacket* packet);
    void flushHeld();
    std::filesystem::path partPath() const;
    static bool remux(const std::filesystem::path& from, const std::filesystem::path& to);
    void fail(const char* step, int error);

    std::filesystem::path path_;
    AVFormatContext* format_ = nullptr;
    AVStream* stream_ = nullptr;
    std::deque<AVPacket*> pending_;
    AVPacket* held_ = nullptr;
    std::int64_t lastDuration_ = 0;
    int width_ = 0, height_ = 0;
    bool headerWritten_ = false;
    bool failed_ = false;
    bool sawKeyframe_ = false;
    std::int64_t firstPts_ = -1;
    std::int64_t lastDts_ = -1;
    std::int64_t written_ = 0;
    std::int64_t hostEpoch_ = -1;
};
