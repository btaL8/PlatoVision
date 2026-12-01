#include "Test.h"

#include "SpinIndicator.h"

#include <opencv2/imgproc.hpp>

namespace
{
    const cv::Size frameSize(400, 300);
    const cv::Rect dialRegion(100, 80, 64, 64);

    cv::Rect2d fractionOf(const cv::Rect& region)
    {
        return {double(region.x) / frameSize.width, double(region.y) / frameSize.height,
            double(region.width) / frameSize.width, double(region.height) / frameSize.height};
    }

    // White dial with a red tip marker. Tip uses ball radii, right and up positive.
    cv::Mat renderDial(std::initializer_list<cv::Point2f> tips)
    {
        cv::Mat frame(frameSize, CV_8UC3, cv::Scalar(20, 20, 20));
        const cv::Point2f center(dialRegion.x + 31.5f, dialRegion.y + 31.5f);
        constexpr float radius = 29.0f;
        cv::circle(frame, center, cvRound(radius), cv::Scalar(225, 225, 225), cv::FILLED, cv::LINE_AA);
        for (const auto& tip : tips)
            cv::circle(frame, center + cv::Point2f(tip.x, -tip.y) * radius, 4,
                cv::Scalar(40, 40, 220), cv::FILLED, cv::LINE_AA);
        return frame;
    }

    SpinReading at(cv::Point2f tip, double timestamp)
    {
        return SpinReading{tip, timestamp};
    }
}

TEST(spin_indicator_reads_the_tip_position)
{
    for (const cv::Point2f tip : {cv::Point2f(0, 0), cv::Point2f(0.5f, 0.3f),
        cv::Point2f(-0.6f, -0.2f), cv::Point2f(0.1f, -0.65f)})
    {
        const auto reading = readSpinIndicator(renderDial({tip}), fractionOf(dialRegion), 1.5);
        CHECK(reading.has_value());
        CHECK_NEAR(reading->tip.x, tip.x, 0.06);
        CHECK_NEAR(reading->tip.y, tip.y, 0.06);
        CHECK(reading->timestamp == 1.5);
    }
}

TEST(spin_indicator_rejects_ambiguous_or_missing_dials)
{
    // Two markers cannot be a single tip.
    CHECK(!readSpinIndicator(renderDial({{0.4f, 0}, {-0.4f, 0}}), fractionOf(dialRegion), 0.0));
    // No dial in the selected region.
    CHECK(!readSpinIndicator(renderDial({{0, 0}}), fractionOf({250, 150, 64, 64}), 0.0));
    // A region far from square is not a dial selection.
    CHECK(!readSpinIndicator(renderDial({{0, 0}}), fractionOf({100, 80, 64, 120}), 0.0));
    CHECK(!readSpinIndicator(cv::Mat(), fractionOf(dialRegion), 0.0));
}

TEST(spin_reading_maps_to_keypad_layout)
{
    CHECK(at({0, 0}, 0).key() == 5);
    CHECK(at({0.5f, 0}, 0).key() == 6);
    CHECK(at({-0.5f, 0}, 0).key() == 4);
    CHECK(at({0, 0.5f}, 0).key() == 8);
    CHECK(at({-0.5f, -0.5f}, 0).key() == 1);
    CHECK(at({0.15f, -0.15f}, 0).key() == 5);

    CHECK(keypadSideSpin(4) < 0.0f);
    CHECK(keypadSideSpin(5) == 0.0f);
    CHECK(keypadSideSpin(9) > 0.0f);
    CHECK(keypadSideSpin(0) == 0.0f);
}

TEST(spin_history_confirms_stable_readings_and_bridges_dropouts)
{
    SpinIndicatorHistory history;
    CHECK(!history.observe(at({0.40f, 0}, 1.00)));
    // A nearby repeat confirms and averages within a marker pixel.
    CHECK(history.observe(at({0.42f, 0}, 1.05)));
    CHECK_NEAR(history.latest(1.05)->tip.x, 0.41f, 1e-5);

    // A brief dropout keeps the last displayed tip, but not indefinitely.
    CHECK(!history.observe(std::nullopt));
    CHECK(history.latest(1.20).has_value());
    CHECK(!history.latest(1.30).has_value());
    CHECK(!history.latest(1.00).has_value());

    // A jump to another key needs a second sample before it confirms.
    CHECK(!history.observe(at({-0.40f, 0}, 2.00)));
    CHECK(history.observe(at({-0.40f, 0}, 2.10)));
    // Samples too far apart in time do not confirm each other.
    CHECK(!history.observe(at({-0.40f, 0}, 2.50)));
}
