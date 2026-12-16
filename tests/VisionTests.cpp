#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "PocketDetector.h"
#include "ReboundCalibration.h"
#include "SpeculativeWork.h"
#include "TableGeometry.h"
#include "TrajectoryPipeline.h"
#include "TrajectoryPrecision.h"
#include "TextOverlay.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <thread>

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

    // The game's ghost ring as measured on the recorded games: a white band
    // 0.77-0.97 drawn radii from its center (15.7-19.7 px on a 20.4 px
    // ball) with dark edges, drawn over whatever lies under it.
    void drawGhostRing(cv::Mat& frame, cv::Point2f center, float radius)
    {
        constexpr int shift = 4;
        const cv::Point c(cvRound(center.x * 16), cvRound(center.y * 16));
        cv::circle(frame, c, cvRound(0.99f * radius * 16), cv::Scalar(30, 50, 30), 2, cv::LINE_AA, shift);
        cv::circle(frame, c, cvRound(0.75f * radius * 16), cv::Scalar(30, 50, 30), 2, cv::LINE_AA, shift);
        cv::circle(frame, c, cvRound(0.87f * radius * 16), cv::Scalar(240, 242, 240), 4, cv::LINE_AA, shift);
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

namespace
{
    // The game's white ball: a dark outline ring at the drawn radius around a
    // body lit from the upper left, white there and tan toward the lower
    // right (recorded games: 89 balls at rest and 1888 moving, 37
    // recordings). Anti-aliased by 4 x 4 subsamples.
    void drawGameCueBall(cv::Mat& frame, cv::Point2f center, float radius)
    {
        const cv::Vec3f white(245, 245, 245), tan(110, 140, 175), outline(25, 35, 25);
        const int x0 = cvFloor(center.x - radius - 2), x1 = cvCeil(center.x + radius + 2);
        const int y0 = cvFloor(center.y - radius - 2), y1 = cvCeil(center.y + radius + 2);
        for (int y = y0; y <= y1; ++y)
            for (int x = x0; x <= x1; ++x)
            {
                cv::Vec3f sum(0, 0, 0);
                int inside = 0;
                for (int sy = 0; sy < 4; ++sy)
                    for (int sx = 0; sx < 4; ++sx)
                    {
                        const float dx = x + (sx + 0.5f) / 4.0f - 0.5f - center.x;
                        const float dy = y + (sy + 0.5f) / 4.0f - 0.5f - center.y;
                        const float r = std::hypot(dx, dy);
                        if (r > radius)
                            continue;
                        ++inside;
                        if (r > radius - 1.5f)
                        {
                            sum += outline;
                            continue;
                        }
                        const float toward = (dx + dy) / (1.41421356f * radius);
                        const float shade = std::pow(std::clamp((toward - 0.1f) / 0.9f, 0.0f, 1.0f), 1.5f);
                        sum += white * (1.0f - shade) + tan * shade;
                    }
                if (inside == 0)
                    continue;
                auto& pixel = frame.at<cv::Vec3b>(y, x);
                const float cover = inside / 16.0f;
                for (int c = 0; c < 3; ++c)
                    pixel[c] = cv::saturate_cast<uchar>(sum[c] / 16.0f + (1.0f - cover) * pixel[c]);
            }
    }
}

TEST(the_line_and_the_motion_start_at_the_center_of_the_games_shaded_cue_ball)
{
    // The brightness of a ball lit from the upper left sits above and left of
    // its center: on the recorded games 3.1-3.25 px above and 0.9-1.0 px left
    // of the circle through its outline, at rest and moving.
    const cv::Point2f cue(520.4f, 1300.7f);
    auto scene = renderScene(cue, 23.0f, {300, 800});
    drawGameCueBall(scene.frame, cue, scene.radius);
    TrajectoryPipeline pipeline;
    int frameIndex = 0;
    const auto media = [&] { return std::chrono::microseconds(1'000'000 + 25'000 * frameIndex++); };
    auto frame = scene.frame.clone();
    pipeline.process(frame, TrajectoryPipeline::Clock::now(), media());
    frame = scene.frame.clone();
    const auto stats = pipeline.process(frame, TrajectoryPipeline::Clock::now(), media());
    CHECK(stats.predictionValid);
    CHECK(!stats.prediction.cuePath.empty());
    if (!stats.prediction.cuePath.empty())
        CHECK(cv::norm(stats.prediction.cuePath.front().start - cue) < 0.4);
    CHECK(stats.measuredCue.has_value());
    if (stats.measuredCue)
        CHECK(cv::norm(*stats.measuredCue - cue) < 0.4);
}

TEST(a_tracked_moving_cue_ball_is_placed_at_the_center_of_its_outline)
{
    // BallDetector::trackCue follows the white disk; on 693 recorded moving
    // frames its center sat 0.74 px left of and 2.04 px above the circle
    // through the ball's outline. Tools that export the moving ball must
    // report the center the line and the motion log use.
    const cv::Point2f cue(520.4f, 1300.7f);
    auto scene = renderScene(cue, 23.0f, {300, 800});
    drawGameCueBall(scene.frame, cue, scene.radius);
    const DetectedBall tracked{cue + cv::Point2f(-0.74f, -2.04f), scene.radius, 1.0f, true};
    const auto center = TrajectoryPrecision::trackedCueCenter(scene.frame, tracked, scene.radius);
    CHECK(cv::norm(center - cue) < 0.4);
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

TEST(a_ball_found_inside_a_pocket_does_not_stop_the_line_into_it)
{
    // The black hole of a corner pocket was found as a dark ball inside the
    // pocket's circle before 471 of 492 owner strokes of MatchLogs
    // قيم-0001..0037, mostly 20 px from the centers of the top-right and
    // bottom-left pockets, at (864,658) and (214,1974). The drawn struck ball
    // then met it in the jaws and stopped short of the pocket: of 55 balls
    // that went in where the line showed no pocket, 28 ended on such a ball.
    // A ball whose center lies inside a pocket's circle has dropped.
    const auto rect = referenceRect();
    const cv::Point2f pocket(static_cast<float>(rect.x + rect.width), static_cast<float>(rect.y));
    const cv::Point2f object(700.0f, 830.0f);
    const cv::Point2f way = (pocket - object) * (1.0f / static_cast<float>(cv::norm(pocket - object)));
    const float degreesFromDown = static_cast<float>(std::atan2(way.x, way.y) * 180.0 / CV_PI);
    auto scene = renderScene(object - way * 340.0f, degreesFromDown, object);
    // Yellow balls: the flat red of the synthetic scene is too close to the
    // felt in gray for the circle search. One stands on the way in, inside
    // the pocket's circle (28 px from its center; nearer the frame's edge
    // the search skips circles).
    const cv::Point2f inHole = pocket - way * 28.0f;
    for (const auto& ball : {object, inHole})
        cv::circle(scene.frame, cv::Point(cvRound(ball.x * 16), cvRound(ball.y * 16)), cvRound(scene.radius * 16),
            cv::Scalar(0, 215, 235), cv::FILLED, cv::LINE_AA, 4);
    TrajectoryPipeline pipeline;
    auto frame = scene.frame.clone();
    const auto stats = pipeline.process(frame);
    CHECK(stats.predictionValid);
    CHECK(!stats.prediction.objectPath.empty());
    CHECK(stats.prediction.objectPath.back().endType == CollisionType::Pocket);
    CHECK(cv::norm(stats.prediction.objectPath.back().end - pocket) < 1.5f * testing::referencePockets()[1].radius);
}

TEST(pipeline_marks_the_best_charge_on_the_power_bar_for_a_pot)
{
    // A straight pot into the top-right pocket along its diagonal: the
    // charges are compared, the best one and its range are drawn beside the
    // game's charge bar, and where the struck ball crosses the mouth.
    const auto rect = referenceRect();
    const cv::Point2f pocket(static_cast<float>(rect.x + rect.width), static_cast<float>(rect.y));
    const cv::Point2f way(-0.70710678f, 0.70710678f);
    const cv::Point2f object = pocket + way * 300.0f;
    auto scene = renderScene(object + way * 300.0f, std::atan2(-way.x, -way.y) * 180.0f / static_cast<float>(CV_PI),
        object);
    cv::circle(scene.frame, cv::Point(cvRound(object.x * 16), cvRound(object.y * 16)), cvRound(scene.radius * 16),
        cv::Scalar(0, 215, 235), cv::FILLED, cv::LINE_AA, 4);
    TrajectoryPipeline pipeline;
    auto frame = scene.frame.clone();
    const auto stats = pipeline.process(frame);
    CHECK(stats.predictionValid);
    CHECK(stats.powerAdvice.valid);
    CHECK(stats.powerAdvice.pocket == 1);
    CHECK(stats.powerAdvice.best.has_value());
    CHECK(!stats.powerAdvice.adjustAim);
    // The advice at the charge held is read off the drawn path itself.
    CHECK(stats.powerAdvice.current.entered ==
        (stats.prediction.objectPath.back().endType == CollisionType::Pocket));
    CHECK(cv::norm(stats.powerAdvice.current.mouth - stats.prediction.objectPath.back().end) < 2.5f * scene.radius);
    const auto bar = TrajectoryPipeline::powerBar(rect);
    CHECK(bar.valid);
    const cv::Point mark(cvRound(bar.centerX + 11.0f * bar.scaleX), cvRound(bar.y(*stats.powerAdvice.best)));
    CHECK(frame.at<cv::Vec3b>(mark) != scene.frame.at<cv::Vec3b>(mark));
}

TEST(power_bar_is_where_the_charge_is_read)
{
    // The recorded layout: the bar's marker column and rows as read by
    // readShotPower.
    const auto bar = TrajectoryPipeline::powerBar({191, 638, 697, 1360});
    CHECK(bar.valid);
    CHECK_NEAR(bar.centerX, 226.5f - 76.0f / 298.0f * 622.5f, 0.01f);
    CHECK_NEAR(bar.y(0.0f), 675.5f + 302.0f / 602.0f * 1284.0f, 0.01f);
    CHECK_NEAR(bar.y(1.0f), bar.y(0.0f) + 307.0f * 1284.0f / 602.0f, 0.01f);
}

TEST(arabic_labels_render_as_a_mask)
{
    // The label's letters: ع د ّ ل, a space, ا ل ت ص و ي ب.
    const std::wstring label = adjustAimLabel;
    CHECK(label.size() == 12);
    CHECK(label.front() == 0x0639 && label[4] == L' ' && label.back() == 0x0628);
    const auto mask = renderTextMask(label, 26);
#ifdef _WIN32
    CHECK(!mask.empty());
    CHECK(mask.type() == CV_8UC1);
    CHECK(mask.rows >= 20 && mask.rows <= 60);
    CHECK(cv::countNonZero(mask) > 80);
#else
    CHECK(mask.empty());
#endif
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

TEST(cancelled_speculative_work_has_stopped_reading_when_cancel_returns)
{
    // The aim search that the pipeline starts before it knows the cue ball
    // reads the frame the preview is drawn on. A search that is not used is
    // cancelled, and it notices that only at its next check, so cancel must
    // wait for it: drawing while it still reads is a data race.
    std::atomic<bool> reading{false}, returned{false};
    {
        SpeculativeWork<int> work;
        work.start([&](const std::atomic<bool>& stop)
        {
            reading = true;
            while (!stop.load())
                std::this_thread::yield();
            std::this_thread::sleep_for(std::chrono::milliseconds(30));
            returned = true;
            return 1;
        });
        while (!reading.load())
            std::this_thread::yield();
        work.cancel();
        CHECK(returned.load());
    }
    SpeculativeWork<int> used;
    used.start([](const std::atomic<bool>&) { return 7; });
    CHECK(used.take() == 7);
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

// قيم-0049: a short guide's ends are on whole pixels and turn it; the ghost
// ball's ring is placed to a twentieth of one. The line starts along the ring,
// and stays there when a later frame shows less.
TEST(the_drawn_line_follows_the_ghost_ring_and_holds)
{
    const cv::Point2f cue(540.4f, 1100.7f);
    auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {8.0f, 0.4f});
    auto ringless = scene.frame.clone();
    // The middle of its white is 17.5 px from the center in the game.
    drawGhostRing(scene.frame, cue + scene.aim * (8.87f * scene.radius),
        0.986f * TableGeometry::drawnBallRadius(referenceRect()));
    const auto start = TrajectoryPipeline::Clock::now();
    TrajectoryPipeline pipeline;
    const auto drawn = [&](cv::Mat& frame, int milliseconds)
    {
        const auto stats = pipeline.process(frame, start + std::chrono::milliseconds(milliseconds),
            std::chrono::milliseconds(milliseconds));
        CHECK(stats.predictionValid);
        const auto& path = stats.prediction.cuePath;
        return path.empty() ? 180.0 : angleBetween(path.front().end - path.front().start, scene.aim);
    };
    CHECK_NEAR(drawn(scene.frame, 0), 0.0, 0.1);
    CHECK_NEAR(drawn(ringless, 30), 0.0, 0.1);
}

// A cue ball put down by hand again, a pixel or two on, is not where it was
// last read to a fraction of a pixel.
TEST(the_line_starts_at_the_cue_ball_after_a_small_move_by_hand)
{
    const auto start = TrajectoryPipeline::Clock::now();
    TrajectoryPipeline pipeline;
    int milliseconds = 0;
    for (const cv::Point2f cue : {cv::Point2f(540.4f, 1100.7f), cv::Point2f(541.6f, 1100.7f), cv::Point2f(543.6f, 1100.7f)})
    {
        const auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {8.0f, 0.0f});
        cv::Point2f from{};
        for (int i = 0; i < 8; ++i, milliseconds += 50)
        {
            auto frame = scene.frame.clone();
            const auto stats = pipeline.process(frame, start + std::chrono::milliseconds(milliseconds),
                std::chrono::milliseconds(milliseconds));
            if (!stats.prediction.cuePath.empty())
                from = stats.prediction.cuePath.front().start;
        }
        CHECK_NEAR(cv::norm(from - cue), 0.0, 0.7);
    }
}

// Let go of, the stroke hides guide, ring and stick until the ball moves, up
// to 0.37 s later. The line then stays on the aim as it was read, also when its
// best reading, with the stick still on the felt, was long before that.
TEST(the_read_aim_holds_from_its_best_reading_to_the_stroke)
{
    const cv::Point2f cue(540.4f, 1100.7f);
    auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {16.0f, 0.15f});
    auto withStick = renderScene(cue, 17.0f, {300, 1900}, true, {16.0f, 0.15f, true});
    for (auto* frame : {&scene.frame, &withStick.frame})
        drawGhostRing(*frame, cue + scene.aim * (16.87f * scene.radius),
            0.986f * TableGeometry::drawnBallRadius(referenceRect()));
    const auto bare = renderScene(cue, 17.0f, {300, 1900}, false).frame;
    const auto start = TrajectoryPipeline::Clock::now();
    TrajectoryPipeline pipeline;
    double off = 0.0;
    for (int milliseconds = 0; milliseconds <= 1200; milliseconds += 50)
    {
        auto frame = (milliseconds <= 100 ? withStick.frame : milliseconds <= 900 ? scene.frame : bare).clone();
        const auto stats = pipeline.process(frame, start + std::chrono::milliseconds(milliseconds),
            std::chrono::milliseconds(milliseconds));
        CHECK(stats.predictionValid);
        const auto& path = stats.prediction.cuePath;
        if (!path.empty())
            off = (std::max)(off, angleBetween(path.front().end - path.front().start, scene.aim));
    }
    CHECK_NEAR(off, 0.0, 0.05);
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

// قيم-0040, 333-340 s: a cue ball near a corner, a guide 5.6 radii long to a
// ring at the rail, and the stick 25 radii long behind the ball. The guide
// alone read -162.3 deg; the stick and the ring's center both lay at -166.7.
// The stick was looked for only within 3 degrees of the guide, so frames
// swapped between the two readings and the line shook by 4.4 degrees.
TEST(cue_stick_sets_the_aim_when_a_short_guide_is_more_than_three_degrees_off)
{
    for (const float error : {-4.5f, 4.5f, -7.0f})
    {
        const cv::Point2f cue(540.4f, 1500.7f);
        const auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {5.6f, error, true});
        const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
        CHECK(aim.valid);
        CHECK(aim.stick.valid);
        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.08);
    }
}

namespace
{
    // A wooden stick as the game draws it, 0.6 radii wide, from 2 to 32 radii
    // behind the ball, and the cue ball drawn again on top.
    void drawWoodenStick(cv::Mat& frame, cv::Point2f cue, cv::Point2f aim, float r)
    {
        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
        const cv::Point2f across(-aim.y, aim.x);
        const cv::Point2f nearEnd = cue - aim * (2.0f * r), farEnd = cue - aim * (32.0f * r);
        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
            fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
            fixed(nearEnd - across * (0.3f * r))};
        cv::fillConvexPoly(frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
        cv::circle(frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
    }
}

// قيم-0041, 908.7-909.0 s and 1851-1855 s: a guide of 4-5 radii read 10-140
// degrees off the stick on many frames, while the stick, 30 radii long on the
// felt, was found on the others. Looked for only near the guide, the stick
// was missed and the line jumped.
TEST(stick_sets_the_aim_when_a_short_guide_points_far_off)
{
    const auto rect = referenceRect();
    const cv::Point2f cue(540.4f, 1400.3f);
    for (const float error : {-12.0f, 12.0f, 140.0f})
    {
        auto scene = renderScene(cue, 35.0f, {300, 1900}, true, {5.0f, error, false});
        drawWoodenStick(scene.frame, cue, scene.aim, scene.radius);
        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, scene.radius);
        CHECK(aim.valid);
        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.3);
    }
}

// قيم-0041, 1558-1563 s: the cue ball in mid-table, the guide too short to
// read and the ring joined to its lines, the stick in plain view: no line was
// drawn for five seconds. The stick alone gives the aim, as it does at a rail.
TEST(stick_alone_gives_the_aim_in_mid_table)
{
    const auto rect = referenceRect();
    const cv::Point2f cue(540.4f, 1400.3f);
    for (const float degrees : {35.0f, -100.0f, 170.0f})
    {
        auto scene = renderScene(cue, degrees, {300, 1900}, false);
        drawWoodenStick(scene.frame, cue, scene.aim, scene.radius);
        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, scene.radius);
        CHECK(aim.valid);
        if (aim.valid)
            CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.3);
    }
}

