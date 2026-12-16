#include "Test.h"
#include "TestTable.h"

#include "LiveLearning.h"
#include "MotionTracker.h"
#include "ReboundCalibration.h"
#include "TableGeometry.h"
#include "TrajectoryPipeline.h"
#include "TurnIndicator.h"

#include <opencv2/imgproc.hpp>

#include <chrono>
#include <cmath>

namespace
{
    // The game's blue for the active player's ring and the "دورك" badge
    // (BGR, read from the 2026-12-07 recordings).
    const cv::Scalar blue(238, 133, 21);

    // A 1080 x 2460 phone frame with dark player bar and table.
    cv::Mat phoneFrame()
    {
        return cv::Mat(2460, 1080, CV_8UC3, cv::Scalar(40, 32, 28));
    }

    // The ring around an avatar: 80 x 80 px, about 1,400 px of blue.
    void ring(cv::Mat& frame, int centerX)
    {
        cv::circle(frame, {centerX, 200}, 37, blue, 6, cv::LINE_8);
    }

    // The owner's ring with the badge below it, one blue part. 1v1: about
    // 195 x 168 px; 2v2: about 137 x 118 px.
    void ringWithBadge(cv::Mat& frame, int centerX, int width, int height)
    {
        ring(frame, centerX);
        const int top = 200 + 40 - 6;
        const int bottom = 200 - 40 + height;
        cv::rectangle(frame, cv::Rect(centerX - width / 2, top, width, bottom - top), blue, cv::FILLED);
        // The white word inside the badge.
        cv::putText(frame, "turn", {centerX - width / 4, (top + bottom) / 2 + 8},
            cv::FONT_HERSHEY_SIMPLEX, 0.8, cv::Scalar(250, 250, 250), 2);
    }
}

TEST(turn_badge_reads_the_owners_turn_in_1v1)
{
    auto frame = phoneFrame();
    ring(frame, 354);
    ringWithBadge(frame, 725, 195, 168);
    // A ring alone at the opponent's slot does not outweigh the badge.
    const auto reading = readTurnBadge(frame);
    CHECK(reading.owner == TurnOwner::Mine);
}

TEST(turn_badge_reads_the_owners_turn_in_2v2)
{
    auto frame = phoneFrame();
    ringWithBadge(frame, 890, 137, 118);
    CHECK(readTurnBadge(frame).owner == TurnOwner::Mine);
}

TEST(a_badge_away_from_the_owners_corner_is_unclear)
{
    // The "دورك" word shows only above the owner's picture at the top right
    // (1,113 owner and other shots in 21 matches, 1v1 and 2v2). A part of its
    // shape over the left avatars is not the owner's turn, nor clearly
    // another player's: the reading is unclear.
    for (const int x : {190, 354, 470})
    {
        auto frame = phoneFrame();
        ringWithBadge(frame, x, 137, 118);
        CHECK(readTurnBadge(frame).owner == TurnOwner::Unknown);
    }
    // At the owner's slot in 2v2 and in 1v1.
    for (const int x : {890, 725})
    {
        auto frame = phoneFrame();
        ringWithBadge(frame, x, 137, 118);
        CHECK(readTurnBadge(frame).owner == TurnOwner::Mine);
    }
}

TEST(a_ring_without_the_badge_is_another_players_turn)
{
    // The teammate's slot in 2v2, an opponent's in 2v2 and in 1v1.
    for (const int x : {680, 190, 354})
    {
        auto frame = phoneFrame();
        ring(frame, x);
        CHECK(readTurnBadge(frame).owner == TurnOwner::Other);
    }
}

TEST(an_opponents_ring_at_its_widest_in_1v1_is_not_the_badge)
{
    // In 1v1 the opponent's ring pulses up to 124 x 122 px and 5,400 px of
    // blue (MatchLogs 2026-12-07), as large as the 2v2 badge, but it stays
    // round and narrows to a thin arc at its bottom.
    auto frame = phoneFrame();
    cv::circle(frame, {354, 200}, 55, blue, 15, cv::LINE_8);
    const auto reading = readTurnBadge(frame);
    CHECK(reading.area >= 4000);
    CHECK(reading.box.width >= 120);
    CHECK(reading.owner == TurnOwner::Other);
}

