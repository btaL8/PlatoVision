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

// The axis of the game's cue stick behind the cue ball, measured along its
// edges on the felt. The stick lies on the shot line, and it is many times
// longer than a guide that stops at a nearby cushion or ball, so its
// direction is much less sensitive to a pixel of edge error.
struct CueStickAxis
{
    cv::Point2f direction;   // toward the cue ball, which is the shot direction
    cv::Point2f point;       // a point on the fitted axis
    float span = 0.0f;       // measured length along the axis, pixels
    float residual = 0.0f;   // RMS distance of the edge midpoints from the axis
    float centerOffset = 0.0f; // distance of the cue ball center from the axis
    int samples = 0;
    bool valid = false;
};

class AimDetector
{
public:
    // Search behind the ball, against `direction`, for the stick and fit its
    // axis. The result is valid when the stick is long, straight, passes
    // through the ball and lies within a few degrees of `direction`.
    static CueStickAxis measureCueStick(const cv::Mat& bgr, cv::Point2f center, float radius,
        cv::Point2f direction);

    DetectedAim detect(
        const cv::Mat& frame,
        const cv::Rect& tableRect,
        const cv::Point2f& cueBallCenter,
        float ballRadius
    );
};