// قيم-0041, 602-604 s: the cue ball 3 radii from the left rail, a guide 9
// radii long to a ring, and a long clear stick behind the ball lying over the
// rail and the frame, not the felt. The felt-bounded stick search found under
// 6 radii of it, so the guide alone set the aim and the line jumped 1-4
// degrees every few frames.
TEST(stick_over_the_rail_sets_the_aim_of_a_mid_length_guide)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const cv::Point2f cue(static_cast<float>(rect.x) + 3.0f * r, 1500.3f);
    for (const float error : {-2.5f, 2.5f})
    {
        auto scene = renderScene(cue, 60.0f, {700, 1900}, true, {9.0f, error, false});
        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
        const cv::Point2f across(-scene.aim.y, scene.aim.x);
        const cv::Point2f nearEnd = cue - scene.aim * (2.0f * r), farEnd = cue - scene.aim * (32.0f * r);
        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
            fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
            fixed(nearEnd - across * (0.3f * r))};
        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
        cv::circle(scene.frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, r);
        CHECK(aim.valid);
        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.3);
    }
    // The stick read there is good to about half a degree (0.26-0.79 deg off
    // the launch on three قيم-0041 strokes where the guide was within 0.4), so
    // it only overrules a guide more than a degree away.
    for (const float error : {-0.6f, 0.6f})
    {
        auto scene = renderScene(cue, 60.0f, {700, 1900}, true, {9.0f, error, false});
        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
        const cv::Point2f across(-scene.aim.y, scene.aim.x);
        const cv::Point2f nearEnd = cue - scene.aim * (2.0f * r), farEnd = cue - scene.aim * (32.0f * r);
        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
            fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
            fixed(nearEnd - across * (0.3f * r))};
        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
        cv::circle(scene.frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, r);
        CHECK(aim.valid);
        CHECK_NEAR(angleBetween(aim.direction, scene.aim), std::abs(error), 0.1);
    }
}

