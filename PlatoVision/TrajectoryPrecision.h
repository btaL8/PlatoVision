#pragma once

#include "PhysicsEngine.h"

#include <cstddef>
#include <optional>
#include <span>

namespace TrajectoryPrecision
{
    struct VisibleCuePath
    {
        std::size_t fullLegs = 0;
        std::optional<TrajectorySegment> partialLeg;
    };

    void refineCueCenter(const cv::Mat& frame, DetectedBall& cue,
        cv::Point2f* motionCenter = nullptr);

    // The center of the circle through a ball's outline, searched within
    // half a radius of `around`; none where the outline is not found.
    std::optional<cv::Point2f> outlineCenter(const cv::Mat& frame, cv::Point2f around, float radius);

    // Where the cue ball is: its outline's center, or where the outline is not
    // found, its brightness center (refineCueCenter) moved by the measured
    // gap between the two.
    cv::Point2f cueCenter(const cv::Mat& frame, cv::Point2f brightness, float radius);

    // Where a cue ball that BallDetector::trackCue followed on a moving frame
    // is: its motion center refined from the tracked disk, then the center of
    // its outline (cueCenter). `radius` is the drawn ball radius.
    cv::Point2f trackedCueCenter(const cv::Mat& frame, DetectedBall tracked, float radius);

    VisibleCuePath visibleCuePath(
        std::span<const TrajectorySegment> path,
        const TableModel& table);
}
