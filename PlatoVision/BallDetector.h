#pragma once

#include <opencv2/opencv.hpp>
#include <vector>

struct DetectedBall
{
    cv::Point2f center;
    float radius = 0.0f;
    float confidence = 0.0f;
    bool isCueBall = false;
};

class BallDetector
{
public:
    std::vector<DetectedBall> detect(
        const cv::Mat& frame,
        const cv::Rect& tableRect
    );
};