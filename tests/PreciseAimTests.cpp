#include "PreciseAim.h"
#include "Test.h"

#include <opencv2/imgproc.hpp>

#include <chrono>
#include <cmath>

namespace
{
    constexpr float R = 20.4f;
    constexpr int SHIFT = 8;

    cv::Point fixed(cv::Point2f p) { return {cvRound(p.x * 256), cvRound(p.y * 256)}; }

    cv::Point2f way(float degrees)
    {
        const float a = degrees * static_cast<float>(CV_PI / 180.0);
        return {std::cos(a), std::sin(a)};
    }

    double degreesBetween(cv::Point2f a, cv::Point2f b)
    {
        return std::abs(std::atan2(a.cross(b), a.dot(b))) * 180.0 / CV_PI;
    }

    struct Drawing
    {
        cv::Mat frame{cv::Size(800, 1440), CV_8UC3, cv::Scalar(60, 150, 70)};

        // A disc to a fraction of a pixel, dark at the rim: darkest 19.6-19.9 px
        // from the center, as in the game. OpenCV fills a smoothed disc most of
        // a pixel wider than asked.
        void ball(cv::Point2f center, cv::Scalar face)
        {
            cv::circle(frame, fixed(center), cvRound(19.4f * 256), cv::Scalar(25, 30, 28), cv::FILLED, cv::LINE_AA, SHIFT);
            cv::circle(frame, fixed(center), cvRound(18.2f * 256), face, cv::FILLED, cv::LINE_AA, SHIFT);
        }

        void band(cv::Point2f a, cv::Point2f b, float width, cv::Scalar color)
        {
            const cv::Point2f d = (b - a) * static_cast<float>(1.0 / cv::norm(b - a)), n(-d.y, d.x);
            const std::vector<cv::Point> corners{fixed(a + n * (width / 2)), fixed(b + n * (width / 2)),
                fixed(b - n * (width / 2)), fixed(a - n * (width / 2))};
            cv::fillConvexPoly(frame, corners, color, cv::LINE_AA, SHIFT);
        }

        // The game's guide: a straight white line, its ends on whole pixels.
        void guide(cv::Point2f from, cv::Point2f to)
        {
            const cv::Point2f a(std::round(from.x), std::round(from.y)), b(std::round(to.x), std::round(to.y));
            const cv::Point2f d = (b - a) * static_cast<float>(1.0 / cv::norm(b - a));
            band(a + d * 21.0f, b - d * 18.0f, 7.0f, cv::Scalar(20, 40, 20));
            band(a + d * 21.0f, b - d * 18.0f, 4.0f, cv::Scalar(235, 250, 250));
        }

        void ring(cv::Point2f center)
        {
            cv::circle(frame, fixed(center), cvRound(17.5f * 256), cv::Scalar(20, 40, 20), 7, cv::LINE_AA, SHIFT);
            cv::circle(frame, fixed(center), cvRound(17.5f * 256), cv::Scalar(235, 250, 250), 4, cv::LINE_AA, SHIFT);
        }

        void stick(cv::Point2f cue, cv::Point2f shot, float near, float far)
        {
            band(cue - shot * near, cue - shot * far, 16.0f, cv::Scalar(20, 30, 35));
            band(cue - shot * near, cue - shot * far, 13.0f, cv::Scalar(120, 170, 215));
        }
    };
}

TEST(a_ball_center_is_read_to_a_fraction_of_a_pixel)
{
    for (const cv::Point2f center : {cv::Point2f(400.0f, 700.0f), {400.37f, 700.81f}, {251.5f, 933.24f}})
    {
        Drawing white;
        white.ball(center, cv::Scalar(225, 240, 245));
        const auto cue = PreciseAim::ballCenter(white.frame, center + cv::Point2f(1.6f, -1.2f), R, true);
        CHECK(cue.has_value());
        CHECK_NEAR(cv::norm(*cue - center), 0.0, 0.3);

        Drawing colored;
        colored.ball(center, cv::Scalar(40, 60, 200));
        const auto object = PreciseAim::ballCenter(colored.frame, center + cv::Point2f(-1.4f, 1.5f), R, false);
        CHECK(object.has_value());
        CHECK_NEAR(cv::norm(*object - center), 0.0, 0.3);
    }
}