// قيم-0042, 324.3-324.7 s: while the owner placed the cue ball (ball in hand)
// the game drew a thin line through it across the whole table, with no stick
// and no ring. It was read as a guide 15 radii long, and the drawn aim swapped
// between 0 and 180 degrees seven times in 0.35 s. The game's guide only runs
// ahead of the ball.
TEST(a_line_through_the_cue_ball_on_both_sides_is_not_an_aim)
{
    // On the recording the line is felt-tinted, (96, 175, 101) on felt of
    // (71, 161, 76), 3 px wide, and passes 3.9 px (0.19 radii) from the
    // ball's center.
    const cv::Point2f cue(540.4f, 1500.7f);
    for (const float degrees : {90.0f, 63.0f})
        for (const int look : {0, 1, 2})
        {
            auto scene = renderScene(cue, 0.0f, {300, 1900}, false);
            const double a = degrees * CV_PI / 180.0;
            const cv::Point2f way(static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a)));
            const cv::Point2f aside = look == 2 ? cv::Point2f(-way.y, way.x) * (0.19f * scene.radius) : cv::Point2f();
            const cv::Point2f from = cue + aside - way * (12.0f * scene.radius), to = cue + aside + way * (12.0f * scene.radius);
            const cv::Scalar colors[] = {cv::Scalar(175, 205, 175), cv::Scalar(235, 240, 235), cv::Scalar(65, 154, 55)};
            cv::line(scene.frame, cv::Point(cvRound(from.x * 16), cvRound(from.y * 16)),
                cv::Point(cvRound(to.x * 16), cvRound(to.y * 16)), colors[look], look + 1, cv::LINE_AA, 4);
            cv::circle(scene.frame, cv::Point(cvRound(cue.x * 16), cvRound(cue.y * 16)), cvRound(scene.radius * 16),
                cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
            const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
            CHECK(!aim.valid);
        }
}

