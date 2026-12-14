#pragma once

// Learning the rebound law from live play, shot by shot.
//
// LiveShotLearner follows each shot from the live analysis: when the cue ball
// starts, every rail contact the motion tracker resolves (from capture time
// stamps, not frame counts), another ball's contact, and when it stops. Each
// clean rail contact -- one before the cue ball meets another ball -- is
// compared with the rebound law (ReboundCalibration's direction and side spin
// laws), and the difference teaches ReboundLearning a correction for that
// kind of contact. The pipeline draws the next shot with the corrections.
//
// Every contact is judged before it is learned from: the correction it meets
// was learned from earlier shots only, so the running "learned" error is a
// held-out error. A correction that does worse than the plain law on the
// contacts it met is switched off until it does better again.

#include "TrajectoryPipeline.h"

#include <array>
#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <memory>
#include <optional>
#include <string>

class ReboundLearning
{
public:
    // Kinds of side spin at a contact, from what the spin law did to it.
    enum class Spin { Checks = -1, None = 0, Runs = 1 };

    struct Contact
    {
        int index = 0;           // 0 for the first rail of the shot
        cv::Point2f normal;      // into the table
        double angleIn = 0.0;    // degrees from the normal
        Spin spin = Spin::None;
    };

    // The correction, in degrees, added to the law's outgoing angle (positive
    // keeps the ball going the way it came along the rail).
    double offset(const Contact& contact) const;

    // The law's outgoing direction before and after side spin, turned by the
    // learned correction for this contact.
    cv::Point2f apply(cv::Point2f beforeSpin, cv::Point2f afterSpin, cv::Point2f normal,
        cv::Point2f incoming, int index) const;

    // Learn from a measured contact whose law error (measured minus law, in
    // degrees) is `error`. Returns the correction the contact met.
    double learn(const Contact& contact, double error);

    void reset()
    {
        cells_.clear();
        ++revision_;
    }

    // Changes whenever what is learned may have changed, so that work done
    // with the corrections can tell it is out of date.
    std::uint64_t revision() const { return revision_; }

    // Cells with a correction in use, and how many contacts were learned.
    int activeCells() const;

    static Spin spinOf(cv::Point2f beforeSpin, cv::Point2f afterSpin, cv::Point2f normal, cv::Point2f incoming);
    static double signedOut(cv::Point2f out, cv::Point2f normal, cv::Point2f in);
    static double incomingAngle(cv::Point2f in, cv::Point2f normal);

private:
    struct Cell
    {
        std::deque<float> errors;            // law errors, newest last
        std::deque<std::array<float, 2>> judged; // |law error|, |error after the correction|
        double candidate() const;
        bool trusted() const;
    };
    // Fine cells: contact number, rail kind, angle band, spin. Coarse: contact
    // number and spin, used until the fine cell has seen enough.
    using Key = std::array<int, 4>;
    static Key fineKey(const Contact& contact);
    static Key coarseKey(const Contact& contact);
    const Cell* find(const Key& key) const;
    std::map<Key, Cell> cells_;
    std::uint64_t revision_ = 0;
};

// What the display shows, copied out of the analysis thread.
struct LiveLearningView
{
    struct ContactRow
    {
        int index = 0;
        std::string rail;
        double angleIn = 0.0, measured = 0.0, law = 0.0, learned = 0.0, speedKept = 0.0;
        bool afterBall = false;
        // The tracker missed the shot's first rail, so this contact's number
        // is unknown and it was not learned from.
        bool firstRailMissed = false;
    };
    long long shot = 0;
    bool moving = false;
    std::optional<float> power;
    float spin = 0.0f;
    double speed = 0.0, travelled = 0.0;
    bool afterBall = false;
    // Whose turn the shot was; only the owner's shots are learned from.
    TurnOwner turn = TurnOwner::Unknown;
    std::optional<ContactRow> lastContact;
    int contactsThisShot = 0;

    // Every clean contact so far, each judged before it was learned from.
    int learnedContacts = 0;
    double lawError = 0.0, learnedError = 0.0; // mean absolute, degrees
    int activeCells = 0;
};

class LiveShotLearner
{
public:
    LiveShotLearner();
    ~LiveShotLearner();
    LiveShotLearner(const LiveShotLearner&) = delete;
    LiveShotLearner& operator=(const LiveShotLearner&) = delete;

    // Call once per analyzed frame, in capture order, from the analysis thread.
    void observe(const LiveAnalysisStats& stats, std::optional<std::chrono::microseconds> mediaTime);

    // The corrections the pipeline draws the next shot with. Same thread.
    const ReboundLearning& rebounds() const;
    const LiveLearningView& view() const;
    void reset();

private:
    struct State;
    std::unique_ptr<State> state_;
};
