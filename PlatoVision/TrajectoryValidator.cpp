#include "TrajectoryValidator.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <string_view>

namespace
{
    constexpr double minimumLength = 0.001;
    constexpr double joinTolerance = 0.05;
    constexpr double radiansToDegrees = 57.29577951308232;

    bool finite(const cv::Point2f& p)
    {
        return std::isfinite(p.x) && std::isfinite(p.y);
    }

    bool usable(const TrajectorySegment& segment)
    {
        const auto direction = segment.end - segment.start;
        return finite(segment.start) && finite(segment.end) && finite(direction) &&
            cv::norm(direction) > minimumLength;
    }

    TrajectoryValidator::SegmentError measure(
        const TrajectorySegment& predicted, const TrajectorySegment& observed)
    {
        const auto delta = predicted.end - predicted.start;
        const double offsetX = static_cast<double>(observed.end.x) - predicted.start.x;
        const double offsetY = static_cast<double>(observed.end.y) - predicted.start.y;
        const double cross = delta.x * offsetY - delta.y * offsetX;
        return {
            std::hypot(static_cast<double>(predicted.end.x) - observed.end.x,
                static_cast<double>(predicted.end.y) - observed.end.y),
            std::abs(cross) / cv::norm(delta),
            std::abs(TrajectoryValidator::signedDirectionError(
                observed.end - observed.start, delta))};
    }

    bool parseCoordinate(const std::string& field, float& coordinate)
    {
        char* end = nullptr;
        coordinate = std::strtof(field.c_str(), &end);
        const std::string_view remainder(end);
        return end != field.c_str() && std::isfinite(coordinate) &&
            remainder.find_first_not_of(" \t\r") == std::string_view::npos;
    }

    bool readPath(const char* filename, std::vector<TrajectorySegment>& segments)
    {
        std::ifstream input(filename);
        std::string line;
        if (!std::getline(input, line) ||
            (line != "x_px,y_px" && line != "x_px,y_px\r"))
            return false;

        cv::Point2f previous;
        bool havePrevious = false;
        while (std::getline(input, line))
        {
            const auto comma = line.find(',');
            cv::Point2f point;
            if (comma == std::string::npos ||
                !parseCoordinate(line.substr(0, comma), point.x) ||
                !parseCoordinate(line.substr(comma + 1), point.y))
                return false;
            if (havePrevious)
                segments.push_back({previous, point});
            previous = point;
            havePrevious = true;
        }
        return input.eof() && !segments.empty();
    }
}

namespace TrajectoryValidator
{
    double signedDirectionError(cv::Point2f reference, cv::Point2f candidate)
    {
        const double cross = static_cast<double>(reference.x) * candidate.y -
            static_cast<double>(reference.y) * candidate.x;
        const double dot = static_cast<double>(reference.x) * candidate.x +
            static_cast<double>(reference.y) * candidate.y;
        return std::atan2(cross, dot) * radiansToDegrees;
    }

    Comparison compare(
        std::span<const TrajectorySegment> predicted,
        std::span<const TrajectorySegment> observed)
    {
        Comparison result;
        const std::size_t count = std::min(predicted.size(), observed.size());
        for (std::size_t i = 0; i < count; ++i)
        {
            const auto& p = predicted[i];
            const auto& o = observed[i];
            if (!usable(p) || !usable(o) ||
                (i > 0 && (cv::norm(p.start - predicted[i - 1].end) > joinTolerance ||
                           cv::norm(o.start - observed[i - 1].end) > joinTolerance)))
                break;

            result.segments.push_back(measure(p, o));
        }
        result.unmatchedPredicted = predicted.size() - result.segments.size();
        result.unmatchedObserved = observed.size() - result.segments.size();
        result.complete = !result.segments.empty() &&
            result.unmatchedPredicted == 0 && result.unmatchedObserved == 0;
        return result;
    }

