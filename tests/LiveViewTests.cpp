#include "Test.h"

#include "LiveView.h"

#include <opencv2/imgproc.hpp>

namespace
{
    cv::Mat game(int seed)
    {
        cv::Mat frame(2460, 1080, CV_8UC3);
        cv::RNG noise(seed);
        noise.fill(frame, cv::RNG::UNIFORM, 0, 255);
        cv::GaussianBlur(frame, frame, {15, 15}, 0.0);
        return frame;
    }

    bool same(const cv::Mat& a, const cv::Mat& b)
    {
        return a.size() == b.size() && a.type() == b.type() && cv::norm(a, b, cv::NORM_INF) == 0.0;
    }
}

TEST(outside_my_turn_the_window_is_the_game_and_nothing_else)
{
    const cv::Mat live = game(1);
    cv::Mat analyzed = game(2);
    cv::line(analyzed, {200, 900}, {800, 1500}, {255, 255, 255}, 6);
    const cv::Size half(347, 790);
    cv::Mat plain;
    cv::resize(live, plain, half, 0, 0, cv::INTER_AREA);

    LiveView view;
    const LiveLearningView learning;
    const PowerAdvice advice;
    const LiveHelp help{learning, true, advice};
    for (int i = 0; i < 2; ++i)
    {
        // With help: the lines on the left, the values over both halves.
        const cv::Mat helped = view.compose(live, analyzed, 7, half, &help);
        CHECK(helped.size() == cv::Size(2 * half.width, half.height));
        CHECK(!same(helped(cv::Rect({0, 0}, half)), plain));
        CHECK(!same(helped(cv::Rect({half.width, 0}, half)), plain));

        // Without: the same game twice, to the pixel.
        const cv::Mat clean = view.compose(live, analyzed, 7, half, nullptr);
        CHECK(same(clean(cv::Rect({0, 0}, half)), plain));
        CHECK(same(clean(cv::Rect({half.width, 0}, half)), plain));
    }
}

TEST(the_window_draws_on_neither_frame_it_is_given)
{
    const cv::Mat live = game(1), analyzed = game(2);
    const cv::Mat liveBefore = live.clone(), analyzedBefore = analyzed.clone();
    LiveView view;
    const LiveLearningView learning;
    const PowerAdvice advice;
    const LiveHelp help{learning, true, advice};
    view.compose(live, analyzed, 1, live.size(), &help);
    view.compose(live, analyzed, 1, live.size(), nullptr);
    CHECK(same(live, liveBefore));
    CHECK(same(analyzed, analyzedBefore));
}

TEST(the_window_shows_the_newest_analyzed_frame)
{
    const cv::Mat live = game(1), first = game(2), second = game(3);
    const cv::Size half(347, 790);
    LiveView view;
    const LiveLearningView learning;
    const PowerAdvice advice;
    const LiveHelp help{learning, true, advice};
    const cv::Rect table(0, 400, half.width - 4, 300);     // left of the line between the halves
    const cv::Mat a = view.compose(live, first, 1, half, &help)(table).clone();
    const cv::Mat b = view.compose(live, second, 2, half, &help)(table).clone();
    CHECK(!same(a, b));
    // Before the first analysis the live frame stands in.
    cv::Mat plain;
    cv::resize(live, plain, half, 0, 0, cv::INTER_AREA);
    CHECK(same(LiveView().compose(live, cv::Mat(), 0, half, &help)(table), plain(table)));
}

TEST(the_window_marks_the_line_that_is_drawn_faint)
{
    // 11 of 13: faint after a lower share, full after a higher one.
    const cv::Mat live(2460, 1080, CV_8UC3, cv::Scalar::all(0));
    const cv::Size half(720, 1640);
    const LiveLearningView learning;
    PowerAdvice advice;
    advice.valid = true;
    advice.steady = 11.0f / 13.0f;
    const auto greens = [&](bool holds)
    {
        const LiveHelp help{learning, true, advice, holds};
        cv::Mat marks;
        const cv::Mat view = LiveView().compose(live, live, 1, half, &help);
        cv::inRange(view, cv::Scalar(110, 220, 110), cv::Scalar(130, 240, 130), marks);
        return cv::countNonZero(marks);
    };
    CHECK(greens(true) > 100);
    CHECK(greens(false) == 0);
}
