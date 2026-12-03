// The algorithm below is OpenCV's probabilistic Hough transform
// (modules/imgproc/src/hough.cpp, HoughLinesProbabilistic, OpenCV 4.14) with
// a smaller vote store. OpenCV's notice follows.
//
// Copyright (C) 2000, Intel Corporation, all rights reserved.
// Copyright (C) 2013, OpenCV Foundation, all rights reserved.
// Copyright (C) 2014, Itseez, Inc, all rights reserved.
// Third party copyrights are property of their respective owners.
//
// Redistribution and use in source and binary forms, with or without modification,
// are permitted provided that the following conditions are met:
//
//   * Redistribution's of source code must retain the above copyright notice,
//     this list of conditions and the following disclaimer.
//
//   * Redistribution's in binary form must reproduce the above copyright notice,
//     this list of conditions and the following disclaimer in the documentation
//     and/or other materials provided with the distribution.
//
//   * The name of the copyright holders may not be used to endorse or promote products
//     derived from this software without specific prior written permission.
//
// This software is provided by the copyright holders and contributors "as is" and
// any express or implied warranties, including, but not limited to, the implied
// warranties of merchantability and fitness for a particular purpose are disclaimed.
// In no event shall the Intel Corporation or contributors be liable for any direct,
// indirect, incidental, special, exemplary, or consequential damages
// (including, but not limited to, procurement of substitute goods or services;
// loss of use, data, or profits; or business interruption) however caused
// and on any theory of liability, whether in contract, strict liability,
// or tort (including negligence or otherwise) arising in any way out of
// the use of this software, even if advised of the possibility of such damage.

#include "FastHough.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cfloat>
#include <cmath>
#include <cstdint>
#include <limits>

#include <emmintrin.h>
#include <intrin.h>
#include <xmmintrin.h>

namespace
{
    int computeNumangle(double minTheta, double maxTheta, double thetaStep)
    {
        int numangle = cvFloor((maxTheta - minTheta) / thetaStep) + 1;
        if (numangle > 1 && std::fabs(CV_PI - (numangle - 1) * thetaStep) < thetaStep / 2)
            --numangle;
        return numangle;
    }

