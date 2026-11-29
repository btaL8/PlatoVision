#pragma once

#include "PhysicsEngine.h"

#include <cstddef>
#include <span>

namespace TrajectoryValidator
{
    struct SegmentError
    {
        double endpointPixels;
        double crossTrackPixels;
        double directionDegrees;
    };

    // A pair of legs must describe the same interval between physical events.
    struct Comparison
    {
        std::vector<SegmentError> segments;
        std::size_t unmatchedPredicted = 0;
        std::size_t unmatchedObserved = 0;
        bool complete = false;
    };

    struct ObservedCushion
    {
        cv::Point2f position;
        cv::Point2f normal;
        cv::Point2f incoming;
        cv::Point2f outgoing;
    };

    enum class ContactStatus
    {
        Matched,
        MissingPrediction,
        WrongEvent,
        WrongWall,
        InvalidSegment,
        AfterMismatch
    };

    struct ContactCheck
    {
        ContactStatus status;
        SegmentError error{};
    };

    double signedDirectionError(cv::Point2f reference, cv::Point2f candidate);

    // Compare events in time order. A later wall match cannot repair an earlier mismatch.
    std::vector<ContactCheck> compareCueContacts(
        std::span<const TrajectorySegment> predicted,
        const cv::Point2f& observedStart,
        std::span<const ObservedCushion> observed);

    Comparison compare(
        std::span<const TrajectorySegment> predicted,
        std::span<const TrajectorySegment> observed);

    std::size_t drawablePrefix(
        std::span<const TrajectorySegment> path,
        const TableModel& table,
        float ballRadius);

    // CSV format is x_px,y_px with an initial waypoint followed by each contact.
    int compareCsv(
        const char* predictedPath,
        const char* observedPath,
        const char* maxEndpointError = nullptr,
        const char* maxDirectionError = nullptr);
}
