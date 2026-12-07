#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "PocketDetector.h"
#include "TableGeometry.h"
#include "TrajectoryPipeline.h"
#include "TrajectoryPrecision.h"

#include <algorithm>

namespace
{
    using testing::referenceRect;
    using testing::renderScene;

    const DetectedBall* findCue(const std::vector<DetectedBall>& balls)
    {
        const auto cue = std::find_if(balls.begin(), balls.end(),
            [](const DetectedBall& ball) { return ball.isCueBall; });
        return cue == balls.end() ? nullptr : &*cue;
    }

    double angleBetween(cv::Point2f a, cv::Point2f b)
    {
        return std::abs(std::atan2(a.x * b.y - a.y * b.x, a.dot(b))) * 180.0 / CV_PI;
    }
}

TEST(pocket_detector_finds_all_six_pockets)
{
    const auto scene = renderScene({540.3f, 1100.6f}, 20.0f, {600, 1600});
    PocketDetector detector;
    const auto pockets = detector.detect(scene.frame, referenceRect());
    CHECK(pockets.size() == 6);
}

TEST(ball_detector_finds_the_cue_ball)
{
    const cv::Point2f cue(540.3f, 1100.6f);
    const auto scene = renderScene(cue, 20.0f, {600, 1600});
    auto balls = BallDetector{}.detect(scene.frame, referenceRect());
    const auto* found = findCue(balls);
    CHECK(found != nullptr);
    CHECK_NEAR(found->radius, scene.radius, 0.25f * scene.radius);
    CHECK(cv::norm(found->center - cue) < 1.5);

    auto refined = *found;
    TrajectoryPrecision::refineCueCenter(scene.frame, refined);
    CHECK(cv::norm(refined.center - cue) < 0.5);
}

TEST(cue_center_is_refined_from_a_detection_that_took_in_the_shadow)
{
    // A lit cue ball, darker toward the bottom, with its shadow below it, as
    // in the recorded games: the white disk is 16.5 pixels across a detected
    // radius of 18. There a full-frame detection near the bottom rail took
    // in the shadow and sat 0.30-0.37 radii below the ball.
    const float radius = 18.0f, white = 16.5f;
    const cv::Point2f ball(60.3f, 55.7f);
    cv::Mat frame(130, 120, CV_8UC3, cv::Scalar(40, 140, 30));
    cv::circle(frame, cv::Point(cvRound(ball.x), cvRound(ball.y + 0.35f * radius)),
        cvRound(white), cv::Scalar(15, 45, 15), cv::FILLED);
    for (int y = 0; y < frame.rows; ++y)
        for (int x = 0; x < frame.cols; ++x)
        {
            const float dx = x - ball.x, dy = y - ball.y;
            if (dx * dx + dy * dy > white * white)
                continue;
            const float shade = (std::max)(0.0f, (dy / white - 0.2f) / 0.8f);
            const auto level = cv::saturate_cast<uchar>(244.0f - 70.0f * shade);
            frame.at<cv::Vec3b>(y, x) = {level, level, level};
        }

    // The center an accurate detection gives.
    DetectedBall accurate{ball, radius, 1.0f, true};
    cv::Point2f accurateMotion;
    TrajectoryPrecision::refineCueCenter(frame, accurate, &accurateMotion);

    DetectedBall detected{ball + cv::Point2f(0.06f, 0.37f) * radius, radius, 1.0f, true};
    auto refined = detected;
    cv::Point2f motion;
    TrajectoryPrecision::refineCueCenter(frame, refined, &motion);
    CHECK(cv::norm(refined.center - accurate.center) < 0.02 * radius);
    CHECK(cv::norm(motion - accurateMotion) < 0.02 * radius);

    // A detection most of a radius off the ball is not the ball: it is kept.
    DetectedBall far{ball + cv::Point2f(0.0f, 0.8f) * radius, radius, 1.0f, true};
    auto kept = far;
    TrajectoryPrecision::refineCueCenter(frame, kept, &motion);
    CHECK(kept.center == far.center);
    CHECK(motion == far.center);
}

TEST(aim_detector_recovers_the_guide_direction)
{
    for (const float degrees : {-63.0f, -31.5f, -7.25f, 0.0f, 12.4f, 37.9f, 71.0f, 151.0f, 205.3f})
    {
        const cv::Point2f cue(520.4f, 1300.7f);
        const auto scene = renderScene(cue, degrees, {300, 800});
        const auto balls = BallDetector{}.detect(scene.frame, referenceRect());
        const auto* found = findCue(balls);
        CHECK(found != nullptr);
        auto refined = *found;
        TrajectoryPrecision::refineCueCenter(scene.frame, refined);
        const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), found->center, refined.radius);
        CHECK(aim.valid);
        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.25);
    }
}

