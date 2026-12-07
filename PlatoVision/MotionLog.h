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

// motions.csv: every motion of the cue ball, recorded as a shot or not.
//
//   plato-motions-v1
//   motion,id,start_s,end_s,radius_px,aim_deg,aim_age_s,power,spin_x,spin_y,spin_source,
//          dial_age_s,predicted_age_s,outcome
//   predicted,id,path,order,kind,wall,x,y     the guide drawn before the motion (cue/object;
//                                             wall/ball/pocket/rest; wall index or -1)
//   point,id,time_s,x,y                       the cue ball's measured path
//   wall,id,order,wall,time_s,x,y             rail contacts in the order measured
//   turn,id,turn,mine,other,unclear           whose turn the player bar showed in the
//                                             second before the motion (mine/other/
//                                             unsettled) and the readings behind it
//
// An empty field was not read. aim_deg is the image direction from +x toward
// +y (down), 0 to 360. Spin is in ball radii, right and up positive;
// spin_source is "dial" or "key" (a key sets only spin_x). outcome is
// "saved N", "not saved; <why>" or "not recorded; <why>".

#include "MotionTracker.h"
#include "TurnIndicator.h"

#include <deque>
#include <iosfwd>
#include <optional>
#include <vector>

// The rail of an inward rail normal: 0 left, 1 right, 2 top, 3 bottom, -1 none.
int wallIndex(cv::Point2f normal);

struct PredictedEvent
{
    std::string path;
    int order = 0;
    std::string kind;
    int wall = -1;
    cv::Point2f point{};
};

struct ObservedWall
{
    int order = 0;
    int wall = -1;
    double time = 0.0;
    cv::Point2f point{};
};

struct MotionRecord
{
    int id = 0;
    double start = 0.0, end = 0.0;
    float radius = 0.0f;
    std::optional<double> aimDegrees, aimAge;
    std::optional<float> power, spinX, spinY;
    std::string spinSource;
    std::optional<double> dialAge, predictedAge;
    bool recorded = false;
    std::string outcome;
    std::vector<PredictedEvent> predicted;
    std::vector<MotionSample> path;
    std::vector<ObservedWall> walls;
    std::optional<TurnHistory::Verdict> turn;
};

void writeMotionHeader(std::ostream& out);
void writeMotion(std::ostream& out, const MotionRecord& record);

// Splits the cue ball's track into motions. A motion starts at the first
// frame that moved more than 0.16 radii, continues while frames move or the
// tracker measures a velocity, and ends once the ball has been still for
// 0.30 s with no shot being recorded, or when the track is interrupted.
class MotionLog
{
public:
    static constexpr double stillSeconds = 0.30;
    static constexpr std::size_t maxPoints = 2000;
    // A sample this many ball radii from the last accepted one is held until
    // the next sample moves on from it.
    static constexpr float jumpRadii = 4.0f;
    // The fastest believable cue ball, in radii per second. Consecutive
    // points of the saved shots in live-calibration-data (10040 steps, as of
    // 2026-12-04) run continuously up to 250; the 30 faster ones are jumps of
    // 30 to 60 radii within one frame.
    static constexpr double maxSpeedRadii = 300.0;

    // Returns true when this frame started a motion; current() then holds it.
    bool observe(double timestamp, cv::Point2f position, const TimedCueMotion& motion, float radius,
        bool shotActive);
    MotionRecord* current() { return open_ ? &*open_ : nullptr; }
    void interrupt();
    std::optional<MotionRecord> takeFinished();

private:
    bool advance(const MotionSample& sample, bool moving, float radius, bool shotActive,
        const std::optional<ObservedCushionContact>& contact);
    void noteContact(const std::optional<ObservedCushionContact>& contact);
    void settle(double timestamp, bool moving, bool shotActive);
    void close();

    std::optional<MotionRecord> open_;
    std::deque<MotionRecord> finished_;
    std::optional<MotionSample> previous_;
    std::optional<MotionSample> candidate_;
    double lastMoving_ = 0.0;
    std::optional<double> stillSince_;
    int nextId_ = 1;
};
