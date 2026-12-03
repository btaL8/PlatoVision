#pragma once

#include <opencv2/core.hpp>

#include <atomic>
#include <vector>

// cv::HoughLinesP, line for line the same result, faster on sparse masks.
//
// OpenCV's probabilistic Hough transform keeps one vote counter per angle and
// distance over the whole image (720 angles by about 6000 distances for a
// phone table at a quarter degree: 17 MB, cleared every call) and votes each
// point into 720 rows of it. This copy of its algorithm (OpenCV 4.14,
// modules/imgproc/src/hough.cpp, HoughLinesProbabilistic without IPP) keeps,
// for each angle, only the distances the mask's nonzero pixels can reach, in
// 16-bit counters while that cannot overflow. The random point order, the
// angle table, the rounding and the line walks are OpenCV's, so the lines
// are identical (tests/PhysicsTests.cpp compares them). Setting `stop` ends
// the search early with whatever lines it has; the caller discards them.
void fastHoughLinesP(const cv::Mat& image, std::vector<cv::Vec4i>& lines, double rho, double theta,
    int threshold, double minLineLength, double maxLineGap, const std::atomic<bool>* stop = nullptr);

// cv::HoughCircles with HOUGH_GRADIENT (aperture 3, radius range given), the
// same circles in the same order. OpenCV gives every worker thread its own
// vote image and point mask the size of the input and adds them up; this copy
// splits the rows into bands whose vote stores cover only the rows a band's
// edge points can reach, and estimates each center's radius from the edge
// points near it rather than from every mask pixel in its window. Votes,
// rounding, the center order and the radius histogram are OpenCV's
// (OpenCV 4.14, modules/imgproc/src/hough.cpp, HoughCirclesGradient), so the
// result is identical (tests/PhysicsTests.cpp compares them).
void fastHoughCircles(const cv::Mat& image, std::vector<cv::Vec3f>& circles, double dp, double minDist,
    double param1, double param2, int minRadius, int maxRadius);