TEST(aim_detector_reports_no_guide_when_none_is_drawn)
{
    const cv::Point2f cue(520.4f, 1300.7f);
    const auto scene = renderScene(cue, 0.0f, {300, 800}, false);
    const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
    CHECK(!aim.valid);
}

TEST(pipeline_draws_a_prediction_on_a_synthetic_table)
{
    const auto scene = renderScene({520.4f, 1300.7f}, 23.0f, {300, 800});
    auto frame = scene.frame.clone();
    TrajectoryPipeline pipeline;
    const auto stats = pipeline.process(frame);
    CHECK(stats.tableRect == referenceRect());
    CHECK(stats.pocketCount == 6);
    CHECK(stats.cueFound);
    CHECK(stats.aimValid);
    CHECK(stats.geometryValid);
    CHECK(stats.predictionValid);

    cv::Mat difference;
    cv::absdiff(frame, scene.frame, difference);
    cv::cvtColor(difference, difference, cv::COLOR_BGR2GRAY);
    CHECK(cv::countNonZero(difference) > 500);
}

TEST(live_ball_radius_comes_from_the_table_not_the_circle_fit)
{
    // In recorded games the circle fit of the still cue ball read 17.2-18.6
    // pixels on some shots and 19.9-22.3 on others, while the touching balls
    // of every opening rack sat 40.8 pixels apart on a 697-pixel-wide table.
    // Motion limits, pocket gaps and the shot files are in ball radii, so
    // they must not follow the fit.
    std::vector<float> radii;
    for (const float drawn : {17.5f, 21.5f})
    {
        testing::SceneOptions options;
        options.cueRadius = drawn;
        const auto scene = renderScene({520.4f, 1300.7f}, 23.0f, {300, 800}, true, options);
        auto frame = scene.frame.clone();
        TrajectoryPipeline pipeline;
        const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(),
            std::chrono::microseconds(1'000'000));
        CHECK(stats.cueFound);
        CHECK(stats.geometryValid);
        radii.push_back(stats.cueRadius);
    }
    CHECK_NEAR(radii[0], 20.4f, 0.05f);
    CHECK_NEAR(radii[1], 20.4f, 0.05f);
}

TEST(parallel_aim_draws_the_same_preview_as_serial_aim)
{
    // A still cue ball reuses the aim started from the previous frame. A
    // moved ball cannot reuse it. Both must match a serial pipeline exactly.
    const auto first = renderScene({520.4f, 1300.7f}, 23.0f, {300, 800});
    const auto rotated = renderScene({520.4f, 1300.7f}, 41.0f, {300, 800});
    const auto moved = renderScene({560.2f, 1250.3f}, 41.0f, {300, 800});
    TrajectoryPipeline parallel, serial;
    serial.setParallelAim(false);
    int reused = 0;
    for (const auto* scene : {&first, &first, &rotated, &moved, &moved})
    {
        auto a = scene->frame.clone(), b = scene->frame.clone();
        const auto fast = parallel.process(a);
        const auto slow = serial.process(b);
        reused += fast.aimReused;
        CHECK(!slow.aimReused);
        CHECK(fast.aimValid == slow.aimValid);
        CHECK(fast.aimConfidence == slow.aimConfidence);
        CHECK(fast.predictionValid == slow.predictionValid);
        CHECK(cv::norm(a, b, cv::NORM_INF) == 0.0);
    }
    // Every frame after the first, except the one where the ball moved.
    CHECK(reused == 3);
}

TEST(pipeline_handles_frames_without_a_table)
{
    cv::Mat frame(800, 400, CV_8UC3, cv::Scalar(20, 20, 20));
    TrajectoryPipeline pipeline;
    const auto stats = pipeline.process(frame);
    CHECK(stats.tableRect.empty());
    CHECK(!stats.predictionValid);

    cv::Mat empty;
    CHECK(!pipeline.process(empty).predictionValid);
}

TEST(table_detection_follows_a_moved_or_resized_table)
{
    const auto scene = renderScene({520.4f, 1300.7f}, 23.0f, {300, 800});
    TrajectoryPipeline pipeline;
    auto frame = scene.frame.clone();
    CHECK(pipeline.process(frame).tableRect == referenceRect());
    frame = scene.frame.clone();
    CHECK(pipeline.process(frame).tableRect == referenceRect());

    for (const cv::Point shift : {cv::Point(3, -2), cv::Point(-60, 140), cv::Point(0, 0)})
    {
        cv::Mat moved;
        const cv::Mat translation = (cv::Mat_<double>(2, 3) << 1, 0, shift.x, 0, 1, shift.y);
        cv::warpAffine(scene.frame, moved, translation, scene.frame.size(), cv::INTER_NEAREST,
            cv::BORDER_CONSTANT, cv::Scalar(40, 70, 110));
        CHECK(pipeline.process(moved).tableRect == referenceRect() + shift);
    }

    // A larger felt area that extends past the search margin.
    cv::Mat larger = scene.frame.clone();
    const cv::Rect grown(100, 500, 900, 1700);
    cv::rectangle(larger, grown, cv::Scalar(40, 140, 30), cv::FILLED);
    CHECK(pipeline.process(larger).tableRect == grown);
}

