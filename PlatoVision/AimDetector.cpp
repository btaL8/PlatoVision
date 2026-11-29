#include "AimDetector.h"
#include <algorithm>
#include <cmath>

DetectedAim AimDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect,
    const cv::Point2f& cueBallCenter,
    float ballRadius)
{
    DetectedAim result{};

    if (frame.empty() ||
        tableRect.empty() ||
        !std::isfinite(cueBallCenter.x) ||
        !std::isfinite(cueBallCenter.y) ||
        !std::isfinite(ballRadius) ||
        ballRadius <= 0.0f)
        return result;

    cv::Rect roi = tableRect &
        cv::Rect(0, 0, frame.cols, frame.rows);

    if (roi.empty())
        return result;

    cv::Mat bgr;

    if (frame.type() == CV_8UC4)
        cv::cvtColor(frame(roi), bgr,
            cv::COLOR_BGRA2BGR);
    else if (frame.type() == CV_8UC3)
        bgr = frame(roi);
    else
        return result;

    cv::Mat hsv;
    cv::cvtColor(bgr, hsv, cv::COLOR_BGR2HSV);

    cv::Mat mask;

    cv::inRange(
        hsv,
        cv::Scalar(0, 0, 170),
        cv::Scalar(180, 65, 255),
        mask
    );

    const cv::Point2f roiOffset(
        static_cast<float>(roi.x),
        static_cast<float>(roi.y)
    );

    cv::Point2f localCenter =
        cueBallCenter - roiOffset;

    cv::circle(
        mask,
        localCenter,
        cvRound(ballRadius * 1.15f),
        cv::Scalar(0),
        -1
    );

    std::vector<cv::Vec4i> lines;

    cv::HoughLinesP(
        mask,
        lines,
        1,
        CV_PI / 720.0,
        12,
        ballRadius * 3.0f,
        ballRadius * 2.0f
    );

    float bestScore = 0.0f;

    cv::Point2f bestA;
    cv::Point2f bestB;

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
            cv::norm(a - cueBallCenter));

        float db = static_cast<float>(
            cv::norm(b - cueBallCenter));

        if (da > db)
        {
            std::swap(a, b);
            std::swap(da, db);
        }

        cv::Point2f direction = b - a;

        float length = static_cast<float>(
            cv::norm(direction));

        if (length < ballRadius * 3.0f)
            continue;

        direction *= 1.0f / length;

        cv::Point2f delta = a - cueBallCenter;

        float error = std::abs(
            delta.x * direction.y -
            delta.y * direction.x
        );

        if (error > ballRadius * 0.65f)
            continue;

        if (da > ballRadius * 4.0f)
            continue;

        if (delta.dot(direction) <= 0.0f)
            continue;

        float alignment = 1.0f -
            error / (ballRadius * 0.65f);

        float proximity = 1.0f -
            da / (ballRadius * 4.0f);

        float lengthScore = (std::min)(
            1.0f,
            length / (ballRadius * 15.0f)
            );

        float score =
            alignment * 0.50f +
            proximity * 0.25f +
            lengthScore * 0.25f;

        if (score > bestScore && score > 0.55f)
        {
            bestScore = score;

            bestA = a;
            bestB = b;

            result.start = cueBallCenter;
            result.end = b;
            result.direction = direction;

            result.confidence = score;
            result.valid = true;
        }
    }

    if (!result.valid)
        return result;

    // Refine the initial Hough direction.

    cv::Point2f a = bestA - roiOffset;
    cv::Point2f b = bestB - roiOffset;

    cv::Point2f direction = result.direction;

    float length = static_cast<float>(
        cv::norm(b - a)
        );

    float stripWidth = (std::max)(
        2.0f,
        ballRadius * 0.18f
        );

    int padding = cvRound(stripWidth) + 2;

    int left = cvFloor(
        (std::min)(a.x, b.x)
    ) - padding;

    int top = cvFloor(
        (std::min)(a.y, b.y)
    ) - padding;

    int right = cvCeil(
        (std::max)(a.x, b.x)
    ) + padding;

    int bottom = cvCeil(
        (std::max)(a.y, b.y)
    ) + padding;

    cv::Rect searchRect(
        left,
        top,
        right - left + 1,
        bottom - top + 1
    );

    searchRect &= cv::Rect(
        0, 0, mask.cols, mask.rows
    );

    std::vector<cv::Point2f> support;

    for (int y = searchRect.y;
        y < searchRect.y + searchRect.height;
        ++y)
    {
        const uchar* row = mask.ptr<uchar>(y);

        for (int x = searchRect.x;
            x < searchRect.x + searchRect.width;
            ++x)
        {
            if (row[x] == 0)
                continue;

            cv::Point2f p(
                static_cast<float>(x),
                static_cast<float>(y)
            );

            cv::Point2f delta = p - a;

            float along = delta.dot(direction);

            if (along < length * 0.08f ||
                along > length * 0.92f)
                continue;

            float perpendicular = std::abs(
                delta.x * direction.y -
                delta.y * direction.x
            );

            if (perpendicular > stripWidth)
                continue;

            support.push_back(p);
        }
    }

    if (support.size() >= 12)
    {
        cv::Vec4f fitted;

        cv::fitLine(
            support,
            fitted,
            cv::DIST_HUBER,
            0,
            0.01,
            0.001
        );

        cv::Point2f refined(
            fitted[0],
            fitted[1]
        );

        float magnitude = static_cast<float>(
            cv::norm(refined)
            );

        if (std::isfinite(magnitude) &&
            magnitude > 0.0001f)
        {
            refined *= 1.0f / magnitude;

            if (refined.dot(direction) < 0.0f)
                refined *= -1.0f;

            cv::Point2f fitCenter(
                fitted[2],
                fitted[3]
            );

            cv::Point2f offset =
                localCenter - fitCenter;

            float centerError = std::abs(
                offset.x * refined.y -
                offset.y * refined.x
            );

            float agreement =
                refined.dot(direction);

            float minAgreement =
                static_cast<float>(
                    std::cos(3.0 * CV_PI / 180.0)
                    );

            if (agreement >= minAgreement &&
                centerError <= ballRadius * 0.65f)
            {
                result.direction = refined;

                float endDistance =
                    (bestB - cueBallCenter)
                    .dot(refined);

                if (endDistance > 0.0f)
                {
                    result.end =
                        cueBallCenter +
                        refined * endDistance;
                }
            }
        }
    }

    result.angle = static_cast<float>(
        std::atan2(
            result.direction.y,
            result.direction.x
        ) * 180.0 / CV_PI
        );

    return result;
}