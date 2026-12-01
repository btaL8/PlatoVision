#pragma once

#include <opencv2/opencv.hpp>
#include <vector>
#include <optional>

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

    // Verify the white core inside a physically reachable part of the current frame.
    std::optional<DetectedBall> trackCue(const cv::Mat& frame, const cv::Rect& felt,
        const DetectedBall& last, float maxTravel) const;

private:
    cv::Mat lastGray_;
    std::vector<cv::Vec3f> circles_;
};