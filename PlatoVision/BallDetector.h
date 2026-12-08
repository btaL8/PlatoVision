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

    // The white share of a ball's inner disk (three quarters of `radius`),
    // the measure the cue ball is chosen by: 0.96-0.99 on a clear cue ball
    // in the recorded games, 0 where the disk leaves the frame.
    static float whiteShare(const cv::Mat& frame, cv::Point2f center, float radius);

private:
    cv::Mat lastGray_;
    std::vector<cv::Vec3f> circles_;
};