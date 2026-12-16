#pragma once

#include "LiveLearning.h"

#include <opencv2/core.hpp>

#include <cstdint>

// What the window adds to the game besides the lines: the live values.
struct LiveHelp
{
    const LiveLearningView& learning;
    bool gameSteps = false;
    const PowerAdvice& advice;
    bool holds = true;          // the struck ball's line is drawn full (LiveAnalysisStats::struckHolds)
};

// The live window's image: the analyzed frame with the drawn lines on the
// left, the live frame with nothing drawn on it on the right, the live values
// over both. Without help, outside the owner's turn (TurnGate), both halves
// are the live frame and nothing else.
class LiveView
{
public:
    // `analyzed` is the frame of `analyzedSequence`, drawn on; empty before
    // the first one. Neither frame is drawn on here: the analysis reads them.
    cv::Mat compose(const cv::Mat& live, const cv::Mat& analyzed, std::uint64_t analyzedSequence, cv::Size half,
        const LiveHelp* help);

private:
    cv::Mat scaledLines_;
    std::uint64_t scaledAnalysis_ = 0;
};