// On the opponent's turn (قيم-0040, 318.8-321.0 s and 349.7 s) the game draws
// the guide faint and the stick see-through: a band 10-12 px wide behind the
// ball, (165, 195, 125) on felt of (80, 170, 72), with a dark edge of
// (50, 125, 45). Unlike the 3 px table line it is not felt 0.3 radii either
// side of its middle, so it is no reason to drop the guide in front.
TEST(see_through_stick_behind_the_ball_keeps_the_faint_guide)
{
    const cv::Point2f cue(540.4f, 1500.7f);
    const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
    for (const float degrees : {100.0f, 63.0f, -150.0f})
        for (const float length : {7.7f, 12.8f})
        {
            auto scene = renderScene(cue, degrees, {300, 1900}, false);
            const float r = scene.radius;
            const cv::Point2f aim = scene.aim, across(-aim.y, aim.x);
            cv::line(scene.frame, fixed(cue + aim * (1.3f * r)), fixed(cue + aim * (length * r)),
                cv::Scalar(142, 197, 147), 3, cv::LINE_AA, 4);
            const cv::Point2f nearEnd = cue - aim * (2.0f * r), farEnd = cue - aim * (30.0f * r);
            const auto band = [&](float from, float to, const cv::Scalar& color)
            {
                const std::vector<cv::Point> outline{fixed(nearEnd + across * (from * r)),
                    fixed(farEnd + across * (from * r)), fixed(farEnd + across * (to * r)),
                    fixed(nearEnd + across * (to * r))};
                cv::fillConvexPoly(scene.frame, outline, color, cv::LINE_AA, 4);
            };
            band(-0.3f, 0.15f, cv::Scalar(125, 195, 165));
            band(0.15f, 0.3f, cv::Scalar(45, 125, 50));
            cv::circle(scene.frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
            const auto detected = AimDetector{}.detect(scene.frame, referenceRect(), cue, r);
            CHECK(detected.valid);
            if (detected.valid)
                CHECK_NEAR(angleBetween(detected.direction, aim), 0.0, 1.0);
        }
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

// Aimed into a near cushion, the game's ghost ring touches or covers the cue
// ball and no guide is drawn between them: in eight held-out matches 17 of
// 29 owner strokes from within 30 px of a rail line lost the line (MatchLogs
// قيم-0014 #16, قيم-0016 #34, قيم-0013 #56). The ring's center is where the
// ball meets the rail, so the direction to it is the aim, and the stick,
// when it shows behind the ball, sets it finer.
TEST(ghost_ring_against_the_ball_gives_the_aim_at_a_rail)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const float contactX = static_cast<float>(rect.x + rect.width) - r;
    for (const float gap : {0.9f, 1.6f, 2.6f})
        for (const float degrees : {55.0f, 90.0f, 128.0f})
            for (const bool stick : {false, true})
            {
                const cv::Point2f cue(contactX - gap * r, 1500.3f);
                auto scene = renderScene(cue, degrees, {500, 900}, false, {14.0f, 0.0f, stick});
                drawGhostRing(scene.frame, cue + scene.aim * (gap * r / scene.aim.x), r);
                const auto aim = AimDetector{}.detect(scene.frame, rect, cue, r);
                CHECK(aim.valid);
                if (aim.valid)
                    CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, stick ? 0.1 : 1.0);
            }
}

