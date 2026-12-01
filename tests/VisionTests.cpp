#include "Test.h"
#include "TestTable.h"

#include "AimDetector.h"
#include "BallDetector.h"
#include "PocketDetector.h"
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
