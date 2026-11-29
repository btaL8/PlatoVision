
#pragma once

#include <opencv2/opencv.hpp>
#include <vector>

struct DetectedPocket
{
    cv::Point2f center;
    float radius = 0.0f;
    float confidence = 0.0f;
};

class PocketDetector
{
public:
    std::vector<DetectedPocket> detect(
        const cv::Mat& frame,
        const cv::Rect& tableRect
    );

private:
    std::vector<DetectedPocket> cachedPockets;
    cv::Rect cachedTableRect;
    cv::Size cachedFrameSize;
    bool cacheValid = false;
};