    // Where each angle's counter for the point (x, y) lies in the vote
    // store: base[n] + cvRound(x * cos + y * sin), four angles at a time. The
    // float products and sum are rounded as the scalar SSE code OpenCV runs
    // rounds them (no fused multiply-add), and the conversion rounds to
    // nearest even as cvRound does, so each distance is the same integer.
    void offsets(float x, float y, const float* cosines, const float* sines, const int* base, int numangle, int* out)
    {
        const __m128 vx = _mm_set1_ps(x), vy = _mm_set1_ps(y);
        for (int n = 0; n < numangle; n += 4)
        {
            const __m128 value = _mm_add_ps(_mm_mul_ps(vx, _mm_loadu_ps(cosines + n)),
                _mm_mul_ps(vy, _mm_loadu_ps(sines + n)));
            const __m128i at = _mm_add_epi32(_mm_cvtps_epi32(value),
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(base + n)));
            _mm_storeu_si128(reinterpret_cast<__m128i*>(out + n), at);
        }
    }

    // The 720 counters a point touches lie in 720 different cache lines of a
    // store of several megabytes, so each vote waits on memory. Asking for
    // the line a few angles ahead keeps several of those waits in flight.
    constexpr int prefetchAhead = 12;

    template <typename Count>
    inline void prefetch(const Count* adata, const int* at, int n, int numangle)
    {
        if (n + prefetchAhead < numangle)
            _mm_prefetch(reinterpret_cast<const char*>(adata + at[n + prefetchAhead]), _MM_HINT_T0);
    }

    // Counters go below zero: a found line takes back the votes of every
    // point on it, including points that have not voted yet.
    template <typename Count>
    void probabilistic(const cv::Mat& image, float rho, float theta, int threshold, int lineLength, int lineGap,
        std::vector<cv::Vec4i>& lines, std::vector<cv::Point>& nzloc, cv::Mat& mask, const cv::Rect& box,
        const std::atomic<bool>* stop)
    {
        const float irho = 1 / rho;
        cv::RNG rng((uint64)-1);
        const int width = image.cols;
        const int height = image.rows;
        const int numangle = computeNumangle(0.0, CV_PI, theta);
        const int numrho = cvRound(((width + height) * 2 + 1) / rho);
        const int center = (numrho - 1) / 2;

        std::vector<float> trigtab(numangle * 2);
        for (int n = 0; n < numangle; n++)
        {
            trigtab[n * 2] = (float)(std::cos((double)n * theta) * irho);
            trigtab[n * 2 + 1] = (float)(std::sin((double)n * theta) * irho);
        }
        const float* ttab = trigtab.data();

        // Each angle's distances over the points' bounding box. The rounded
        // distance is monotonic in x and in y, so a corner holds each extreme.
        std::vector<int> rowStart(numangle + 1), rowMin(numangle);
        const int xs[2] = {box.x, box.x + box.width - 1}, ys[2] = {box.y, box.y + box.height - 1};
        for (int n = 0; n < numangle; n++)
        {
            int lo = std::numeric_limits<int>::max(), hi = std::numeric_limits<int>::min();
            for (const int x : xs)
                for (const int y : ys)
                {
                    const int r = cvRound(x * ttab[n * 2] + y * ttab[n * 2 + 1]);
                    lo = (std::min)(lo, r);
                    hi = (std::max)(hi, r);
                }
            rowMin[n] = lo - 1;
            rowStart[n + 1] = rowStart[n] + (hi - lo + 3);
        }
        std::vector<Count> accum(rowStart[numangle], 0);
        // Index of distance r in angle n's row, as an offset into accum.
        // The table split by component, padded to a multiple of four angles;
        // a padding angle's offset is computed and never used.
        const int padded = (numangle + 3) & ~3;
        std::vector<int> base(padded, 0);
        for (int n = 0; n < numangle; n++)
            base[n] = rowStart[n] - rowMin[n];
        (void)center;
        std::vector<float> cosines(padded, 0.0f), sines(padded, 0.0f);
        std::vector<int> at(padded);
        for (int n = 0; n < numangle; n++)
            cosines[n] = ttab[n * 2], sines[n] = ttab[n * 2 + 1];

        uchar* mdata0 = mask.ptr();
        int count = (int)nzloc.size();

        for (; count > 0; count--)
        {
            if (stop && (count & 255) == 0 && stop->load(std::memory_order_relaxed))
                return;
            int idx = rng.uniform(0, count);
            int max_val = threshold - 1, max_n = 0;
            cv::Point point = nzloc[idx];
            cv::Point line_end[2];
            float a, b;
            int i = point.y, j = point.x, k, xflag;
            int64_t x0, y0, dx0, dy0;
            int good_line;
            const int shift = 16;

            nzloc[idx] = nzloc[count - 1];

            if (!mdata0[i * width + j])
                continue;

            Count* adata = accum.data();
            offsets(static_cast<float>(j), static_cast<float>(i), cosines.data(), sines.data(), base.data(), numangle,
                at.data());
            for (int n = 0; n < prefetchAhead && n < numangle; n++)
                _mm_prefetch(reinterpret_cast<const char*>(adata + at[n]), _MM_HINT_T0);
            for (int n = 0; n < numangle; n++)
            {
                prefetch(adata, at.data(), n, numangle);
                const int val = ++adata[at[n]];
                if (max_val < val)
                {
                    max_val = val;
                    max_n = n;
                }
            }

            if (max_val < threshold)
                continue;

            a = -ttab[max_n * 2 + 1];
            b = ttab[max_n * 2];
            x0 = j;
            y0 = i;
            if (std::fabs(a) > std::fabs(b))
            {
                xflag = 1;
                dx0 = a > 0 ? 1 : -1;
                dy0 = cvRound(b * (1 << shift) / std::fabs(a));
                y0 = (y0 << shift) + (1 << (shift - 1));
            }
            else
            {
                xflag = 0;
                dy0 = b > 0 ? 1 : -1;
                dx0 = cvRound(a * (1 << shift) / std::fabs(b));
                x0 = (x0 << shift) + (1 << (shift - 1));
            }

            for (k = 0; k < 2; k++)
            {
                int gap = 0;
                int64_t x = x0, y = y0, dx = dx0, dy = dy0;
                if (k > 0)
                    dx = -dx, dy = -dy;

                for (;; x += dx, y += dy)
                {
                    int64_t i1, j1;
                    if (xflag)
                    {
                        j1 = x;
                        i1 = y >> shift;
                    }
                    else
                    {
                        j1 = x >> shift;
                        i1 = y;
                    }

                    if (j1 < 0 || j1 >= width || i1 < 0 || i1 >= height)
                        break;

                    const uchar* mdata = mdata0 + i1 * width + j1;
                    if (*mdata)
                    {
                        gap = 0;
                        line_end[k].y = static_cast<int>(i1);
                        line_end[k].x = static_cast<int>(j1);
                    }
                    else if (++gap > lineGap)
                        break;
                }
            }

            good_line = std::abs(line_end[1].x - line_end[0].x) >= lineLength ||
                std::abs(line_end[1].y - line_end[0].y) >= lineLength;

            for (k = 0; k < 2; k++)
            {
                int64_t x = x0, y = y0, dx = dx0, dy = dy0;
                if (k > 0)
                    dx = -dx, dy = -dy;

                for (;; x += dx, y += dy)
                {
                    int64_t i1, j1;
                    if (xflag)
                    {
                        j1 = x;
                        i1 = y >> shift;
                    }
                    else
                    {
                        j1 = x >> shift;
                        i1 = y;
                    }

                    uchar* mdata = mdata0 + i1 * width + j1;
                    if (*mdata)
                    {
                        if (good_line)
                        {
                            adata = accum.data();
                            offsets(static_cast<float>(j1), static_cast<float>(i1), cosines.data(), sines.data(),
                                base.data(), numangle, at.data());
                            for (int n = 0; n < prefetchAhead && n < numangle; n++)
                                _mm_prefetch(reinterpret_cast<const char*>(adata + at[n]), _MM_HINT_T0);
                            for (int n = 0; n < numangle; n++)
                            {
                                prefetch(adata, at.data(), n, numangle);
                                adata[at[n]]--;
                            }
                        }
                        *mdata = 0;
                    }

                    if (i1 == line_end[k].y && j1 == line_end[k].x)
                        break;
                }
            }

            if (good_line)
                lines.emplace_back(line_end[0].x, line_end[0].y, line_end[1].x, line_end[1].y);
        }
    }
}