// A ball in a pack, or under the guide's ring, shows only part of its rim.
TEST(a_ball_center_needs_enough_of_its_rim)
{
    const cv::Point2f center(400.37f, 700.81f);
    Drawing pair;
    pair.ball(center, cv::Scalar(40, 60, 200));
    pair.ball(center + cv::Point2f(40.9f, 0.0f), cv::Scalar(200, 60, 40));
    const auto beside = PreciseAim::ballCenter(pair.frame, center, R, false);
    CHECK(beside.has_value());
    CHECK_NEAR(cv::norm(*beside - center), 0.0, 0.35);

    Drawing pack;
    for (int i = 0; i < 6; ++i)
        pack.ball(center + way(60.0f * i) * 40.9f, cv::Scalar(40, 60, 200));
    pack.ball(center, cv::Scalar(200, 60, 40));
    CHECK(!PreciseAim::ballCenter(pack.frame, center, R, false).has_value());
    CHECK(!PreciseAim::ballCenter(Drawing{}.frame, center, R, false).has_value());
    CHECK(!PreciseAim::ballCenter(Drawing{}.frame, center, R, true).has_value());
}

// قيم-0049 #25: 158 px of guide, its ends on whole pixels, pointed 0.27
// degrees off a stroke whose ring and stick both gave it to 0.02.
TEST(the_ring_gives_the_aim_a_short_guide_cannot)
{
    for (const float degrees : {-128.7f, -63.1f, 11.3f, 87.6f})
    {
        const cv::Point2f cue(400.43f, 700.62f), shot = way(degrees);
        Drawing scene;
        scene.guide(cue, cue + shot * 158.0f);
        scene.ring(cue + shot * 158.0f);
        scene.ball(cue, cv::Scalar(225, 240, 245));
        const auto reading = PreciseAim::read(scene.frame, cue, R, way(degrees + 0.5f));
        CHECK(reading.has_value());
        CHECK(reading->ring.has_value());
        CHECK_NEAR(cv::norm(*reading->ring - (cue + shot * 158.0f)), 0.0, 0.1);
        CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.08);
        CHECK(reading->error < 0.09f);
    }
}

TEST(a_ball_behind_the_cue_ball_does_not_hide_the_stick)
{
    const cv::Point2f cue(400.43f, 500.62f), shot = way(-89.6f);
    Drawing scene;
    scene.stick(cue, shot, 285.0f, 800.0f);
    scene.ball(cue, cv::Scalar(225, 240, 245));
    scene.ball(cue - shot * 54.0f, cv::Scalar(40, 90, 40));
    const auto reading = PreciseAim::read(scene.frame, cue, R, way(-90.1f));
    CHECK(reading.has_value());
    CHECK(!reading->ring.has_value());
    CHECK(reading->stickSpan > 350.0f);
    CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.06);
}

// The old search took a guide to end at a gap or well before its ring; the
// walk goes on to the ring even from an aim most of a degree off.
TEST(a_long_guide_is_followed_to_its_ring)
{
    const cv::Point2f cue(90.43f, 1300.62f), shot = way(-61.37f);
    Drawing scene;
    scene.guide(cue, cue + shot * 1210.0f);
    scene.ring(cue + shot * 1210.0f);
    scene.ball(cue, cv::Scalar(225, 240, 245));
    const auto reading = PreciseAim::read(scene.frame, cue, R, way(-61.37f + 0.4f));
    CHECK(reading.has_value());
    CHECK(reading->ring.has_value());
    CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.015);
}

