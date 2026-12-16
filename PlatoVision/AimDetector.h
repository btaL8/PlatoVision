#pragma once

#include <opencv2/opencv.hpp>

#include <atomic>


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
    float nearest = 0.0f;    // distance behind the ball center of the first measured point
    float farthest = 0.0f;   // and of the last one
    int samples = 0;
    bool valid = false;

    // True when `p` lies on the measured stick: within `halfWidth` of the
    // axis and between its measured ends, `margin` past each.
    bool covers(cv::Point2f ballCenter, cv::Point2f p, float halfWidth, float margin) const
    {
        if (!valid)
            return false;
        const float behind = (ballCenter - p).dot(direction);
        const float across = static_cast<float>(std::abs((p - point).cross(direction)));
        return across <= halfWidth && behind >= nearest - margin && behind <= farthest + margin;
    }
};

struct DetectedAim
{
    cv::Point2f start;
    cv::Point2f end;
    cv::Point2f direction;

    float angle = 0.0f;
    float confidence = 0.0f;

    bool valid = false;

    // The cue stick that steadied `direction`; invalid when the guide alone set it.
    CueStickAxis stick;

    // What `direction` is expected to miss by, in degrees, when it was read to
    // a fraction of a pixel (PreciseAim.h); 0 when it was not.
    float error = 0.0f;
};

class AimDetector
{
public:
    // Search behind the ball, against `direction`, for the stick and fit its
    // axis. The result is valid when the stick is at least `minSpan` radii
    // long, straight, passes through the ball and lies within a few degrees
    // of `direction`.
    static CueStickAxis measureCueStick(const cv::Mat& bgr, cv::Point2f center, float radius,
        cv::Point2f direction, float minSpan = 12.0f);

    // True when a detected ball at `ballCenter` is the measured stick itself:
    // its tip or where it crosses the rail can pass for a ball. A real ball
    // under the stick shows its own color on both sides of the stick, and its
    // center lies inside `contactBounds`, the box of ball centers touching a
    // cushion.
    static bool isStickArtifact(const cv::Mat& bgr, const CueStickAxis& stick,
        cv::Point2f cueCenter, cv::Point2f ballCenter, float radius, const cv::Rect2f& contactBounds);

    // True when a detected ball at `ballCenter` sinks into the cue ball (its
    // center nearer than 2 radii to the cue center) and its part outside
    // the cue ball is felt: the cue ball's edge and the guide leaving it read
    // as a ball. A real ball touching the cue ball shows its own color there.
    static bool isCueEdgeArtifact(const cv::Mat& bgr, cv::Point2f cueCenter, cv::Point2f ballCenter, float radius);

    // 255 where an 8-bit BGR pixel is bright and nearly grey: OpenCV's HSV
    // value at least 170 and saturation at most 65, the guide's colors. One
    // pass with a table instead of a full HSV conversion and a range test;
    // equal to cvtColor(BGR2HSV) + inRange for every color (tests check all).
    static void guideColorMask(const cv::Mat& bgr, cv::Mat& mask);

    // Setting `stop` abandons the search: the result is then invalid and
    // meant to be discarded.
    DetectedAim detect(
        const cv::Mat& frame,
        const cv::Rect& tableRect,
        const cv::Point2f& cueBallCenter,
        float ballRadius,
        const std::atomic<bool>* stop = nullptr
    );
};