// The cue center read from the ball's lit face sits 2-4 px above and left of
// the disc the game draws (eleven near-rail strokes in MatchLogs قيم-0005,
// قيم-0008, قيم-0012, قيم-0014, قيم-0016), so the direction to a ring 1.5-2.5
// radii away is off by 3-6 degrees, past the 3 the stick is matched within.
// The stick is still found and sets the aim.
TEST(stick_sets_the_aim_when_the_ring_direction_is_off_by_the_cue_center)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const float contactX = static_cast<float>(rect.x + rect.width) - r;
    for (const float degrees : {55.0f, 90.0f, 128.0f})
        for (const cv::Point2f offset : {cv::Point2f(-1.5f, -3.5f), cv::Point2f(1.5f, 3.5f)})
        {
            const cv::Point2f cue(contactX - 1.6f * r, 1500.3f);
            auto scene = renderScene(cue, degrees, {500, 900}, false, {14.0f, 0.0f, true});
            drawGhostRing(scene.frame, cue + scene.aim * (1.6f * r / scene.aim.x), r);
            const auto aim = AimDetector{}.detect(scene.frame, rect, cue + offset, r);
            CHECK(aim.valid);
            if (aim.valid)
            {
                CHECK(aim.stick.valid);
                CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.1);
            }
        }
}

// Drawn back while charging, the stick can lie over the rail and off the
// felt, where only its wood is seen (قيم-0014 #16 at 204.8 s); a thin shaft
// gives the same. Its line is not moved by the cue center, so it is kept
// over the ring's direction.
TEST(a_rail_side_shaft_is_kept_over_an_unsteadied_ring_direction)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const float contactX = static_cast<float>(rect.x + rect.width) - r;
    const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
    for (const float degrees : {55.0f, 90.0f, 128.0f})
    {
        const cv::Point2f cue(contactX - 1.6f * r, 1500.3f);
        auto scene = renderScene(cue, degrees, {500, 900}, false);
        const cv::Point2f across(-scene.aim.y, scene.aim.x);
        const cv::Point2f nearEnd = cue - scene.aim * (14.0f * r), farEnd = cue - scene.aim * (40.0f * r);
        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.18f * r)), fixed(farEnd + across * (0.18f * r)),
            fixed(farEnd - across * (0.18f * r)), fixed(nearEnd - across * (0.18f * r))};
        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
        drawGhostRing(scene.frame, cue + scene.aim * (1.6f * r / scene.aim.x), r);
        const auto aim = AimDetector{}.detect(scene.frame, rect, cue + cv::Point2f(-1.5f, -3.5f), r);
        CHECK(aim.valid);
        if (aim.valid)
            CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 1.0);
    }
}

// Away from the rails a valid ring is only overruled by a wooden shaft
// within 10 degrees of it, about the most the cue center turns the ring's
// direction (3-6 degrees, above). The search for wood all round the ball,
// added for 0041 (1558-1563 s), found the stick where no ring or guide was
// read; it is not to replace a ring by something far off its line.
TEST(a_shaft_far_off_a_mid_table_ring_does_not_replace_it)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
    const cv::Point2f cue(540.4f, 1500.3f);
    for (const float degrees : {55.0f, 128.0f, -100.0f})
        for (const float off : {40.0f, 4.0f})
        {
            auto scene = renderScene(cue, degrees, {300, 900}, false);
            const double a = (degrees + off) * CV_PI / 180.0;
            const cv::Point2f shaft(static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a)));
            const cv::Point2f across(-shaft.y, shaft.x);
            const cv::Point2f nearEnd = cue - shaft * (14.0f * r), farEnd = cue - shaft * (40.0f * r);
            const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.18f * r)),
                fixed(farEnd + across * (0.18f * r)), fixed(farEnd - across * (0.18f * r)),
                fixed(nearEnd - across * (0.18f * r))};
            cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
            drawGhostRing(scene.frame, cue + scene.aim * (2.0f * r), r);
            const auto aim = AimDetector{}.detect(scene.frame, rect, cue, r);
            CHECK(aim.valid);
            if (aim.valid)
                CHECK_NEAR(angleBetween(aim.direction, off > 10.0f ? scene.aim : shaft), 0.0, 1.0);
        }
}

// A ball touching the cue ball is not a ghost ring: no aim without a guide.
TEST(a_ball_touching_the_cue_ball_gives_no_aim)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const cv::Point2f cue(static_cast<float>(rect.x + rect.width) - 2.6f * r, 1500.3f);
    for (const auto& color : {cv::Scalar(245, 245, 245), cv::Scalar(30, 30, 200)})
    {
        auto scene = renderScene(cue, 0.0f, {500, 900}, false);
        cv::circle(scene.frame, cv::Point(cvRound((cue.x + 0.6f * r) * 16), cvRound((cue.y + 1.9f * r) * 16)),
            cvRound(r * 16), color, cv::FILLED, cv::LINE_AA, 4);
        CHECK(!AimDetector{}.detect(scene.frame, rect, cue, r).valid);
    }
}

// The ring is where the ball meets the rail, not a ball: the drawn path
// goes on to the cushion.
TEST(pipeline_draws_the_rail_path_from_a_ghost_ring)
{
    const auto rect = referenceRect();
    const float r = 0.028f * rect.width;
    const cv::Point2f cue(static_cast<float>(rect.x + rect.width) - 2.6f * r, 1500.3f);
    auto scene = renderScene(cue, 70.0f, {500, 900}, false, {14.0f, 0.0f, true});
    drawGhostRing(scene.frame, cue + scene.aim * (1.6f * r / scene.aim.x), r);
    TrajectoryPipeline pipeline;
    const auto stats = pipeline.process(scene.frame);
    CHECK(stats.aimValid);
    CHECK(stats.predictionValid);
    CHECK(!stats.prediction.cuePath.empty());
    if (!stats.prediction.cuePath.empty())
        CHECK(stats.prediction.cuePath.front().endType == CollisionType::Cushion);
}