namespace
{
    // A chat message shown over the player bar: a wide blue bubble with
    // white text, 312 x 93 px in قيم-0023.
    void chatBubble(cv::Mat& frame, int left)
    {
        cv::rectangle(frame, cv::Rect(left, 216, 312, 93), blue, cv::FILLED);
        cv::putText(frame, "message", {left + 60, 272}, cv::FONT_HERSHEY_SIMPLEX, 1.0,
            cv::Scalar(250, 250, 250), 2);
    }
}

TEST(a_chat_bubble_over_the_player_bar_is_not_the_badge)
{
    // An opponent's turn in 2v2 while the owner's message is shown.
    auto frame = phoneFrame();
    ring(frame, 190);
    chatBubble(frame, 644);
    CHECK(readTurnBadge(frame).owner == TurnOwner::Other);
}

TEST(the_badge_is_read_beside_a_larger_chat_bubble)
{
    // The owner's turn in 2v2 while an opponent's message is shown.
    auto frame = phoneFrame();
    ringWithBadge(frame, 890, 137, 118);
    chatBubble(frame, 120);
    CHECK(readTurnBadge(frame).owner == TurnOwner::Mine);
}

TEST(the_turn_reading_places_its_blue_part_in_frame_pixels)
{
    // Where the part sits says whose slot it is (the turn audit uses it), so
    // it is given in the frame's pixels, not the player bar's.
    for (const int x : {190, 680, 1000})
    {
        auto frame = phoneFrame();
        ring(frame, x);
        const auto reading = readTurnBadge(frame);
        CHECK(reading.owner == TurnOwner::Other);
        CHECK_NEAR(reading.box.x + reading.box.width / 2.0, x, 1.0);
        CHECK_NEAR(reading.box.y + reading.box.height / 2.0, 200.0, 1.0);
        CHECK_NEAR(reading.box.width, 81.0, 2.0);
    }
    auto frame = phoneFrame();
    ringWithBadge(frame, 890, 137, 118);
    const auto reading = readTurnBadge(frame);
    CHECK(reading.owner == TurnOwner::Mine);
    CHECK_NEAR(reading.box.x, 890 - 137 / 2, 1.0);
    CHECK_NEAR(reading.box.y, 160.0, 1.0);
}

TEST(no_ring_leaves_the_turn_unknown)
{
    CHECK(readTurnBadge(phoneFrame()).owner == TurnOwner::Unknown);
    CHECK(readTurnBadge(cv::Mat()).owner == TurnOwner::Unknown);
    // A landscape frame is not the game's portrait screen.
    cv::Mat landscape(1080, 2460, CV_8UC3, cv::Scalar(40, 32, 28));
    ringWithBadge(landscape, 725, 195, 168);
    CHECK(readTurnBadge(landscape).owner == TurnOwner::Unknown);
}

TEST(turn_badge_scales_with_the_frame)
{
    auto frame = phoneFrame();
    ringWithBadge(frame, 890, 137, 118);
    cv::Mat small;
    cv::resize(frame, small, {720, 1640}, 0, 0, cv::INTER_AREA);
    CHECK(readTurnBadge(small).owner == TurnOwner::Mine);
    auto other = phoneFrame();
    ring(other, 680);
    cv::resize(other, small, {720, 1640}, 0, 0, cv::INTER_AREA);
    CHECK(readTurnBadge(small).owner == TurnOwner::Other);
}

