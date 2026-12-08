#pragma once

#include <opencv2/core.hpp>

#include <chrono>
#include <filesystem>
#include <functional>

// Called for each decoded frame in order with its time from the first frame.
// Return false to stop decoding.
using RecordedFrameHandler = std::function<bool(cv::Mat& frame, std::chrono::microseconds media)>;

// Decode a recorded game with FFmpeg, which reads the exact capture
// timestamps. Returns the number of frames handled, or -1 on failure.
long long decodeRecording(const std::filesystem::path& video, const RecordedFrameHandler& handle);

// Run a recorded game through the live analysis and calibration recorder.
// Every frame is analyzed in order with the recorded capture timestamps, even
// when the live preview had to skip some. Shot files go to
// <outputDirectory>/sessions/<new id>. The rebounds are learned shot by shot
// as in live play (LiveLearning.h), and the learning is reported at the end.
// With learn false the drawn lines use the rebound laws alone; the learner
// still judges every contact, so the report shows what it would have learned.
// Returns 0 when frames were replayed.
int replayRecording(const std::filesystem::path& video,
    const std::filesystem::path& outputDirectory, bool show = false, bool learn = true);
