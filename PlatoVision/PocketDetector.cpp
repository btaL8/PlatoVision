
#include "PocketDetector.h"
#include <algorithm>
#include <cmath>
#include <array>
#include <vector>

std::vector<DetectedPocket> PocketDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect)
{
    std::vector<DetectedPocket> pockets;

    if (frame.empty() || tableRect.empty())
    {
        cacheValid = false;
        cachedPockets.clear();
        return pockets;
    }

    if (cacheValid)
    {
        const int tolerance = (std::max)(
            3,
            cvRound((std::min)(
                tableRect.width,
                tableRect.height) * 0.01f)
            );

        if (cachedFrameSize != frame.size() ||
            std::abs(cachedTableRect.x - tableRect.x) > tolerance ||
            std::abs(cachedTableRect.y - tableRect.y) > tolerance ||
            std::abs(cachedTableRect.width - tableRect.width) > tolerance ||
            std::abs(cachedTableRect.height - tableRect.height) > tolerance)
        {
            cacheValid = false;
            cachedPockets.clear();
        }
    }

    const float x = static_cast<float>(tableRect.x);
    const float y = static_cast<float>(tableRect.y);
    const float w = static_cast<float>(tableRect.width);
    const float h = static_cast<float>(tableRect.height);

    const bool vertical = h > w;
    const float shortSide = (std::min)(w, h);

    const int searchRadius =
        cvRound(shortSide * 0.13f);

    if (searchRadius < 2)
        return pockets;

    std::array<cv::Point2f, 6> anchors = {
        cv::Point2f(x, y),
        cv::Point2f(x + w, y),
        cv::Point2f(x, y + h),
        cv::Point2f(x + w, y + h),
        vertical
            ? cv::Point2f(x, y + h * 0.5f)
            : cv::Point2f(x + w * 0.5f, y),
        vertical
            ? cv::Point2f(x + w, y + h * 0.5f)
            : cv::Point2f(x + w * 0.5f, y + h)
    };

    const int channels = frame.channels();
    if (channels != 1 && channels != 3 && channels != 4)
        return pockets;

    const cv::Rect frameBounds(
        0, 0, frame.cols, frame.rows
    );

    std::array<DetectedPocket, 6> detected{};
    std::array<bool, 6> valid{};
    std::array<float, 6> shapeQuality{};
    cv::Mat gray, mask;

    for (int i = 0; i < 6; ++i)
    {
        const auto& anchor = anchors[i];

        cv::Rect roi(
            cvRound(anchor.x) - searchRadius,
            cvRound(anchor.y) - searchRadius,
            searchRadius * 2,
            searchRadius * 2
        );

        roi &= frameBounds;

        if (roi.empty())
            continue;

        const auto pixels = frame(roi);
        if (channels != 1)
            cv::cvtColor(pixels, gray, channels == 3 ? cv::COLOR_BGR2GRAY : cv::COLOR_BGRA2GRAY);

        cv::threshold(
            channels == 1 ? pixels : gray,
            mask,
            25,
            255,
            cv::THRESH_BINARY_INV
        );

        std::vector<std::vector<cv::Point>> contours;

        cv::findContours(
            mask,
            contours,
            cv::RETR_EXTERNAL,
            cv::CHAIN_APPROX_SIMPLE
        );

        const float expectedRadius =
            shortSide * (i < 4 ? 0.058f : 0.049f);

        const float maxDistance =
            shortSide * 0.075f;

        float bestScore = 0.0f;

        for (const auto& contour : contours)
        {
            const cv::Rect bounds =
                cv::boundingRect(contour);

            if (bounds.x <= 0 ||
                bounds.y <= 0 ||
                bounds.x + bounds.width >= roi.width ||
                bounds.y + bounds.height >= roi.height)
                continue;

            const double area =
                cv::contourArea(contour);

            const double perimeter =
                cv::arcLength(contour, true);

            if (area <= 0.0 || perimeter <= 0.0)
                continue;

            const float radius = static_cast<float>(
                std::sqrt(area / CV_PI)
                );

            if (radius < shortSide * 0.028f ||
                radius > shortSide * 0.085f)
                continue;

            const float circularity =
                static_cast<float>(
                    4.0 * CV_PI * area /
                    (perimeter * perimeter)
                    );

            if (circularity < 0.50f)
                continue;

            const cv::Moments moments =
                cv::moments(contour);

            if (moments.m00 <= 0.0)
                continue;

            cv::Point2f center(
                static_cast<float>(
                    moments.m10 / moments.m00
                    ) + roi.x,
                static_cast<float>(
                    moments.m01 / moments.m00
                    ) + roi.y
            );

            const float distance =
                static_cast<float>(
                    cv::norm(center - anchor)
                    );

            if (distance > maxDistance)
                continue;

            const float proximity = (std::max)(
                0.0f,
                1.0f - distance / maxDistance
                );

            const float sizeQuality = (std::max)(
                0.0f,
                1.0f -
                std::abs(radius - expectedRadius) /
                expectedRadius
                );

            const float score =
                circularity * 0.50f +
                proximity * 0.30f +
                sizeQuality * 0.20f;

            if (score > bestScore)
            {
                bestScore = score;

                detected[i].center = center;
                detected[i].radius = radius;
                detected[i].confidence = score;

                shapeQuality[i] = circularity;
                valid[i] = true;
            }
        }
    }

    // Correct partially occluded side pockets
    // using the opposite pocket and table symmetry.

    if (valid[0] && valid[1] &&
        valid[2] && valid[3] &&
        valid[4] && valid[5])
    {
        const int weak =
            detected[4].radius < detected[5].radius
            ? 4 : 5;

        const int strong = weak == 4 ? 5 : 4;

        if (detected[weak].radius <
            detected[strong].radius * 0.82f &&
            shapeQuality[strong] >= 0.75f &&
            detected[strong].radius >=
            shortSide * 0.043f)
        {
            cv::Point2f axis(0.0f, 0.0f);

            for (int i = 0; i < 4; ++i)
                axis += detected[i].center;

            axis *= 0.25f;

            cv::Point2f corrected =
                detected[strong].center;

            if (vertical)
                corrected.x =
                2.0f * axis.x - corrected.x;
            else
                corrected.y =
                2.0f * axis.y - corrected.y;

            detected[weak].center = corrected;
            detected[weak].radius =
                detected[strong].radius;

            detected[weak].confidence *= 0.8f;
        }
    }

    for (int i = 0; i < 6; ++i)
    {
        if (valid[i])
            pockets.push_back(detected[i]);
    }

    if (pockets.size() == 6)
    {
        cachedPockets = pockets;
        cachedTableRect = tableRect;
        cachedFrameSize = frame.size();
        cacheValid = true;
    }
    else if (cacheValid)
    {
        return cachedPockets;
    }

    return pockets;
}
