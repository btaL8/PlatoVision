#pragma once

#include <opencv2/opencv.hpp>

struct DetectedAim
{
    cv::Point2f start;
    cv::Point2f end;
    cv::Point2f direction;

    float angle = 0.0f;
    float confidence = 0.0f;

    bool valid = false;
};

class AimDetector
{
public:
    DetectedAim detect(
        const cv::Mat& frame,
        const cv::Rect& tableRect,
        const cv::Point2f& cueBallCenter,
        float ballRadius
    );
};