TEST(the_drawn_guide_does_not_depend_on_the_turn_badge)
{
    // While the owner aims, the badge may hide for a moment or another
    // player's ring may show (a late turn change). The guide drawn on the
    // table must be the one drawn with no player bar at all.
    const auto scene = testing::renderScene({520.4f, 1300.7f}, 23.0f, {300, 800});
    TrajectoryPipeline withBar, plain;
    int frame = 0;
    for (const auto owner : {TurnOwner::Mine, TurnOwner::Unknown, TurnOwner::Mine, TurnOwner::Other,
             TurnOwner::Mine})
    {
        auto bar = scene.frame.clone(), none = scene.frame.clone();
        if (owner == TurnOwner::Mine)
            ringWithBadge(bar, 890, 137, 118);
        else if (owner == TurnOwner::Other)
            ring(bar, 680);
        const std::chrono::microseconds media(1'000'000 + 16'667 * frame++);
        const auto read = withBar.process(bar, TrajectoryPipeline::Clock::now(), media);
        const auto unread = plain.process(none, TrajectoryPipeline::Clock::now(), media);
        CHECK(read.turn == owner);
        CHECK(unread.turn == TurnOwner::Unknown);
        CHECK(read.predictionValid);
        CHECK(unread.predictionValid);
        // Everything below the player bar, the table and the drawn guide.
        const cv::Range below(400, bar.rows);
        CHECK(cv::norm(bar.rowRange(below), none.rowRange(below), cv::NORM_INF) == 0.0);
    }
}

TEST(turn_history_settles_only_one_owner_for_the_whole_second)
{
    const auto fill = [](TurnHistory& history, double from, double to, TurnOwner owner)
    {
        for (double t = from; t <= to + 1e-9; t += 1.0 / 60.0)
            history.observe(t, owner);
    };

    TurnHistory mine;
    fill(mine, 0.0, 1.0, TurnOwner::Mine);
    const auto verdict = mine.verdict(1.0);
    CHECK(verdict.owner == TurnOwner::Mine);
    CHECK(verdict.mine >= 59 && verdict.other == 0 && verdict.unclear == 0);

    TurnHistory other;
    fill(other, 0.0, 1.0, TurnOwner::Other);
    CHECK(other.verdict(1.0).owner == TurnOwner::Other);

    // One reading of another owner, or one without a ring, leaves it open.
    TurnHistory mixed;
    fill(mixed, 0.0, 1.0, TurnOwner::Mine);
    mixed.observe(1.01, TurnOwner::Other);
    CHECK(mixed.verdict(1.01).owner == TurnOwner::Unknown);
    TurnHistory hidden;
    fill(hidden, 0.0, 1.0, TurnOwner::Mine);
    hidden.observe(1.01, TurnOwner::Unknown);
    CHECK(hidden.verdict(1.01).owner == TurnOwner::Unknown);

    // Too few readings settle nothing.
    TurnHistory few;
    few.observe(0.9, TurnOwner::Mine);
    few.observe(1.0, TurnOwner::Mine);
    CHECK(few.verdict(1.0).owner == TurnOwner::Unknown);

    // Only the last second counts, and nothing after the asked time.
    TurnHistory later;
    fill(later, 0.0, 0.5, TurnOwner::Other);
    fill(later, 1.6, 2.6, TurnOwner::Mine);
    CHECK(later.verdict(2.6).owner == TurnOwner::Mine);
    CHECK(later.verdict(0.5).owner == TurnOwner::Other);

    // No reading for a while (a menu, a lost stream) is not a turn.
    TurnHistory gap;
    fill(gap, 0.0, 1.0, TurnOwner::Mine);
    CHECK(gap.verdict(3.0).owner == TurnOwner::Unknown);
}

namespace
{
    // A cue ball still until 0.5 s, then into the right rail and back, with
    // `owner` read from the player bar on every frame. Returns how many rail
    // contacts the live learner learned from.
    int contactsLearned(TurnOwner owner)
    {
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto table = TableGeometry{}.build(rect, testing::referencePockets(rect), radius);
        const cv::Point2f start(540.0f, 1000.0f), incoming(900.0f, -150.0f), outgoing(-700.0f, -120.0f);
        const float wall = table.bounds.x + table.bounds.width;
        const double launch = 0.5;
        const double contact = launch + (wall - start.x) / incoming.x;
        const cv::Point2f impact = start + incoming * static_cast<float>(contact - launch);
        LiveShotLearner learner;
        MotionTracker tracker;
        for (int i = 0; i <= 120; ++i)
        {
            const double t = i / 60.0;
            auto position = start;
            if (t > contact)
                position = impact + outgoing * static_cast<float>(t - contact);
            else if (t > launch)
                position = start + incoming * static_cast<float>(t - launch);
            LiveAnalysisStats stats;
            stats.tableRect = rect;
            stats.cueRadius = radius;
            stats.measuredCue = position;
            stats.motion = tracker.observeCue(position, t, table);
            stats.turn = owner;
            learner.observe(stats, std::chrono::microseconds(std::llround(t * 1e6)));
        }
        return learner.view().learnedContacts;
    }
}

namespace
{
    // The owner's cue ball off the right rail and then the top rail, each
    // rebound as the law draws it. The tracker reports the top contact, and
    // the right one only when `firstSeen`. Returns how many rail contacts the
    // live learner learned from.
    int contactsLearnedOffTwoRails(bool firstSeen)
    {
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto lines = ReboundCalibration::contactBounds(rect).measured;
        const cv::Point2f start(540.0f, 1200.0f);
        const cv::Point2f v1(900.0f, -600.0f), v2(-900.0f, -450.0f), v3(-900.0f, 470.0f);
        const double launch = 0.5;
        const double t1 = launch + (lines.x + lines.width - start.x) / v1.x;
        const cv::Point2f p1 = start + v1 * static_cast<float>(t1 - launch);
        const double t2 = t1 + (lines.y - p1.y) / v2.y;
        const cv::Point2f p2 = p1 + v2 * static_cast<float>(t2 - t1);
        const double t3 = t2 + 0.3;
        LiveShotLearner learner;
        bool firstReported = false, secondReported = false;
        for (int i = 0; i <= 150; ++i)
        {
            const double t = i / 60.0;
            LiveAnalysisStats stats;
            stats.tableRect = rect;
            stats.cueRadius = radius;
            stats.turn = TurnOwner::Mine;
            cv::Point2f position = start, velocity;
            if (t > t3)
                position = p2 + v3 * static_cast<float>(t3 - t2);
            else if (t > t2)
                position = p2 + v3 * static_cast<float>(t - t2), velocity = v3;
            else if (t > t1)
                position = p1 + v2 * static_cast<float>(t - t1), velocity = v2;
            else if (t > launch)
                position = start + v1 * static_cast<float>(t - launch), velocity = v1;
            stats.measuredCue = position;
            stats.motion.moving = velocity != cv::Point2f();
            if (stats.motion.moving)
                stats.motion.velocity = velocity;
            if (t > t1 && firstSeen && !firstReported)
            {
                stats.motion.contact = ObservedCushionContact{t1, BounceSample{v1, v2, cv::Point2f(-1.0f, 0.0f), p1}};
                firstReported = true;
            }
            else if (t > t2 && !secondReported)
            {
                stats.motion.contact = ObservedCushionContact{t2, BounceSample{v2, v3, cv::Point2f(0.0f, 1.0f), p2}};
                secondReported = true;
            }
            learner.observe(stats, std::chrono::microseconds(std::llround(t * 1e6)));
        }
        return learner.view().learnedContacts;
    }
}

TEST(live_learning_skips_a_shot_whose_first_rail_the_tracker_missed)
{
    // A missed first rail makes the second the "first" and every later one
    // a number too low, so their laws are not the rebounds they measure
    // (قيم-0027: 9 of 22 owner strokes at full charge).
    CHECK(contactsLearnedOffTwoRails(true) == 2);
    CHECK(contactsLearnedOffTwoRails(false) == 0);
}

namespace
{
    // The owner's stroke into the right rail at 36.5 degrees, charge 0.73,
    // with the dial's up reading `vertical` while aiming. Returns the law's
    // outgoing angle the live learner judged the first contact against.
    double firstRailLaw(float vertical)
    {
        const auto rect = testing::referenceRect();
        const float radius = 0.028f * rect.width;
        const auto lines = ReboundCalibration::contactBounds(rect).measured;
        const cv::Point2f start(540.0f, 1200.0f);
        const float a = static_cast<float>(36.5 * CV_PI / 180.0);
        const cv::Point2f v1(900.0f * std::cos(a), -900.0f * std::sin(a)), v2(-700.0f, -420.0f);
        const double launch = 0.5;
        const double t1 = launch + (lines.x + lines.width - start.x) / v1.x;
        const cv::Point2f p1 = start + v1 * static_cast<float>(t1 - launch);
        LiveShotLearner learner;
        bool reported = false;
        for (int i = 0; i <= 90; ++i)
        {
            const double t = i / 60.0;
            LiveAnalysisStats stats;
            stats.tableRect = rect;
            stats.cueRadius = radius;
            stats.turn = TurnOwner::Mine;
            cv::Point2f position = start, velocity;
            if (t > t1)
                position = p1 + v2 * static_cast<float>(t - t1), velocity = v2;
            else if (t > launch)
                position = start + v1 * static_cast<float>(t - launch), velocity = v1;
            else
            {
                stats.predictionValid = true;
                stats.shotPower = 0.73f;
                stats.previewVerticalSpin = vertical;
            }
            stats.measuredCue = position;
            stats.motion.moving = velocity != cv::Point2f();
            if (stats.motion.moving)
                stats.motion.velocity = velocity;
            if (t > t1 && !reported)
            {
                stats.motion.contact = ObservedCushionContact{t1, BounceSample{v1, v2, cv::Point2f(-1.0f, 0.0f), p1}};
                reported = true;
            }
            learner.observe(stats, std::chrono::microseconds(std::llround(t * 1e6)));
        }
        const auto& row = learner.view().lastContact;
        CHECK(row.has_value());
        return row ? row->law : 0.0;
    }
}

TEST(live_learning_judges_the_first_rail_with_the_dials_follow)
{
    // The learner's law is the engine's: follow turns the first side rail
    // 1.07 degrees wider at full dial, so play with follow is not learned
    // into the cells every other stroke uses.
    const double plain = firstRailLaw(0.0f);
    CHECK_NEAR(std::abs(firstRailLaw(0.585f)) - std::abs(plain), 1.07, 0.01);
    CHECK_NEAR(std::abs(firstRailLaw(-0.596f)) - std::abs(plain), -1.59, 0.01);
    CHECK_NEAR(firstRailLaw(0.01f), plain, 1e-9);
}

TEST(live_learning_learns_only_from_the_owners_shots)
{
    CHECK(contactsLearned(TurnOwner::Mine) == 1);
    CHECK(contactsLearned(TurnOwner::Other) == 0);
    CHECK(contactsLearned(TurnOwner::Unknown) == 0);
}

namespace
{
    // The badge of a 1v1 match and the opponent's ring, as read from recorded frames.
    const TurnReading myBadge{TurnOwner::Mine, 13400, {628, 130, 195, 168}};
    const TurnReading otherRing{TurnOwner::Other, 4200, {290, 130, 118, 118}};
    const TurnReading noRing{};

    // Frames every 25 ms, as live analysis gives them. The last answer.
    bool feed(TurnGate& gate, double& time, int frames, const TurnReading& reading)
    {
        bool shown = false;
        for (int i = 0; i < frames; ++i)
            shown = gate.observe(time += 0.025, reading);
        return shown;
    }
}

TEST(help_shows_on_my_turn_only)
{
    TurnGate gate;
    double time = 10.0;
    CHECK(!gate.mine());
    CHECK(!feed(gate, time, 40, noRing));
    CHECK(!feed(gate, time, 40, otherRing));
    CHECK(feed(gate, time, 40, myBadge));
    CHECK(gate.mine());
    CHECK(!feed(gate, time, 3, otherRing));
    CHECK(!gate.mine());
}

TEST(help_stays_away_until_my_turn_is_sure)
{
    // قيم-0031 at 409.69 s: two frames of the badge while the turn passed.
    TurnGate gate;
    double time = 10.0;
    feed(gate, time, 20, otherRing);
    CHECK(!feed(gate, time, 2, myBadge));
    CHECK(!feed(gate, time, 20, otherRing));
    // And it comes within a fifth of a second once the badge stands.
    CHECK(feed(gate, time, 8, myBadge));
}

TEST(help_goes_with_the_first_reading_without_my_badge)
{
    // The phone sends nothing while nothing moves: a help kept for one more
    // reading could stay for as long as the other player thinks.
    for (const auto& reading : {otherRing, noRing})
    {
        TurnGate gate;
        double time = 10.0;
        CHECK(feed(gate, time, 40, myBadge));
        CHECK(!feed(gate, time, 1, reading));
        CHECK(!gate.mine());
        // And it has to settle again.
        CHECK(!feed(gate, time, 2, myBadge));
        CHECK(feed(gate, time, 8, myBadge));
    }
}

TEST(help_hides_at_once_when_the_stream_stood_still_and_the_turn_passed)
{
    // The phone sends no frames while nothing moves: what stood before says
    // nothing about the first frame after.
    TurnGate gate;
    double time = 10.0;
    feed(gate, time, 40, myBadge);
    time += 3.0;
    CHECK(!feed(gate, time, 1, otherRing));
    feed(gate, time, 40, myBadge);
    time += 3.0;
    CHECK(feed(gate, time, 1, myBadge));
}

TEST(a_phone_notice_over_the_ring_leaves_my_turn)
{
    // قيم-0040 at 421.8 s: a notice covered the ring for 2.2 s and left the
    // badge's word under it, read as another player's ring.
    TurnGate gate;
    double time = 10.0;
    feed(gate, time, 40, myBadge);
    const TurnReading word{TurnOwner::Other, 9000, {628, 238, 195, 60}};
    CHECK(feed(gate, time, 90, word));
    CHECK(feed(gate, time, 10, myBadge));
    CHECK(!feed(gate, time, 3, otherRing));
    // The same part is nobody's turn where my badge was not seen before it.
    TurnGate fresh;
    CHECK(!feed(fresh, time, 90, word));
    // Nor for longer than a notice stays.
    TurnGate stuck;
    CHECK(feed(stuck, time, 40, myBadge));
    CHECK(!feed(stuck, time, 400, word));
}

TEST(a_clock_that_goes_back_starts_the_turn_anew)
{
    TurnGate gate;
    double time = 10.0;
    feed(gate, time, 40, myBadge);
    time = 1.0;
    CHECK(!feed(gate, time, 1, myBadge));
    CHECK(feed(gate, time, 40, myBadge));
}

TEST(a_stream_that_stands_still_settles_and_ends_by_the_clock)
{
    // Three readings in 75 ms, then the phone sends nothing more.
    TurnGate gate;
    double time = 10.0;
    feed(gate, time, 20, otherRing);
    CHECK(!feed(gate, time, 4, myBadge));
    CHECK(!gate.mineAfter(0.0) && !gate.mineAfter(0.05));
    CHECK(gate.mineAfter(0.10));
    // A whole badge stands as long as the picture does.
    feed(gate, time, 10, myBadge);
    CHECK(gate.mineAfter(0.0) && gate.mineAfter(60.0));
    // The other's ring does not become mine by waiting, nor do two readings.
    feed(gate, time, 1, otherRing);
    CHECK(!gate.mineAfter(60.0));
    feed(gate, time, 2, myBadge);
    CHECK(!gate.mineAfter(60.0));
    // A covered badge is believed as long as a notice stays.
    feed(gate, time, 20, myBadge);
    const TurnReading word{TurnOwner::Other, 4000, {628, 238, 195, 60}};
    CHECK(feed(gate, time, 1, word));
    CHECK(gate.mineAfter(4.0));
    CHECK(!gate.mineAfter(5.0));
}

TEST(a_newer_frame_can_end_my_turn_and_not_begin_it)
{
    TurnGate gate;
    double time = 10.0;
    CHECK(feed(gate, time, 40, myBadge));
    CHECK(gate.mineAt(time + 0.05, myBadge));
    CHECK(!gate.mineAt(time + 0.05, otherRing));
    CHECK(!gate.mineAt(time + 0.05, noRing));
    CHECK(gate.mine());     // only asked
    // One badge on the newest frame is not a turn...
    TurnGate other;
    feed(other, time, 2, myBadge);
    CHECK(!other.mineAt(time + 1.0, myBadge));
    // ...but a turn that settled while the picture stood still goes on when
    // the next frame comes, without a blink until its analysis.
    feed(other, time, 2, myBadge);
    CHECK(!other.mine() && other.mineAfter(1.0));
    CHECK(other.mineAt(time + 1.0, myBadge));
    CHECK(!other.mineAt(time + 1.0, otherRing));
}
