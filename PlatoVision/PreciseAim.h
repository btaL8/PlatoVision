#pragma once

#include <opencv2/core.hpp>

#include <chrono>
#include <limits>
#include <optional>
#include <span>

// The aim and the balls' centers as the game draws them, to a fraction of a
// pixel. The game draws three things on the shot line:
//   - the ring at the end of the guide, placed to 0.04 px: aimed at the right
//     rail its center reads 851.02-851.10 in every match;
//   - the cue stick behind the ball, turned to the exact angle;
//   - the guide line itself, perfectly straight but with both ends snapped to
//     whole pixels, so a short guide points up to 0.4 degrees off the shot.
// Each is read on its own and weighted by what it was found to miss by. On
// the 268 owner strokes of 37 matches it was built on, the last line drawn
// before the stroke missed the direction the cue ball then rolled in by 0.018
// degrees (median; 0.08 at the 90th percentile) against 0.036 and 0.11 for the
// guide and stick as AimDetector reads them
// (docs/collab/meetings/2026-12-16-precise-aim.md).
//
// Every `radius` is TableGeometry::drawnBallRadius.
namespace PreciseAim
{
    // Part of a ball's outline that something else is drawn over.
    struct CoveredArc
    {
        float angle = 0.0f;         // its middle, seen from the ball's center, radians
        float halfWidth = 0.0f;
    };

    // The center of a resting ball, from the darkest place of its rim on every
    // side; none when the rim is not clear.
    std::optional<cv::Point2f> ballCenter(const cv::Mat& bgr, cv::Point2f around, float radius, bool cueBall,
        std::span<const CoveredArc> covered = {});

    struct Reading
    {
        cv::Point2f direction{};
        float error = 0.0f;                     // expected, one standard deviation, degrees
        // Of what the direction was read from only: a ring or stick too far off
        // the others is dropped, and not reported.
        std::optional<cv::Point2f> ring;        // the ghost ball's center
        float reach = 0.0f;                     // how far that is from the cue ball's
        float guideAngle = std::numeric_limits<float>::quiet_NaN(); // degrees; NaN without the guide
        float stickSpan = 0.0f;                 // 0 without the stick
    };

    // `center` is the cue ball's ballCenter and `direction` an aim within a
    // degree or so. None when neither ring, guide nor stick was read.
    std::optional<Reading> read(const cv::Mat& bgr, cv::Point2f center, float radius, cv::Point2f direction);

    // True for a ball found where another one, or the ghost ball's ring, already
    // `stands`: no two centers can be nearer than the 38.96 px of a touch.
    // On 699 frames of 39 matches the real balls were found 36.8 px or more from
    // the ring and 38.2 px from each other, apart from one 5 px off in a
    // pack; what was found at 0-4 and 30-35 px was felt. `confidence` is
    // DetectedBall's: the share of the disk that is not green.
    bool isArtifactBeside(cv::Point2f ball, float confidence, cv::Point2f stands, float radius);

    // True for a ball found with its center inside the cushion, `lines` being
    // the farthest a center goes and `toPocket` its distance from the nearest
    // pocket's center: a ball may stand between the jaws. Asked only where no
    // rim was read.
    bool isArtifactInRail(cv::Point2f ball, const cv::Rect2f& lines, float toPocket, float radius);

    // True when two readings can be of the same aim: within their errors, and
    // for the ring and the guide, drawn alike on every frame of one aim, the
    // same.
    bool agree(const Reading& a, const Reading& b);

    // The closest reading of the aim now held. While the charge is pulled the
    // stick draws back off the felt and after the release the guide goes, so a
    // later frame often reads the same aim worse, or not at all.
    class AimHold
    {
    public:
        using Time = std::chrono::steady_clock::time_point;

        void reset() { held_.reset(); }

        // The reading to go on with, not looking at this frame: an aim well
        // read stays while it is charged, and ten looks a second suffice.
        std::optional<Reading> unlooked(cv::Point2f cue, cv::Point2f aim, float radius, Time now, bool charged);

        // The reading to use where `read` is what this frame shows. Its ring is
        // this frame's own.
        std::optional<Reading> take(const std::optional<Reading>& read, cv::Point2f cue, cv::Point2f aim, float radius,
            Time now, bool charged);

    private:
        struct Held
        {
            cv::Point2f cue;
            Reading best;
            Time read;                          // when `best` was read,
            Time agreed;                        // a reading last agreed with it,
            Time looked;                        // and one was last tried,
            std::optional<cv::Point2f> ring;    // with this ring
        };
        std::optional<Held> held_;
    };
}