// قيم-0040, 114.98 s: where the guide leaves the cue ball, its edge and the
// guide were read as a ball 1.61 radii from the cue center, 0.73 radii off
// the aim; the line met it at distance zero and bent to -99 degrees for a
// frame. Its part outside the cue ball is felt. A real ball touching the cue
// ball, read as near as 1.6 radii, shows its own color there.
TEST(a_ball_sunk_into_the_cue_ball_over_felt_is_no_ball)
{
    const cv::Point2f cue(540.4f, 1500.7f);
    const auto scene = renderScene(cue, 156.6f - 90.0f, {300, 1900});
    const float r = scene.radius;
    const cv::Point2f across(-scene.aim.y, scene.aim.x);
    for (const float side : {-1.0f, 1.0f})
    {
        const cv::Point2f fake = cue + scene.aim * (1.44f * r) + across * (side * 0.73f * r);
        CHECK(AimDetector::isCueEdgeArtifact(scene.frame, cue, fake, r));
        // قيم-0041, 1557.75-1558.11 s: one nearer touching, 30 degrees off
        // the aim, bent the drawn path 60 degrees at the cue ball on 3 frames.
        const cv::Point2f touching = cue + (scene.aim * 0.87f + across * (side * 0.5f)) * (1.95f * r);
        CHECK(AimDetector::isCueEdgeArtifact(scene.frame, cue, touching, r));
    }
    // Real balls touching the cue ball, ahead and beside the aim, read up to
    // 0.4 radii too near: red, dark green, black and a white-banded stripe.
    for (const auto& color : {cv::Scalar(30, 30, 200), cv::Scalar(20, 90, 40), cv::Scalar(15, 15, 15),
             cv::Scalar(235, 235, 235)})
        for (const float degrees : {0.0f, 27.0f, -60.0f})
        {
            auto real = renderScene(cue, 156.6f - 90.0f, {300, 1900});
            const double a = degrees * CV_PI / 180.0;
            const cv::Point2f way(scene.aim.x * static_cast<float>(std::cos(a)) - scene.aim.y * static_cast<float>(std::sin(a)),
                scene.aim.x * static_cast<float>(std::sin(a)) + scene.aim.y * static_cast<float>(std::cos(a)));
            const cv::Point2f ball = cue + way * (2.0f * r);
            cv::circle(real.frame, cv::Point(cvRound(ball.x * 16), cvRound(ball.y * 16)), cvRound(r * 16), color,
                cv::FILLED, cv::LINE_AA, 4);
            for (const float read : {1.6f, 1.8f, 1.95f})
                CHECK(!AimDetector::isCueEdgeArtifact(real.frame, cue, cue + way * (read * r), r));
        }
    // Two radii or more out it does not overlap the cue ball.
    CHECK(!AimDetector::isCueEdgeArtifact(scene.frame, cue, cue + scene.aim * (2.0f * r) + across * (0.7f * r), r));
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

namespace
{
    // A striped ball seen with its band edge-on: about three quarters of the
    // inner disk white (0.76 in MatchLogs قيم-0014 at 734-740 s), as white as
    // a cue ball half hidden under the game's ghost ball.
    void stripedBall(cv::Mat& frame, cv::Point2f center, float r)
    {
        for (int y = cvFloor(center.y - r); y <= cvCeil(center.y + r); ++y)
            for (int x = cvFloor(center.x - r); x <= cvCeil(center.x + r); ++x)
            {
                const float dx = x - center.x, dy = y - center.y;
                if (dx * dx + dy * dy <= r * r)
                    frame.at<cv::Vec3b>(y, x) = std::abs(dy) < 0.15f * r
                        ? cv::Vec3b(20, 190, 230) : cv::Vec3b(245, 245, 245);
            }
    }

    // The game's ghost ball where the cue ball would meet the cushion: a
    // white ring with dark edges over the cue ball, and the ball under it
    // shaded (MatchLogs قيم-0013 720.9-724.3 s and قيم-0014 734.6-740.4 s).
    void ghostBall(cv::Mat& frame, cv::Point2f center, float r)
    {
        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
        for (int y = cvFloor(center.y - r); y <= cvCeil(center.y + r); ++y)
            for (int x = cvFloor(center.x - r); x <= cvCeil(center.x + r); ++x)
            {
                const float dx = x - center.x, dy = y - center.y;
                auto& pixel = frame.at<cv::Vec3b>(y, x);
                if (dx * dx + dy * dy <= 0.66f * 0.66f * r * r && pixel[0] > 200)
                    pixel = cv::Vec3b(200, 205, 205);
            }
        cv::circle(frame, fixed(center), cvRound(0.94f * r * 16), cv::Scalar(30, 30, 30),
            std::max(1, cvRound(0.12f * r)), cv::LINE_AA, 4);
        cv::circle(frame, fixed(center), cvRound(0.80f * r * 16), cv::Scalar(240, 240, 240),
            std::max(1, cvRound(0.20f * r)), cv::LINE_AA, 4);
        cv::circle(frame, fixed(center), cvRound(0.66f * r * 16), cv::Scalar(30, 30, 30),
            std::max(1, cvRound(0.08f * r)), cv::LINE_AA, 4);
    }

    // The cue ball 1.45 radii from the bottom cushion, the stick drawn back
    // behind it and aimed into the cushion, and a striped ball up the table.
    struct RailTouch
    {
        cv::Mat frame;
        cv::Point2f cue;
        cv::Point2f aim;
    };

    // `moved` shifts the ball along the aim (px); `tip` is how far behind the
    // ball's center the stick's tip is, in radii (inside the ball at the
    // stroke).
    RailTouch railTouch(float degrees, bool ghost, bool stripe = true, float moved = 0.0f, float tip = 3.0f)
    {
        const auto rect = referenceRect();
        const float drawn = 0.028f * rect.width;
        const double a = degrees * CV_PI / 180.0;
        const cv::Point2f aim(static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a)));
        const cv::Point2f rest(520.4f, static_cast<float>(rect.y + rect.height) - 1.45f * drawn);
        const cv::Point2f cue = rest + aim * moved;
        auto scene = renderScene(cue, 0.0f, {700, 1100}, false);
        if (stripe)
            stripedBall(scene.frame, {320.3f, 1250.6f}, drawn);
        const cv::Point2f across(-aim.y, aim.x);
        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
        const cv::Point2f nearEnd = rest - aim * (tip * drawn), farEnd = rest - aim * (33.0f * drawn);
        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * drawn)),
            fixed(farEnd + across * (0.3f * drawn)), fixed(farEnd - across * (0.3f * drawn)),
            fixed(nearEnd - across * (0.3f * drawn))};
        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
        if (ghost)
        {
            // Along the aim to where the ball's edge meets the cushion.
            const float travel = (static_cast<float>(rect.y + rect.height) - drawn - cue.y) / aim.y;
            ghostBall(scene.frame, cue + aim * travel, drawn);
        }
        return {scene.frame, cue, aim};
    }
}