void fastHoughLinesP(const cv::Mat& image, std::vector<cv::Vec4i>& lines, double rho, double theta,
    int threshold, double minLineLength, double maxLineGap, const std::atomic<bool>* stop)
{
    CV_Assert(image.type() == CV_8UC1);
    lines.clear();
    const int width = image.cols, height = image.rows;
    cv::Mat mask(height, width, CV_8UC1);
    std::vector<cv::Point> nzloc;
    int minX = width, minY = height, maxX = -1, maxY = -1;
    const auto mark = [&](uchar* mdata, int x, int y)
    {
        mdata[x] = 1;
        nzloc.emplace_back(x, y);
        minX = (std::min)(minX, x);
        maxX = (std::max)(maxX, x);
        minY = (std::min)(minY, y);
        maxY = (std::max)(maxY, y);
    };
    // Sixteen pixels at a time: masks are mostly empty.
    const __m128i zero = _mm_setzero_si128();
    for (int y = 0; y < height; y++)
    {
        const uchar* data = image.ptr(y);
        uchar* mdata = mask.ptr(y);
        std::fill(mdata, mdata + width, uchar(0));
        int x = 0;
        for (; x + 16 <= width; x += 16)
        {
            unsigned set = ~static_cast<unsigned>(_mm_movemask_epi8(_mm_cmpeq_epi8(
                _mm_loadu_si128(reinterpret_cast<const __m128i*>(data + x)), zero))) & 0xFFFFu;
            for (; set; set &= set - 1)
            {
                unsigned long bit;
                _BitScanForward(&bit, set);
                mark(mdata, x + static_cast<int>(bit), y);
            }
        }
        for (; x < width; x++)
            if (data[x])
                mark(mdata, x, y);
    }
    if (nzloc.empty())
        return;
    const cv::Rect box(minX, minY, maxX - minX + 1, maxY - minY + 1);
    // A counter moves by at most one per point either way.
    if (nzloc.size() <= static_cast<std::size_t>(std::numeric_limits<std::int16_t>::max()))
        probabilistic<std::int16_t>(image, (float)rho, (float)theta, threshold, cvRound(minLineLength),
            cvRound(maxLineGap), lines, nzloc, mask, box, stop);
    else
        probabilistic<int>(image, (float)rho, (float)theta, threshold, cvRound(minLineLength),
            cvRound(maxLineGap), lines, nzloc, mask, box, stop);
}

