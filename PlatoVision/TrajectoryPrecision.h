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

    void refineCueCenter(const cv::Mat& frame, DetectedBall& cue);

    VisibleCuePath visibleCuePath(
        std::span<const TrajectorySegment> path,
        const TableModel& table);
}