    std::vector<ContactCheck> compareCueContacts(
        std::span<const TrajectorySegment> predicted,
        const cv::Point2f& observedStart,
        std::span<const ObservedCushion> observed)
    {
        std::vector<ContactCheck> checks(observed.size(), {ContactStatus::AfterMismatch});
        auto start = observedStart;
        for (std::size_t i = 0; i < observed.size(); ++i)
        {
            auto& check = checks[i];
            if (i >= predicted.size())
                check.status = ContactStatus::MissingPrediction;
            else
            {
                const auto& segment = predicted[i];
                const TrajectorySegment measured{start, observed[i].position};
                if (!usable(segment) || !usable(measured) ||
                    (i > 0 && cv::norm(segment.start - predicted[i - 1].end) > joinTolerance))
                    check.status = ContactStatus::InvalidSegment;
                else if (segment.endType != CollisionType::Cushion)
                    check.status = ContactStatus::WrongEvent;
                else if (segment.contactNormal.dot(observed[i].normal) != 1.0f)
                    check.status = ContactStatus::WrongWall;
                else
                    check = {ContactStatus::Matched, measure(segment, measured)};
            }

            if (check.status != ContactStatus::Matched)
                break;
            start = observed[i].position;
        }
        return checks;
    }

    std::size_t drawablePrefix(
        std::span<const TrajectorySegment> path,
        const TableModel& table,
        float ballRadius)
    {
        if (!table.valid || !std::isfinite(ballRadius) || ballRadius <= 0.0f)
            return 0;

        const auto& bounds = table.bounds;
        // A ball turns where a step of the game ends, up to one step (25.5 px
        // on the reference table) past the line, and starts as close to it.
        const float margin = (std::max)(ballRadius, 30.0f * table.gameScale);
        const auto insideBounds = [&](const cv::Point2f& point)
        {
            return point.x >= bounds.x - margin &&
                point.x <= bounds.x + bounds.width + margin &&
                point.y >= bounds.y - margin &&
                point.y <= bounds.y + bounds.height + margin;
        };
        const auto insidePocket = [&](const cv::Point2f& point)
        {
            return std::any_of(table.pockets.begin(), table.pockets.end(),
                [&](const auto& pocket)
                {
                    return cv::norm(point - pocket.center) <= pocket.radius + joinTolerance;
                });
        };

        std::size_t count = 0;
        for (const auto& segment : path)
        {
            if (!usable(segment) || !insideBounds(segment.start) ||
                (count > 0 && cv::norm(segment.start - path[count - 1].end) > joinTolerance) ||
                (!insideBounds(segment.end) && !insidePocket(segment.end)))
                break;
            ++count;
        }
        return count;
    }

    int compareCsv(const char* predictedPath, const char* observedPath,
        const char* maxEndpointError, const char* maxDirectionError)
    {
        const bool checkLimits = maxEndpointError != nullptr && maxDirectionError != nullptr;
        float maxPixels = 0.0f;
        float maxDegrees = 0.0f;
        if (checkLimits &&
            (!parseCoordinate(maxEndpointError, maxPixels) || maxPixels < 0.0f ||
             !parseCoordinate(maxDirectionError, maxDegrees) || maxDegrees < 0.0f ||
             maxDegrees > 180.0f))
        {
            std::cerr << "Expected nonnegative pixel error and angle error from 0 to 180 degrees.\n";
            return 2;
        }

        std::vector<TrajectorySegment> predicted;
        std::vector<TrajectorySegment> observed;
        if (!readPath(predictedPath, predicted) || !readPath(observedPath, observed))
        {
            std::cerr << "Expected two waypoint CSVs with header x_px,y_px.\n";
            return 2;
        }

        const auto result = compare(predicted, observed);
        std::cout << "leg,endpoint_error_px,cross_track_error_px,direction_error_deg\n";
        for (std::size_t i = 0; i < result.segments.size(); ++i)
        {
            const auto& error = result.segments[i];
            std::cout << i + 1 << ',' << error.endpointPixels << ','
                << error.crossTrackPixels << ',' << error.directionDegrees << '\n';
        }
        std::cerr << "Unmatched predicted legs: " << result.unmatchedPredicted
            << ", unmatched observed legs: " << result.unmatchedObserved << '\n';
        if (checkLimits)
        {
            const auto firstFail = std::find_if(
                result.segments.begin(), result.segments.end(),
                [&](const auto& error)
                {
                    return error.endpointPixels > maxPixels ||
                        error.directionDegrees > maxDegrees;
                });
            const auto reliableLegs = firstFail - result.segments.begin();
            std::cerr << "Consecutive legs within limits: " << reliableLegs << '\n';
            if (firstFail != result.segments.end())
                return 1;
        }
        return result.complete ? 0 : 1;
    }
}