TEST(table_is_found_again_after_felt_without_pockets)
{
    // Live session 2026-12-04 12:24: during a switch between table themes the
    // largest felt-colored area was a 64 x 59 icon at the bottom of the
    // screen. The search around the previous rectangle kept finding that
    // icon, so the real table was never searched for again and nothing was
    // drawn for the remaining two minutes.
    const cv::Rect icon(961, 2300, 64, 59);
    cv::Mat menu(2400, 1080, CV_8UC3, cv::Scalar(40, 70, 110));
    cv::rectangle(menu, icon, cv::Scalar(40, 140, 30), cv::FILLED);
    TrajectoryPipeline pipeline;
    const auto first = pipeline.process(menu);
    CHECK(first.tableRect == icon);
    CHECK(first.pocketCount != 6);

    auto scene = renderScene({520.4f, 1300.7f}, 23.0f, {300, 800});
    cv::rectangle(scene.frame, icon, cv::Scalar(40, 140, 30), cv::FILLED);
    const auto stats = pipeline.process(scene.frame);
    CHECK(stats.tableRect == referenceRect());
    CHECK(stats.pocketCount == 6);
    CHECK(stats.predictionValid);
}

TEST(cue_stick_axis_lies_on_the_aim)
{
    for (const float degrees : {-38.0f, -12.6f, 0.0f, 7.3f, 21.9f, 44.0f})
    {
        const cv::Point2f cue(540.4f, 1500.7f);
        const auto scene = renderScene(cue, degrees, {300, 1900}, true, {14.0f, 0.0f, true});
        const auto stick = AimDetector::measureCueStick(scene.frame, cue, scene.radius, scene.aim);
        CHECK(stick.valid);
        CHECK_NEAR(angleBetween(stick.direction, scene.aim), 0.0, 0.05);
        CHECK_NEAR(stick.nearest / scene.radius, 2.0, 0.75);
        CHECK(stick.farthest / scene.radius > 25.0);
    }
}

// The dancing preview in the recorded games came from short guides: a pixel
// of edge error turns a guide a few radii long by most of a degree. The long
// cue stick behind the ball must hold the aim on the shot line.
TEST(cue_stick_steadies_a_short_skewed_guide)
{
    for (const float error : {-0.8f, 0.8f})
    {
        const cv::Point2f cue(540.4f, 1500.7f);
        const auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {4.5f, error, true});
        const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
        CHECK(aim.valid);
        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.08);
    }
    // Without the stick the same guide is followed, error and all.
    const cv::Point2f cue(540.4f, 1500.7f);
    const auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {4.5f, 0.8f, false});
    const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
    CHECK(aim.valid);
    CHECK(angleBetween(aim.direction, scene.aim) > 0.4);
}

// The owner's 1v1 match 13 of December 6-7 (MatchLogs قيم-0013, 620-628 s):
// the cue ball rested against a rail, no guide was drawn, and while the
// owner charged the shot the wooden stick drew back until its tip was about
// 14 ball radii from the ball. The rail-side search only looked 12 radii out
// and wanted the tip within 5, so the line went out until the shot.
TEST(drawn_back_stick_gives_the_aim_when_the_ball_rests_against_a_rail)
{
    const auto rect = referenceRect();
    for (const float gap : {8.0f, 14.5f})
    {
        for (const float degrees : {-35.0f, -60.0f, -80.0f})
        {
            const float r = 0.028f * rect.width;
            const cv::Point2f cue(static_cast<float>(rect.x) + r + 1.0f, 1500.3f);
            auto scene = renderScene(cue, 0.0f, {700, 1900}, false);
            const double a = degrees * CV_PI / 180.0;
            const cv::Point2f aim(static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a)));
            const cv::Point2f across(-aim.y, aim.x);
            const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
            const cv::Point2f nearEnd = cue - aim * (gap * r), farEnd = cue - aim * ((gap + 30.0f) * r);
            const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
                fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
                fixed(nearEnd - across * (0.3f * r))};
            cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
            const auto detected = AimDetector{}.detect(scene.frame, rect, cue, r);
            CHECK(detected.valid);
            if (detected.valid)
                CHECK_NEAR(angleBetween(detected.direction, aim), 0.0, 1.0);
        }
    }
}

