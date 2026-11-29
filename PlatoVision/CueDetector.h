#pragma once

#include <opencv2/opencv.hpp>

struct DetectedCue
{
    cv::Point2f tip;
    cv::Point2f tail;
    cv::Point2f direction;

    float angle = 0.0f;
    float confidence = 0.0f;

    bool valid = false;
};

class CueDetector
{
public:
    DetectedCue detect(
        const cv::Mat& frame,
        const cv::Rect& tableRect,
        const cv::Point2f& cueBallCenter,
        float ballRadius
    );
};