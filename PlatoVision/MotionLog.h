#pragma once

// Per-session logs that let tools/match_logs.py build one folder per match:
//
//   matches.csv  capture_time_s,local_time,event,detail
//                start     first analysed frame; detail is the source
//                          ("live", "live recording=<file>", "replay recording=<file>")
//                boundary  N pressed in the PlatoVision window; the next analysed frame's time
//                end       written when the calibrator closes; detail is why the run ended
//                          ("user", "stream-lost", "stream-ended", "analysis-failed",
//                          "replay-finished", "replay-failed") or "unknown"
//
// A session without an end row was cut off (crash, killed process).

#include <filesystem>
#include <string>

struct MatchMark
{
    double time = 0.0;
    std::string localTime;
    std::string event;
    std::string detail;
};

// The local wall-clock time as YYYY-MM-DDTHH:MM:SS.
std::string localTimeNow();

// Appends one row to <session>/matches.csv, writing the header when the
// file is new. Returns false when the file cannot be written.
bool appendMatchMark(const std::filesystem::path& session, const MatchMark& mark);
