#include <iostream>
#include "BallDetector.h"
#include "FastHough.h"
#include <algorithm>
#include <cmath>
#include <optional>
#include <cstring>

namespace
{
    bool isFelt(const cv::Vec3b& pixel)
    {
        return pixel[0] >= 35 && pixel[0] <= 90 &&
            pixel[1] >= 50 && pixel[2] >= 40;
    }

    bool surroundedByLighterFelt(
        const cv::Mat& hsv, int x, int y, float radius, float meanValue)
    {
        // A green object ball can share the hue of the table. Confirm the
        // dark circular interior against the felt around its outline.
        const int outer = cvRound(1.6f * radius);
        const int diagonal = cvRound(0.7071068f * outer);
        const cv::Point offsets[]{
            {outer, 0}, {-outer, 0}, {0, outer}, {0, -outer},
            {diagonal, diagonal}, {-diagonal, diagonal},
            {diagonal, -diagonal}, {-diagonal, -diagonal}
        };
        int lighter = 0;
        for (const auto& offset : offsets)
        {
            const int sx = x + offset.x, sy = y + offset.y;
            if (sx < 0 || sx >= hsv.cols || sy < 0 || sy >= hsv.rows)
                continue;

            const auto& pixel = hsv.at<cv::Vec3b>(sy, sx);
            if (isFelt(pixel) && pixel[2] >= meanValue + 28.0f)
                ++lighter;
        }
        return lighter >= 6;
    }

    std::optional<cv::Point2f> findWhiteDisk(const cv::Mat& hsv, float radius)
    {
        // A guide joined to the white ball can break the Hough circle. Remove
        // thin lines and require one filled, ball-sized disk on the felt.
        cv::Mat mask;
        cv::inRange(hsv, cv::Scalar(0, 0, 190), cv::Scalar(180, 45, 255), mask);
        const int k = 2 * (std::max)(1, cvRound(0.35f * radius)) + 1;
        cv::morphologyEx(mask, mask, cv::MORPH_OPEN,
            cv::getStructuringElement(cv::MORPH_ELLIPSE, {k, k}));
        std::vector<std::vector<cv::Point>> contours;
        cv::findContours(mask, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        std::optional<cv::Point2f> found;
        for (const auto& contour : contours)
        {
            cv::Point2f center;
            float extent;
            cv::minEnclosingCircle(contour, center, extent);
            if (extent < 0.60f * radius || extent > 1.15f * radius ||
                cv::contourArea(contour) < 0.75 * CV_PI * extent * extent)
                continue;
            const int x = cvRound(center.x), y = cvRound(center.y);
            if (!mask.at<uchar>(y, x))
                continue;
            int felt = 0;
            for (int i = 0; i < 8; ++i)
            {
                const double angle = i * CV_PI / 4.0;
                const int sx = cvRound(center.x + 1.6f * radius * std::cos(angle));
                const int sy = cvRound(center.y + 1.6f * radius * std::sin(angle));
                if (sx >= 0 && sx < hsv.cols && sy >= 0 && sy < hsv.rows &&
                    isFelt(hsv.at<cv::Vec3b>(sy, sx)))
                    ++felt;
            }
            if (felt >= 3)
            {
                if (found)
                    return std::nullopt;
                found = center;
            }
        }
        return found;
    }

    void refineBlueCenter(const cv::Mat& frame, DetectedBall& ball)
    {
        const float inner = 1.05f * ball.radius;
        const int extent = cvCeil(inner);
        const int cx = cvRound(ball.center.x), cy = cvRound(ball.center.y);
        if (cx - extent < 0 || cx + extent >= frame.cols ||
            cy - extent < 0 || cy + extent >= frame.rows)
            return;

        int support = 0;
        cv::Point2f sum{};
        for (int y = cy - extent; y <= cy + extent; ++y)
        {
            const auto* row = frame.ptr<cv::Vec3b>(y);
            for (int x = cx - extent; x <= cx + extent; ++x)
            {
                const cv::Point2f point(static_cast<float>(x), static_cast<float>(y));
                const auto offset = point - ball.center;
                const auto& bgr = row[x];
                if (offset.dot(offset) <= inner * inner &&
                    bgr[0] > bgr[1] + 25 && bgr[0] > bgr[2] + 34)
                {
                    sum += point;
                    ++support;
                }
            }
        }

        // Require a filled body. Small blue highlights on striped balls do
        // not represent the center of the ball.
        if (support < 0.55 * CV_PI * ball.radius * ball.radius)
            return;

        const auto center = sum * (1.0f / support);
        if (cv::norm(center - ball.center) <= 0.25f * ball.radius)
            ball.center = center;
    }
}

std::vector<DetectedBall> BallDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect)
{
    std::vector<DetectedBall> balls;

    if (frame.empty() || frame.type() != CV_8UC3)
        return balls;

    cv::Rect bounds(0, 0, frame.cols, frame.rows);
    cv::Rect roi = tableRect & bounds;

    if (roi.width < 30 || roi.height < 30)
        return balls;

    cv::Mat table = frame(roi);
    cv::Mat gray, hsv;

    cv::cvtColor(table, gray, cv::COLOR_BGR2GRAY);
    cv::cvtColor(table, hsv, cv::COLOR_BGR2HSV);

    cv::GaussianBlur(gray, gray, cv::Size(5, 5), 1.2);

    double expectedRadius =
        std::min(roi.width, roi.height) * 0.028;

    // Spin and charge controls can change while every ball stays still.
    // Hough uses only this blurred grayscale image and the ROI dimensions.
    if (lastGray_.size() != gray.size() ||
        std::memcmp(lastGray_.data, gray.data, gray.total()) != 0)
    {
        fastHoughCircles(gray, circles_, 1.0,
            expectedRadius * 1.6, 80, 9,
            std::max(2, cvRound(expectedRadius * 0.75)),
            std::max(3, cvRound(expectedRadius * 1.25)));
        lastGray_ = gray;
    }

    float bestWhiteScore = 0.0f;
    int cueIndex = -1;

    for (const auto& circle : circles_)
    {
        int x = cvRound(circle[0]);
        int y = cvRound(circle[1]);
        int r = std::max(1, cvRound(circle[2] * 0.75));

        if (x - r < 0 || y - r < 0 ||
            x + r >= table.cols ||
            y + r >= table.rows)
            continue;

        int total = 0;
        int green = 0;
        int white = 0;
        int valueSum = 0;

        for (int dy = -r; dy <= r; ++dy)
        {
            for (int dx = -r; dx <= r; ++dx)
            {
                if (dx * dx + dy * dy > r * r)
                    continue;

                cv::Vec3b p =
                    hsv.at<cv::Vec3b>(y + dy, x + dx);

                ++total;
                valueSum += p[2];

                if (isFelt(p))
                    ++green;

                if (p[1] <= 45 && p[2] >= 190)
                    ++white;
            }
        }

        if (total == 0)
            continue;

        float greenRatio =
            static_cast<float>(green) / total;

        float whiteRatio =
            static_cast<float>(white) / total;

        if (greenRatio > 0.90f && !surroundedByLighterFelt(
            hsv, x, y, circle[2], static_cast<float>(valueSum) / total))
            continue;

        DetectedBall ball;

        ball.center = cv::Point2f(
            circle[0] + roi.x,
            circle[1] + roi.y
        );

        ball.radius = circle[2];
        ball.confidence = 1.0f - greenRatio;
        ball.isCueBall = false;

        balls.push_back(ball);

        if (whiteRatio > 0.65f &&
            whiteRatio > bestWhiteScore)
        {
            bestWhiteScore = whiteRatio;
            cueIndex = static_cast<int>(balls.size()) - 1;
        }
    }

    if (cueIndex >= 0)
        balls[cueIndex].isCueBall = true;
    else if (auto disk = findWhiteDisk(hsv, static_cast<float>(expectedRadius)))
    {
        const auto center = *disk + cv::Point2f(roi.tl());
        const auto existing = std::find_if(balls.begin(), balls.end(), [&](const auto& b)
            { return cv::norm(center - b.center) < expectedRadius; });
        if (existing != balls.end())
        {
            existing->center = center;
            existing->isCueBall = true;
        }
        else
        {
            DetectedBall ball{};
            ball.center = center;
            ball.radius = static_cast<float>(expectedRadius);
            ball.confidence = 1.0f;
            ball.isCueBall = true;
            balls.push_back(ball);
        }
    }

    for (auto& ball : balls)
        if (!ball.isCueBall)
            refineBlueCenter(frame, ball);

    return balls;
}