TEST(nothing_drawn_gives_no_precise_aim)
{
    Drawing scene;
    scene.ball({400.43f, 700.62f}, cv::Scalar(225, 240, 245));
    CHECK(!PreciseAim::read(scene.frame, {400.43f, 700.62f}, R, way(20.0f)).has_value());
    CHECK(!PreciseAim::read(cv::Mat{}, {400.43f, 700.62f}, R, way(20.0f)).has_value());
}

// قيم-0049 #6: felt beside the ring at the right rail was found as a ball, and
// the line turned on it for the last 0.3 s of the charge.
TEST(felt_beside_the_ring_or_a_ball_is_not_a_ball)
{
    const cv::Point2f ring(851.04f, 1119.9f);
    CHECK(PreciseAim::isArtifactBeside({829.5f, 1146.5f}, 0.2f, ring, R));
    CHECK(PreciseAim::isArtifactBeside({851.5f, 1120.5f}, 0.11f, ring, R));
    // قيم-0048 #15: felt between the stick and a ball at the right rail.
    CHECK(PreciseAim::isArtifactBeside({857.05f, 1088.5f}, 0.21f, {843.2f, 1117.9f}, R));
    // The ball aimed at, a green one too, stands 38.96 px from the ring.
    CHECK(!PreciseAim::isArtifactBeside({851.04f, 1082.0f}, 0.12f, ring, R));
    // A ball of a pack, found 5 px off (قيم-0041, 230.61 s).
    CHECK(!PreciseAim::isArtifactBeside({441.5f, 321.5f}, 0.95f, {460.3f, 350.9f}, R));
}

// قيم-0048 #15 again, once found at (869.5, 1094.5): no ball's center can be
// inside the cushion, except between the jaws of a pocket.
TEST(what_is_found_inside_the_cushion_is_not_a_ball)
{
    const cv::Rect2f lines(226.45f, 672.0f, 624.6f, 1286.2f);
    CHECK(PreciseAim::isArtifactInRail({869.5f, 1094.5f}, lines, 223.0f, R));
    CHECK(PreciseAim::isArtifactInRail({367.5f, 1975.5f}, lines, 168.0f, R));
    CHECK(!PreciseAim::isArtifactInRail({855.5f, 1346.5f}, lines, 51.0f, R));
    CHECK(!PreciseAim::isArtifactInRail({835.5f, 655.5f}, lines, 44.0f, R));
    CHECK(!PreciseAim::isArtifactInRail({851.5f, 900.0f}, lines, 256.0f, R));
}

// A circle found beside the true end of the guide is left out of the aim; it
// is then no place to take balls away from either.
TEST(a_ring_that_the_aim_is_not_read_from_is_not_reported)
{
    const cv::Point2f cue(400.43f, 700.62f), shot = way(-61.37f), aside(-shot.y, shot.x);
    Drawing scene;
    scene.stick(cue, shot, 60.0f, 600.0f);
    scene.guide(cue, cue + shot * 301.0f);
    scene.ring(cue + shot * 301.0f + aside * 1.5f);
    scene.ball(cue, cv::Scalar(225, 240, 245));
    const auto reading = PreciseAim::read(scene.frame, cue, R, shot);
    CHECK(reading.has_value());
    CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.06);
    CHECK(!reading->ring.has_value());
    CHECK(reading->stickSpan > 300.0f);
}

// The guide's ends are snapped to whole pixels of the screen, however small
// the table on it.
TEST(a_small_tables_guide_is_not_trusted_more)
{
    const cv::Point2f cue(400.43f, 700.62f), shot = way(-61.37f);
    Drawing scene;
    scene.guide(cue, cue + shot * 200.0f);
    const auto usual = PreciseAim::read(scene.frame, cue, R, shot);
    const auto small = PreciseAim::read(scene.frame, cue, 0.8f * R, shot);
    CHECK(usual.has_value() && small.has_value());
    CHECK(small->error > 0.9f * usual->error);
}

namespace
{
    using Milliseconds = std::chrono::milliseconds;