// At full charge the owner's stick in MatchLogs قيم-0013 (622.7-625.2 s)
// starts its wood 15.75 drawn radii (321 px) from the ball. The circle fit
// reads the ball 17.2-22.3 px on a 20.4 px drawn ball, so a reach counted in
// fitted radii lost the stick whenever the fit read below about 20 px.
TEST(full_charge_stick_at_a_rail_does_not_depend_on_the_fitted_radius)
{
    const auto rect = referenceRect();
    const float drawn = TableGeometry::drawnBallRadius(rect);
    const cv::Point2f cue(static_cast<float>(rect.x) + drawn + 1.0f, 1500.3f);
    for (const float degrees : {-35.0f, -80.0f})
    {
        auto scene = renderScene(cue, 0.0f, {700, 1900}, false);
        const double a = degrees * CV_PI / 180.0;
        const cv::Point2f aim(static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a)));
        const cv::Point2f across(-aim.y, aim.x);
        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
        const cv::Point2f nearEnd = cue - aim * (15.75f * drawn), farEnd = cue - aim * (45.0f * drawn);
        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * drawn)),
            fixed(farEnd + across * (0.3f * drawn)), fixed(farEnd - across * (0.3f * drawn)),
            fixed(nearEnd - across * (0.3f * drawn))};
        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
        for (const float fitted : {0.95f * drawn, drawn, 1.05f * drawn})
        {
            const auto detected = AimDetector{}.detect(scene.frame, rect, cue, fitted);
            CHECK(detected.valid);
            if (detected.valid)
                CHECK_NEAR(angleBetween(detected.direction, aim), 0.0, 1.0);
        }
    }
}

// The stick's tip and its rail crossing were read as balls; a real ball
// under the stick must stay.
TEST(stick_artifacts_are_told_from_real_balls)
{
    const cv::Point2f cue(540.4f, 1500.7f);
    const float degrees = 12.0f;
    const auto plain = renderScene(cue, degrees, {300, 1900}, true, {14.0f, 0.0f, true});
    const auto stick = AimDetector::measureCueStick(plain.frame, cue, plain.radius, plain.aim);
    CHECK(stick.valid);
    const float r = plain.radius;
    // Points on the stick over felt, the tip included.
    for (const float behind : {2.3f, 10.0f, 22.0f})
        CHECK(AimDetector::isStickArtifact(plain.frame, stick, cue, cue - plain.aim * (behind * r), r, {}));
    // Off the stick: not the stick's business.
    const cv::Point2f across(-plain.aim.y, plain.aim.x);
    CHECK(!AimDetector::isStickArtifact(plain.frame, stick, cue, cue - plain.aim * (10.0f * r) + across * (3.0f * r), r, {}));

    // Where the stick crosses a cushion: a center in the cushion is no ball.
    const cv::Point2f atRail = cue - plain.aim * (20.0f * r);
    const cv::Rect2f bounds(atRail.x + r, 600.0f, 400.0f, 1000.0f);
    CHECK(AimDetector::isStickArtifact(cv::Mat(plain.frame.size(), CV_8UC3, cv::Scalar(40, 70, 110)),
        stick, cue, atRail, r, bounds));

    // Just inside the contact lines, where the measured stick ends: the
    // cushion nose under the stick, not a ball. A red ball at the same spot
    // half way along the stick is real.
    const cv::Point2f stickEnd = cue - plain.aim * (stick.farthest - 0.5f * r);
    const cv::Rect2f endBounds(stickEnd.x + 0.3f * r, 600.0f, 400.0f, 1000.0f);
    CHECK(AimDetector::isStickArtifact(plain.frame, stick, cue, stickEnd, r, endBounds));
    {
        auto scene = renderScene(cue, degrees, {300, 1900}, true, {14.0f, 0.0f, true});
        const cv::Point2f ball = cue - scene.aim * (12.0f * r);
        cv::circle(scene.frame, ball, cvRound(r), cv::Scalar(30, 30, 200), cv::FILLED, cv::LINE_AA);
        const cv::Rect2f nearBall(ball.x + 0.3f * r, 600.0f, 400.0f, 1000.0f);
        CHECK(!AimDetector::isStickArtifact(scene.frame, stick, cue, ball, r, nearBall));
    }

    // A red ball and a green ball (darker than the felt, as in the game)
    // under the stick, 12 radii behind.
    for (const auto& color : {cv::Scalar(30, 30, 200), cv::Scalar(20, 90, 40)})
    {
        auto scene = renderScene(cue, degrees, {300, 1900}, true, {14.0f, 0.0f, true});
        const cv::Point2f ball = cue - scene.aim * (12.0f * r) + across * (0.3f * r);
        cv::circle(scene.frame, ball, cvRound(r), color, cv::FILLED, cv::LINE_AA);
        CHECK(!AimDetector::isStickArtifact(scene.frame, stick, cue, ball, r, {}));
    }
}
