#include "CueDetector.h"
#include <algorithm>
#include <cmath>

DetectedCue CueDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect,
    const cv::Point2f& cueBallCenter,
    float ballRadius)
{
    DetectedCue result;

    if (frame.empty() || tableRect.empty() ||
        !std::isfinite(ballRadius) ||
        ballRadius <= 0.0f)
        return result;

    cv::Mat gray;

    if (frame.channels() == 4)
        cv::cvtColor(frame, gray, cv::COLOR_BGRA2GRAY);
    else if (frame.channels() == 3)
        cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
    else if (frame.channels() == 1)
        gray = frame.clone();
    else
        return result;

    cv::GaussianBlur(gray, gray, cv::Size(3, 3), 0);

    cv::Mat edges;

    cv::Canny(gray, edges, 50, 150);

    int margin = cvRound(ballRadius * 8.0f);

    cv::Rect roi(
        tableRect.x - margin,
        tableRect.y - margin,
        tableRect.width + margin * 2,
        tableRect.height + margin * 2
    );

    roi &= cv::Rect(0, 0, frame.cols, frame.rows);

    if (roi.empty())
        return result;

    std::vector<cv::Vec4i> lines;

    cv::HoughLinesP(
        edges(roi),
        lines,
        1,
        CV_PI / 360.0,
        20,
        ballRadius * 6.0f,
        ballRadius * 2.0f
    );

    float bestScore = 0.0f;

    for (const auto& line : lines)
    {
        cv::Point2f a(
            static_cast<float>(line[0] + roi.x),
            static_cast<float>(line[1] + roi.y)
        );

        cv::Point2f b(
            static_cast<float>(line[2] + roi.x),
            static_cast<float>(line[3] + roi.y)
        );

        float da = static_cast<float>(
            cv::norm(a - cueBallCenter)
            );

        float db = static_cast<float>(
            cv::norm(b - cueBallCenter)
            );

        if (da > db)
        {
            std::swap(a, b);
            std::swap(da, db);
        }

        cv::Point2f axis = a - b;

        float length = static_cast<float>(
            cv::norm(axis)
            );

        if (length < ballRadius * 6.0f)
            continue;

        axis *= 1.0f / length;

        cv::Point2f delta = cueBallCenter - a;

        float forward = delta.dot(axis);

        if (forward <= 0.0f)
            continue;

        float error = std::abs(
            delta.x * axis.y -
            delta.y * axis.x
        );

        if (error > ballRadius * 0.8f)
            continue;

        if (da > ballRadius * 8.0f)
            continue;

        float alignment = 1.0f -
            error / (ballRadius * 0.8f);

        float proximity = 1.0f -
            da / (ballRadius * 8.0f);

        float lengthScore = (std::min)(
            1.0f,
            length / (ballRadius * 20.0f)
            );

        float score =
            alignment * 0.45f +
            proximity * 0.30f +
            lengthScore * 0.25f;

        if (score > bestScore && score > 0.55f)
        {
            bestScore = score;

            result.tip = a;
            result.tail = b;
            result.direction = axis;

            result.angle = static_cast<float>(
                std::atan2(axis.y, axis.x)
                * 180.0 / CV_PI
                );

            result.confidence = score;
            result.valid = true;
        }
    }

    return result;
}