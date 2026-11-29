#pragma once

#include <opencv2/opencv.hpp>
#include <vector>
#include "PocketDetector.h"

class LivePhysicsProfile;

struct CushionSegment
{
    cv::Point2f start;
    cv::Point2f end;
    cv::Point2f normal;
};

struct TableModel
{
    cv::Rect2f bounds;
    std::vector<CushionSegment> cushions;
    std::vector<DetectedPocket> pockets;

    float ballRadius = 0.0f;
    bool valid = false;
    cv::Rect2f powerReferenceBounds{};
};

class TableGeometry
{
public:
    TableModel build(
        const cv::Rect& tableRect,
        const std::vector<DetectedPocket>& pockets,
        float ballRadius,
        const LivePhysicsProfile* profile = nullptr
    );
};
