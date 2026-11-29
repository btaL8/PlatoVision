#include <iostream>
#include "BallDetector.h"
#include <algorithm>
#include <cmath>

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

    std::vector<cv::Vec3f> circles;

    cv::HoughCircles(
        gray,
        circles,
        cv::HOUGH_GRADIENT,
        1.0,
        expectedRadius * 1.6,
        80,
        9,
        std::max(2, cvRound(expectedRadius * 0.75)),
        std::max(3, cvRound(expectedRadius * 1.25))
    );

    float bestWhiteScore = 0.0f;
    int cueIndex = -1;

    for (const auto& circle : circles)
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

        for (int dy = -r; dy <= r; ++dy)
        {
            for (int dx = -r; dx <= r; ++dx)
            {
                if (dx * dx + dy * dy > r * r)
                    continue;

                cv::Vec3b p =
                    hsv.at<cv::Vec3b>(y + dy, x + dx);

                ++total;

                if (p[0] >= 35 && p[0] <= 90 &&
                    p[1] >= 50 && p[2] >= 40)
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

        if (greenRatio > 0.90f)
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

    return balls;
}