#pragma once

// Whose turn the game shows.
//
// The game rings the active player's avatar in blue in the player bar above
// the table. Only on the device owner's turn does it add the blue "دورك"
// badge under the ring, and the two make one blue part: about 195 x 168 px
// and 13,400 px in a 1v1 match, 137 x 118 px and 6,500 px in a 2v2 match,
// against about 80 x 80 px and 1,500 px for a ring alone in 2v2 and 112 to
// 124 px and 3,200 to 5,400 px in 1v1, where it pulses (1080 x 2460 frames).
// So the badge is also told by its shape: a little wider than tall, with a
// solid bottom, unlike a ring and unlike a wide chat message over the bar.
// The ring's position does not say whose turn it is: in 2v2 the owner's
// teammate sits next to the owner on the same side.
//
// Read from every frame, before anything is drawn on it. Nothing here feeds
// the aim or the drawn guide; only what is learned from a shot depends on it.

#include <opencv2/core.hpp>

#include <deque>
#include <utility>

enum class TurnOwner
{
    Unknown = 0, // no ring in the player bar, or not the game's portrait screen
    Mine = 1,    // ring and badge
    Other = 2,   // a ring without the badge: a teammate or an opponent
};

// "mine", "other" or "unsettled".
const char* turnName(TurnOwner owner);

struct TurnReading
{
    TurnOwner owner = TurnOwner::Unknown;
    int area = 0;    // pixels of the badge part, or else of the largest blue part
    cv::Rect box{};  // that part, in frame pixels
};

// Reads the player bar of one BGR phone frame of the game.
TurnReading readTurnBadge(const cv::Mat& frame);

// The readings of the last few seconds. A shot's turn is settled from the
// readings in the second before the cue ball moved: one owner in every
// reading, and enough readings. A hidden badge or a ring that changed in
// that second leaves the shot unsettled.
class TurnHistory
{
public:
    static constexpr double windowSeconds = 1.0;
    static constexpr double keepSeconds = 3.0;
    static constexpr int minReadings = 3;

    struct Verdict
    {
        TurnOwner owner = TurnOwner::Unknown;
        int mine = 0, other = 0, unclear = 0;
    };

    void observe(double timestamp, TurnOwner owner);
    // The readings in [until - windowSeconds, until].
    Verdict verdict(double until) const;
    void clear() { readings_.clear(); }

private:
    std::deque<std::pair<double, TurnOwner>> readings_;
};