// Aiming into a near cushion, the game draws its ghost ball over the cue ball.
// The cue ball was then not found (قيم-0013 #53) or a striped ball was taken
// for it (قيم-0014 #47), and the guide vanished for 3.4 and 5.8 s before the
// stroke. The ball does not move while it is aimed, so it stays where it was
// last seen clean while that spot stays white.
TEST(the_cue_ball_under_the_games_ghost_ball_at_a_cushion_stays_where_it_rests)
{
    // With a striped ball on the table (قيم-0014) and without one (قيم-0013).
    for (const bool stripe : {true, false})
    {
        TrajectoryPipeline pipeline;
        int frameIndex = 0;
        const auto media = [&] { return std::chrono::microseconds(1'000'000 + 16'667 * frameIndex++); };
        auto clean = railTouch(25.0f, false, stripe);
        const auto first = pipeline.process(clean.frame, TrajectoryPipeline::Clock::now(), media());
        CHECK(first.cueFound);
        CHECK(!first.cueHeld);
        CHECK(first.predictionValid);
        CHECK(first.measuredCue.has_value());
        if (!first.measuredCue || first.prediction.cuePath.empty())
            return;
        CHECK_NEAR(first.measuredCue->x, clean.cue.x, 1.0);
        CHECK_NEAR(first.measuredCue->y, clean.cue.y, 1.0);

        int held = 0;
        for (const float degrees : {25.0f, 25.0f, 18.0f, -20.0f, -20.0f, 30.0f})
        {
            auto shot = railTouch(degrees, true, stripe);
            const auto stats = pipeline.process(shot.frame, TrajectoryPipeline::Clock::now(), media());
            CHECK(stats.cueFound);
            CHECK(stats.cueHeld);
            held += stats.cueHeld;
            // The guide starts where the ball was last seen clear.
            CHECK(!stats.prediction.cuePath.empty());
            if (!stats.prediction.cuePath.empty())
            {
                CHECK_NEAR(stats.prediction.cuePath.front().start.x, first.prediction.cuePath.front().start.x, 0.01);
                CHECK_NEAR(stats.prediction.cuePath.front().start.y, first.prediction.cuePath.front().start.y, 0.01);
            }
            CHECK(!stats.motion.moving);
            CHECK(stats.aimValid);
            if (stats.aimValid)
                CHECK_NEAR(angleBetween(stats.aim.direction, shot.aim), 0.0, 2.0);
            CHECK(stats.predictionValid);
        }
        CHECK(held > 0);
    }
}

// At the stroke the stick's tip touches the ball and it moves a few pixels,
// the ghost ball gone (قيم-0013 at 42.07 and 117.16 s). Found at its spot,
// the ball is measured as before: the motion starts on the next frame, and
// no guide is drawn from a ball that has left.
TEST(a_struck_ball_found_at_its_spot_starts_the_motion_on_time)
{
    TrajectoryPipeline pipeline;
    int frameIndex = 0;
    const auto media = [&] { return std::chrono::microseconds(1'000'000 + 25'000 * frameIndex++); };
    auto clean = railTouch(25.0f, false, false);
    CHECK(pipeline.process(clean.frame, TrajectoryPipeline::Clock::now(), media()).cueFound);
    // Aimed for 0.75 s under the ghost ball.
    for (int i = 0; i < 30; ++i)
    {
        auto aimed = railTouch(25.0f, true, false);
        const auto stats = pipeline.process(aimed.frame, TrajectoryPipeline::Clock::now(), media());
        CHECK(stats.predictionValid);
    }
    // The tip 0.2 radii behind the center: 0.83 of the ball's disk white.
    auto struck = railTouch(25.0f, false, false, 2.5f, 0.2f);
    const auto touched = pipeline.process(struck.frame, TrajectoryPipeline::Clock::now(), media());
    CHECK(touched.cueFound);
    auto gone = railTouch(25.0f, false, false, 8.0f, 0.2f);
    const auto leaving = pipeline.process(gone.frame, TrajectoryPipeline::Clock::now(), media());
    CHECK(leaving.cueFound);
    CHECK(leaving.motion.moving);
    CHECK(!leaving.predictionValid);
}

// The held spot must still hold a white ball: a cue ball that left it (a
// pocketed ball, a ball in hand) is not drawn from there.
TEST(a_cue_ball_gone_from_its_spot_is_not_held_there)
{
    TrajectoryPipeline pipeline;
    int frameIndex = 0;
    const auto media = [&] { return std::chrono::microseconds(1'000'000 + 16'667 * frameIndex++); };
    auto clean = railTouch(25.0f, false);
    const auto first = pipeline.process(clean.frame, TrajectoryPipeline::Clock::now(), media());
    CHECK(first.cueFound);

    // The same table with felt where the cue ball was.
    auto gone = railTouch(25.0f, false);
    const float drawn = 0.028f * referenceRect().width;
    cv::circle(gone.frame, gone.cue, cvRound(1.2f * drawn), cv::Scalar(40, 140, 30), cv::FILLED);
    const auto stats = pipeline.process(gone.frame, TrajectoryPipeline::Clock::now(), media());
    CHECK(!stats.cueHeld);
    if (stats.measuredCue)
        CHECK(cv::norm(*stats.measuredCue - clean.cue) > 5.0f * drawn);
}

namespace
{
    // The cue ball at rest on open felt, aimed with a long guide and the
    // stick (a steady aim), or with neither: the game hides both once the
    // power is let go, 0.1-0.37 s before the ball moves (MatchLogs قيم-0037,
    // near-rail strokes of eight replays).
    testing::SyntheticScene openTableAim(float degrees, bool shown, cv::Point2f cue = {540.0f, 1500.0f})
    {
        testing::SceneOptions options;
        options.guideLength = 20.0f;
        options.stick = shown;
        return renderScene(cue, degrees, {760.0f, 980.0f}, shown, options);
    }

    // The game's power bar left of the table: yellow at the top, red at the
    // bottom, and the pale marker `fraction` of the way down, where
    // TrajectoryPipeline::readShotPower looks for them.
    void drawPowerBar(cv::Mat& frame, const cv::Rect& tableRect, float fraction)
    {
        const auto bounds = ReboundCalibration::contactBounds(tableRect).reference;
        const float centerX = bounds.x - 76.0f / 298.0f * bounds.width;
        const float topY = bounds.y + 302.0f / 602.0f * bounds.height;
        const float scaleX = bounds.width / 298.0f, scaleY = bounds.height / 602.0f;
        const int left = cvRound(centerX - 9.0f * scaleX), right = cvRound(centerX + 9.0f * scaleX);
        for (int row = 0; row < 308; ++row)
        {
            const int y = cvRound(topY + row * scaleY);
            const cv::Scalar color = row < 110 ? cv::Scalar(40, 200, 230) :
                (row < 200 ? cv::Scalar(30, 140, 230) : cv::Scalar(30, 40, 230));
            cv::line(frame, {left, y}, {right, y}, color, std::max(1, cvCeil(scaleY)));
        }
        const int marker = cvRound(fraction * 307.0f);
        const int inner = cvRound(3.0f * scaleX);
        cv::rectangle(frame, cv::Point(cvRound(centerX) - inner, cvRound(topY + marker * scaleY)),
            cv::Point(cvRound(centerX) + inner, cvRound(topY + (marker + 5) * scaleY)),
            cv::Scalar(235, 235, 235), cv::FILLED);
    }
}

TEST(charge_is_read_between_the_rows_of_the_bar)
{
    // A row of the bar is 2.13 px, 0.5 % of a half charge's launch speed. The
    // marker's edge lies between pixels on the video; its brightness says
    // where. Full pull is the bar's end and reads 0.9805 as before.
    const auto rect = referenceRect();
    const auto bar = TrajectoryPipeline::powerBar(rect);
    const auto readAt = [&](float edge)
    {
        cv::Mat frame(2400, 1080, CV_8UC3, cv::Scalar(10, 12, 14));
        drawPowerBar(frame, rect, 0.99f);
        const int from = cvRound(bar.centerX - 3.0f * bar.scaleX) - 1, to = cvRound(bar.centerX + 3.0f * bar.scaleX) + 1;
        for (int y = cvRound(bar.topY); y < cvRound(bar.y(1.0f)); ++y)
        {
            // How much of this pixel row the marker and all below it cover.
            const float share = std::clamp(static_cast<float>(y) + 0.5f - edge, 0.0f, 1.0f);
            cv::line(frame, {from, y}, {to, y}, cv::Scalar(20 + 145 * share, 130 + 40 * share, 232 - 55 * share), 1);
        }
        return TrajectoryPipeline::readShotPower(frame, rect);
    };
    std::vector<float> read;
    for (int i = 0; i < 16; ++i)
    {
        const auto power = readAt(1700.0f + 0.25f * i);
        CHECK(power.has_value());
        read.push_back(power.value_or(0.0f));
    }
    for (std::size_t i = 1; i < read.size(); ++i)
        CHECK_NEAR(read[i] - read[i - 1], 0.25 / (307.0 * bar.scaleY), 0.0002);
    CHECK_NEAR(read[0], (1700.0 - bar.topY) / (307.0 * bar.scaleY), 0.0025);
}

TEST(the_line_holds_from_the_release_until_the_ball_moves)
{
    TrajectoryPipeline pipeline;
    int frameIndex = 0;
    const auto media = [&] { return std::chrono::microseconds(1'000'000 + 25'000 * frameIndex++); };
    LiveAnalysisStats aimed;
    for (int i = 0; i < 8; ++i)
    {
        auto scene = openTableAim(152.0f, true);
        drawPowerBar(scene.frame, referenceRect(), 0.3f);
        aimed = pipeline.process(scene.frame, TrajectoryPipeline::Clock::now(), media());
    }
    CHECK(aimed.predictionValid);
    CHECK(aimed.aimSteady);
    CHECK(aimed.shotPower.has_value());
    if (aimed.shotPower)
        CHECK_NEAR(*aimed.shotPower, 0.3, 0.01);
    if (!aimed.predictionValid || aimed.prediction.cuePath.empty())
        return;

    // 0.4 s with neither guide, stick nor power bar: the same line, with
    // the power it was charged to, drawn as steady.
    for (int i = 0; i < 16; ++i)
    {
        auto released = openTableAim(152.0f, false);
        const auto stats = pipeline.process(released.frame, TrajectoryPipeline::Clock::now(), media());
        CHECK(stats.predictionValid);
        CHECK(stats.aimSteady);
        CHECK(stats.aimHeld);
        CHECK(!stats.aimValid);
        CHECK(!stats.shotPower.has_value());
        CHECK(stats.prediction.cuePath.size() == aimed.prediction.cuePath.size());
        if (!stats.prediction.cuePath.empty())
        {
            CHECK_NEAR(stats.prediction.cuePath.front().end.x, aimed.prediction.cuePath.front().end.x, 0.01);
            CHECK_NEAR(stats.prediction.cuePath.front().end.y, aimed.prediction.cuePath.front().end.y, 0.01);
            CHECK_NEAR(stats.prediction.cuePath.back().end.x, aimed.prediction.cuePath.back().end.x, 0.01);
            CHECK_NEAR(stats.prediction.cuePath.back().end.y, aimed.prediction.cuePath.back().end.y, 0.01);
        }
    }
}

TEST(a_held_line_ends_after_half_a_second_or_when_the_ball_leaves_its_spot)
{
    for (const bool moved : {false, true})
    {
        TrajectoryPipeline pipeline;
        int frameIndex = 0;
        const auto media = [&] { return std::chrono::microseconds(1'000'000 + 25'000 * frameIndex++); };
        for (int i = 0; i < 8; ++i)
        {
            auto scene = openTableAim(152.0f, true);
            CHECK(pipeline.process(scene.frame, TrajectoryPipeline::Clock::now(), media()).aimSteady);
        }
        if (moved)
        {
            // A ball in hand set down three radii away: nothing is held there.
            auto placed = openTableAim(152.0f, false, {540.0f, 1560.0f});
            CHECK(!pipeline.process(placed.frame, TrajectoryPipeline::Clock::now(), media()).predictionValid);
            continue;
        }
        // No guide for a full second at the same spot.
        LiveAnalysisStats last;
        for (int i = 0; i < 40; ++i)
        {
            auto released = openTableAim(152.0f, false);
            last = pipeline.process(released.frame, TrajectoryPipeline::Clock::now(), media());
        }
        CHECK(!last.predictionValid);
    }
}

// A new aim read from a short guide alone is drawn as read, not hidden by the
// steady aim held a moment before: the player turned the stick.
TEST(a_new_unsteady_aim_replaces_a_held_line)
{
    TrajectoryPipeline pipeline;
    int frameIndex = 0;
    const auto media = [&] { return std::chrono::microseconds(1'000'000 + 25'000 * frameIndex++); };
    for (int i = 0; i < 8; ++i)
    {
        auto scene = openTableAim(152.0f, true);
        CHECK(pipeline.process(scene.frame, TrajectoryPipeline::Clock::now(), media()).aimSteady);
    }
    testing::SceneOptions shortGuide;
    shortGuide.guideLength = 6.0f;
    auto turned = renderScene({540.0f, 1500.0f}, 125.0f, {760.0f, 980.0f}, true, shortGuide);
    const auto stats = pipeline.process(turned.frame, TrajectoryPipeline::Clock::now(), media());
    CHECK(stats.aimValid);
    CHECK(!stats.aimSteady);
    if (stats.aimValid)
        CHECK_NEAR(angleBetween(stats.aim.direction, turned.aim), 0.0, 1.0);
}