namespace
{
    struct EstimatedCircle
    {
        cv::Vec3f c;
        int accum = 0;
    };

    bool cmpAccum(const EstimatedCircle& left, const EstimatedCircle& right)
    {
        if (left.accum != right.accum)
            return left.accum > right.accum;
        if (left.c[2] != right.c[2])
            return left.c[2] > right.c[2];
        if (left.c[0] != right.c[0])
            return left.c[0] < right.c[0];
        return left.c[1] < right.c[1];
    }
}

void fastHoughCircles(const cv::Mat& image, std::vector<cv::Vec3f>& circles, double dpIn, double minDistIn,
    double param1, double param2, int minRadius, int maxRadius)
{
    CV_Assert(!image.empty() && image.type() == CV_8UC1 && dpIn > 0 && minDistIn > 0 && param1 > 0 && param2 > 0);
    CV_Assert(maxRadius >= 0); // a negative maximum asks OpenCV for centers only
    circles.clear();
    const int cannyThreshold = cvRound(param1), accThreshold = cvRound(param2);
    minRadius = (std::max)(0, minRadius);
    if (maxRadius <= 0)
        maxRadius = (std::max)(image.rows, image.cols);
    else if (maxRadius <= minRadius)
        maxRadius = minRadius + 2;
    const float dp = (std::max)(static_cast<float>(dpIn), 1.f);
    const float idp = 1.f / dp;
    const float minDist = static_cast<float>(minDistIn);

    cv::Mat dx, dy, edges;
    cv::Sobel(image, dx, CV_16S, 1, 0, 3, 1, 0, cv::BORDER_REPLICATE);
    cv::Sobel(image, dy, CV_16S, 0, 1, 3, 1, 0, cv::BORDER_REPLICATE);
    cv::Canny(dx, dy, edges, (std::max)(1, cannyThreshold / 2), cannyThreshold, false);

    const int rows = edges.rows, cols = edges.cols;
    const int acols = cvCeil(cols * idp), arows = cvCeil(rows * idp);
    const int astep = acols + 2, accRows = arows + 2;
    // A vote lands at most maxRadius / dp accumulator rows from its point.
    const int pad = cvCeil(maxRadius * idp) + 3;
    const int bandCount = (std::max)(1, (std::min)(cv::getNumThreads(), rows / 32));
    const int bandRows = (rows + bandCount - 1) / bandCount;
    struct Band
    {
        int lo = 0, hi = 0;
        std::vector<int> votes;
        std::vector<cv::Point> points;
    };
    std::vector<Band> bands(bandCount);
    cv::parallel_for_(cv::Range(0, bandCount), [&](const cv::Range& range)
    {
        for (int b = range.start; b < range.end; ++b)
        {
            Band& band = bands[b];
            const int r0 = b * bandRows, r1 = (std::min)(rows, r0 + bandRows);
            band.lo = (std::max)(0, cvFloor(r0 * idp) - pad);
            band.hi = (std::min)(arows, cvCeil(r1 * idp) + pad);
            band.votes.assign(static_cast<std::size_t>((std::max)(0, band.hi - band.lo)) * astep, 0);
            int* votes = band.votes.data() - static_cast<std::ptrdiff_t>(band.lo) * astep;
            for (int y = r0; y < r1; ++y)
            {
                const uchar* edgeData = edges.ptr<uchar>(y);
                const short* dxData = dx.ptr<short>(y);
                const short* dyData = dy.ptr<short>(y);
                for (int x = 0; x < cols; ++x)
                {
                    if (!edgeData[x])
                        continue;
                    const float vx = dxData[x], vy = dyData[x];
                    if (vx == 0 && vy == 0)
                        continue;
                    const float mag = std::sqrt(vx * vx + vy * vy);
                    if (mag < 1.0f)
                        continue;
                    band.points.emplace_back(x, y);
                    int sx = cvRound((vx * idp) * 1024 / mag);
                    int sy = cvRound((vy * idp) * 1024 / mag);
                    const int x0 = cvRound((x * idp) * 1024);
                    const int y0 = cvRound((y * idp) * 1024);
                    for (int k1 = 0; k1 < 2; k1++)
                    {
                        int x1 = x0 + minRadius * sx;
                        int y1 = y0 + minRadius * sy;
                        for (int r = minRadius; r <= maxRadius; x1 += sx, y1 += sy, r++)
                        {
                            const int x2 = x1 >> 10, y2 = y1 >> 10;
                            if ((unsigned)x2 >= (unsigned)acols || (unsigned)y2 >= (unsigned)arows)
                                break;
                            CV_DbgAssert(y2 >= band.lo && y2 < band.hi);
                            votes[y2 * astep + x2]++;
                        }
                        sx = -sx;
                        sy = -sy;
                    }
                }
            }
        }
    });

    // Points in row order, as OpenCV's mask holds them; and an index of
    // where each image row's points start.
    std::vector<cv::Point> points;
    for (auto& band : bands)
        points.insert(points.end(), band.points.begin(), band.points.end());
    if (points.empty())
        return;
    std::vector<int> rowStart(rows + 1, 0);
    for (const auto& p : points)
        ++rowStart[p.y + 1];
    for (int y = 0; y < rows; ++y)
        rowStart[y + 1] += rowStart[y];

    cv::Mat accum(accRows, astep, CV_32SC1);
    cv::parallel_for_(cv::Range(0, accRows), [&](const cv::Range& range)
    {
        for (int y = range.start; y < range.end; ++y)
        {
            int* row = accum.ptr<int>(y);
            std::fill(row, row + astep, 0);
            for (const auto& band : bands)
                if (y >= band.lo && y < band.hi)
                {
                    const int* from = band.votes.data() + static_cast<std::size_t>(y - band.lo) * astep;
                    for (int x = 0; x < astep; ++x)
                        row[x] += from[x];
                }
        }
    });
    bands.clear();

    const int* adata = accum.ptr<int>();
    const int stripes = (std::max)(1, cv::getNumThreads());
    std::vector<std::vector<int>> found(stripes);
    cv::parallel_for_(cv::Range(0, stripes), [&](const cv::Range& range)
    {
        for (int s = range.start; s < range.end; ++s)
        {
            const int y0 = 1 + (accRows - 2) * s / stripes, y1 = 1 + (accRows - 2) * (s + 1) / stripes;
            for (int y = y0; y < y1; ++y)
                for (int x = 1, base = y * astep + 1; x < astep - 1; ++x, ++base)
                    if (adata[base] > accThreshold && adata[base] > adata[base - 1] && adata[base] >= adata[base + 1] &&
                        adata[base] > adata[base - astep] && adata[base] >= adata[base + astep])
                        found[s].push_back(base);
        }
    });
    std::vector<int> centers;
    for (const auto& f : found)
        centers.insert(centers.end(), f.begin(), f.end());
    if (centers.empty())
        return;
    std::sort(centers.begin(), centers.end(), [adata](int l1, int l2)
        { return adata[l1] > adata[l2] || (adata[l1] == adata[l2] && l1 < l2); });

    // Each center's radius: the ring of edge points, a dp wide, with the
    // most points for its radius. Which points are counted and how they are
    // binned is OpenCV's; the order they are counted in does not matter.
    const float dr = dp;
    const float minRadius2 = (float)minRadius * minRadius, maxRadius2 = (float)maxRadius * maxRadius;
    const int nBinsPerDr = 10;
    const int nBins = cvRound((maxRadius - minRadius) / dr * nBinsPerDr);
    std::vector<EstimatedCircle> estimates(centers.size());
    cv::parallel_for_(cv::Range(0, static_cast<int>(centers.size())), [&](const cv::Range& range)
    {
        std::vector<int> bins(nBins);
        for (int i = range.start; i < range.end; ++i)
        {
            const int ofs = centers[i];
            const int y = ofs / astep;
            const int x = ofs - y * astep;
            const cv::Point2f curCenter((x + 0.5f) * dr, (y + 0.5f) * dr);
            const int rOuter = maxRadius + 1;
            const int xs = (std::max)(int(curCenter.x - rOuter), 0), xe = (std::min)(int(curCenter.x + rOuter), cols);
            const int ys = (std::max)(int(curCenter.y - rOuter), 0), ye = (std::min)(int(curCenter.y + rOuter), rows);
            std::fill(bins.begin(), bins.end(), 0);
            int nzCount = 0;
            for (int py = ys; py < ye; ++py)
            {
                const float ddy = curCenter.y - py;
                const float dy2 = ddy * ddy;
                const cv::Point* p = points.data() + rowStart[py];
                const cv::Point* end = points.data() + rowStart[py + 1];
                p = std::lower_bound(p, end, xs, [](const cv::Point& a, int v) { return a.x < v; });
                for (; p != end && p->x < xe; ++p)
                {
                    const float ddx = curCenter.x - p->x;
                    const float r2 = ddx * ddx + dy2;
                    if (minRadius2 <= r2 && r2 <= maxRadius2)
                    {
                        const float d = std::sqrt(r2);
                        const int bin = (std::max)(0, (std::min)(nBins - 1, cvRound((d - minRadius) / dr * nBinsPerDr)));
                        bins[bin]++;
                        ++nzCount;
                    }
                }
            }
            int maxCount = 0;
            float rBest = 0;
            if (nzCount)
            {
                for (int j = nBins - 1; j > 0; j--)
                {
                    if (bins[j])
                    {
                        const int upbin = j;
                        int curCount = 0;
                        for (; j > upbin - nBinsPerDr && j >= 0; j--)
                            curCount += bins[j];
                        const float rCur = (upbin + j) / 2.f / nBinsPerDr * dr + minRadius;
                        if ((curCount * rBest >= maxCount * rCur) || (rBest < FLT_EPSILON && curCount >= maxCount))
                        {
                            rBest = rCur;
                            maxCount = curCount;
                        }
                    }
                }
            }
            estimates[i] = {cv::Vec3f(curCenter.x, curCenter.y, rBest), maxCount};
        }
    });
    std::erase_if(estimates, [accThreshold](const EstimatedCircle& e) { return e.accum <= accThreshold; });
    std::sort(estimates.begin(), estimates.end(), cmpAccum);

    const float minDist2 = minDist * minDist;
    for (const auto& estimate : estimates)
    {
        const cv::Vec3f& circle = estimate.c;
        bool good = true;
        for (const auto& kept : circles)
        {
            const float distX = circle[0] - kept[0], distY = circle[1] - kept[1];
            if (distX * distX + distY * distY < minDist2)
            {
                good = false;
                break;
            }
        }
        if (good)
            circles.push_back(circle);
    }
}
