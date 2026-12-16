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
    // Where the game turns a ball's center at each cushion, and how many
    // pixels one pixel of the 698 x 1360 reference table is here
    // (GameSimulation); empty on a table of another shape.
    cv::Rect2f gameLines{};
    float gameScale = 0.0f;
};

class TableGeometry
{
public:
    // The radius the game draws and places balls at, from the felt
    // rectangle the table detector finds.
    static float drawnBallRadius(const cv::Rect& felt);

    TableModel build(
        const cv::Rect& tableRect,
        const std::vector<DetectedPocket>& pockets,
        float ballRadius,
        const LivePhysicsProfile* profile = nullptr
    );
};