float BallDetector::whiteShare(const cv::Mat& frame, cv::Point2f center, float radius)
{
    if (frame.empty() || frame.type() != CV_8UC3 || !(radius > 0.0f) ||
        !std::isfinite(center.x) || !std::isfinite(center.y))
        return 0.0f;
    const int r = std::max(1, cvRound(radius * 0.75));
    const cv::Rect box(cvRound(center.x) - r, cvRound(center.y) - r, 2 * r + 1, 2 * r + 1);
    if ((box & cv::Rect({}, frame.size())) != box)
        return 0.0f;
    cv::Mat hsv;
    cv::cvtColor(frame(box), hsv, cv::COLOR_BGR2HSV);
    int total = 0, white = 0;
    for (int dy = -r; dy <= r; ++dy)
    {
        const auto* row = hsv.ptr<cv::Vec3b>(dy + r);
        for (int dx = -r; dx <= r; ++dx)
        {
            if (dx * dx + dy * dy > r * r)
                continue;
            ++total;
            if (row[dx + r][1] <= 45 && row[dx + r][2] >= 190)
                ++white;
        }
    }
    return static_cast<float>(white) / total;
}

std::optional<DetectedBall> BallDetector::trackCue(const cv::Mat& frame, const cv::Rect& felt,
    const DetectedBall& last, float maxTravel) const
{
    const float expected = (std::min)(felt.width, felt.height) * 0.028f;
    const int reach = cvCeil(maxTravel + 2.0f * expected);
    const cv::Rect search = cv::Rect(cvRound(last.center.x) - reach, cvRound(last.center.y) - reach,
        2 * reach + 1, 2 * reach + 1) & felt & cv::Rect({}, frame.size());
    if (search.empty())
        return std::nullopt;
    cv::Mat hsv;
    cv::cvtColor(frame(search), hsv, cv::COLOR_BGR2HSV);
    if (const auto disk = findWhiteDisk(hsv, expected))
    {
        const auto center = *disk + cv::Point2f(search.tl());
        if (cv::norm(center - last.center) <= maxTravel)
            return DetectedBall{center, last.radius, last.confidence, true};
    }
    return std::nullopt;
}