    PreciseAim::Reading readingOf(float ring, float guide, float error)
    {
        PreciseAim::Reading reading;
        reading.direction = way(ring);
        reading.error = error;
        reading.ring = cv::Point2f(400.0f, 700.0f) + way(ring) * 300.0f;
        reading.reach = 300.0f;
        reading.guideAngle = guide;
        return reading;
    }
}

// The stick drew back off the felt: the later readings are poorer, but ring
// and guide show the same aim, or one turned a little.
TEST(an_aim_turned_a_little_is_not_taken_for_the_one_held)
{
    const cv::Point2f cue(400.0f, 700.0f);
    const PreciseAim::AimHold::Time start{};
    PreciseAim::AimHold hold;
    const auto best = readingOf(30.0f, 30.1f, 0.02f);
    CHECK_NEAR(degreesBetween(hold.take(best, cue, way(30.0f), R, start, false)->direction, way(30.0f)), 0.0, 1e-3);
    auto later = readingOf(30.002f, 30.1f, 0.06f);
    later.direction = way(30.08f);
    CHECK_NEAR(degreesBetween(hold.take(later, cue, way(30.0f), R, start + Milliseconds(50), false)->direction, way(30.0f)), 0.0, 1e-3);
    auto turned = readingOf(30.04f, 30.1f, 0.06f);
    CHECK_NEAR(degreesBetween(hold.take(turned, cue, way(30.0f), R, start + Milliseconds(100), false)->direction, way(30.04f)), 0.0, 1e-3);
    hold.reset();
    CHECK(hold.take(best, cue, way(30.0f), R, start, false).has_value());
    auto ringless = readingOf(30.04f, 30.13f, 0.06f);
    ringless.ring.reset();
    CHECK_NEAR(degreesBetween(hold.take(ringless, cue, way(30.0f), R, start + Milliseconds(50), false)->direction, way(30.04f)), 0.0, 1e-3);
}

// With nothing read any more the aim is kept for 0.6 s, and is then gone for
// good: not back for the frames between two looks.
TEST(a_held_aim_that_nothing_shows_any_more_does_not_come_back)
{
    const cv::Point2f cue(400.0f, 700.0f);
    const PreciseAim::AimHold::Time start{};
    PreciseAim::AimHold hold;
    CHECK(hold.take(readingOf(30.0f, 30.1f, 0.02f), cue, way(30.0f), R, start, true).has_value());
    for (int ms = 10; ms <= 2000; ms += 10)
    {
        const auto now = start + Milliseconds(ms);
        auto shown = hold.unlooked(cue, way(30.0f), R, now, true);
        if (!shown)
            shown = hold.take(std::nullopt, cue, way(30.0f), R, now, true);
        CHECK(shown.has_value() == (ms <= 600));
    }
    CHECK(hold.take(readingOf(31.0f, 31.1f, 0.2f), cue, way(31.0f), R, start + Milliseconds(2010), true).has_value());
}

TEST(a_held_aim_is_of_one_cue_ball_position)
{
    const PreciseAim::AimHold::Time start{};
    PreciseAim::AimHold hold;
    CHECK(hold.take(readingOf(30.0f, 30.1f, 0.02f), {400.0f, 700.0f}, way(30.0f), R, start, true).has_value());
    CHECK(hold.unlooked({400.2f, 700.0f}, way(30.0f), R, start + Milliseconds(10), true).has_value());
    CHECK(!hold.unlooked({402.0f, 700.0f}, way(30.0f), R, start + Milliseconds(20), true).has_value());
    CHECK(!hold.take(std::nullopt, {402.0f, 700.0f}, way(30.0f), R, start + Milliseconds(20), true).has_value());
}

TEST(precise_aims_agree_within_their_errors)
{
    PreciseAim::Reading a, b;
    a.direction = way(30.0f);
    a.error = 0.02f;
    b.direction = way(30.2f);
    b.error = 0.1f;
    CHECK(PreciseAim::agree(a, b));
    b.error = 0.02f;
    CHECK(!PreciseAim::agree(a, b));
}
