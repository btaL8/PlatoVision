#include "TurnIndicator.h"

#include <opencv2/imgproc.hpp>

#include <algorithm>
#include <cmath>

namespace
{
    // Measured on 1080 x 2460 recordings of 1v1 and 2v2 matches
    // (MatchLogs 2026-12-07): the player bar is rows 100-360.
    constexpr double referenceWidth = 1080.0;
    constexpr double barTop = 100.0, barBottom = 360.0;
    // A ring alone is about 1,500 px; smaller blue parts are not a ring.
    constexpr double minPart = 800.0;
    // The ring and badge together: 6,500 px and 137 px wide in 2v2, 13,400
    // px and 195 px wide in 1v1.
    constexpr double badgeArea = 4000.0, badgeWidth = 120.0;
    // Size alone is not enough: in 1v1 the opponent's ring pulses up to
    // 124 x 122 px and 5,400 px. The badge is a solid pill under the ring,
    // so the part is wider than tall (1.12-1.18 in 6,208 sampled frames of
    // 19 matches; a ring alone 0.98-1.03) and its bottom tenth spans the
    // whole part (0.96-0.97 of the width; a ring's thin arc 0.51-0.61).
    // A chat message shown over the bar is the same blue with a solid
    // bottom, but much wider (312 x 93 px, 3.35, in قيم-0023).
    constexpr double badgeAspect = 1.08, badgeMaxAspect = 1.3, badgeBottomSpan = 0.8;

    bool badgeShape(const cv::Mat& labels, int label, const cv::Rect& box)
    {
        if (box.width < badgeAspect * box.height || box.width > badgeMaxAspect * box.height)
            return false;
        const int band = (std::max)(1, box.height / 10);
        int left = box.x + box.width, right = box.x - 1;
        for (int y = box.y + box.height - band; y < box.y + box.height; ++y)
        {
            const int* row = labels.ptr<int>(y);
            for (int x = box.x; x < box.x + box.width; ++x)
            {
                if (row[x] == label)
                {
                    left = (std::min)(left, x);
                    right = (std::max)(right, x);
                }
            }
        }
        return right - left + 1 >= badgeBottomSpan * box.width;
    }
}

const char* turnName(TurnOwner owner)
{
    switch (owner)
    {
    case TurnOwner::Mine: return "mine";
    case TurnOwner::Other: return "other";
    default: return "unsettled";
    }
}

TurnReading readTurnBadge(const cv::Mat& frame)
{
    TurnReading reading;
    // The game's screen is portrait (2460 / 1080 = 2.28).
    if (frame.empty() || frame.type() != CV_8UC3 || frame.rows < 1.8 * frame.cols)
        return reading;
    const double scale = frame.cols / referenceWidth;
    const int top = cvRound(barTop * scale);
    const int bottom = (std::min)(frame.rows, cvRound(barBottom * scale));
    if (bottom <= top)
        return reading;
    const cv::Mat bar = frame.rowRange(top, bottom);

    // The game's blue (BGR about 238, 133, 21), and the rows and columns
    // that hold any of it.
    thread_local cv::Mat mask, labels, stats, centroids;
    mask.create(bar.size(), CV_8U);
    int left = bar.cols, right = -1, first = -1, last = -1, count = 0;
    for (int y = 0; y < bar.rows; ++y)
    {
        const auto* pixel = bar.ptr<cv::Vec3b>(y);
        auto* out = mask.ptr<uchar>(y);
        int rowFirst = -1, rowLast = -1;
        for (int x = 0; x < bar.cols; ++x)
        {
            const int b = pixel[x][0], g = pixel[x][1], r = pixel[x][2];
            const bool isBlue = b > 180 && r < 90 && g > 90 && g < 180 && b - g > 60;
            out[x] = isBlue ? 255 : 0;
            if (isBlue)
            {
                if (rowFirst < 0)
                    rowFirst = x;
                rowLast = x;
                ++count;
            }
        }
        if (rowFirst >= 0)
        {
            left = (std::min)(left, rowFirst);
            right = (std::max)(right, rowLast);
            if (first < 0)
                first = y;
            last = y;
        }
    }
    const double area2 = scale * scale;
    if (count < minPart * area2)
        return reading;

    // Parts are labelled only where there is blue: a third of the time of
    // the whole bar, with the same parts. Even offsets keep the labelling's
    // 2 x 2 blocks where they were.
    left &= ~1;
    first &= ~1;
    const cv::Rect blueArea(left, first, right - left + 1, last - first + 1);
    const int parts = cv::connectedComponentsWithStats(mask(blueArea), labels, stats, centroids, 8, CV_32S);
    // The badge may sit beside a larger blue part (a chat message), so every
    // part is checked for it; without it the largest part is another
    // player's ring.
    int largest = 0, badge = 0;
    for (int i = 1; i < parts; ++i)
    {
        const int area = stats.at<int>(i, cv::CC_STAT_AREA);
        if (area < minPart * area2)
            continue;
        if (largest == 0 || area > stats.at<int>(largest, cv::CC_STAT_AREA))
            largest = i;
        const cv::Rect part(stats.at<int>(i, cv::CC_STAT_LEFT), stats.at<int>(i, cv::CC_STAT_TOP),
            stats.at<int>(i, cv::CC_STAT_WIDTH), stats.at<int>(i, cv::CC_STAT_HEIGHT));
        if (area >= badgeArea * area2 && part.width >= badgeWidth * scale && badgeShape(labels, i, part) &&
            (badge == 0 || area > stats.at<int>(badge, cv::CC_STAT_AREA)))
            badge = i;
    }
    if (largest == 0)
        return reading;

    const int chosen = badge != 0 ? badge : largest;
    reading.owner = badge != 0 ? TurnOwner::Mine : TurnOwner::Other;
    reading.area = stats.at<int>(chosen, cv::CC_STAT_AREA);
    reading.box = {left + stats.at<int>(chosen, cv::CC_STAT_LEFT), top + first + stats.at<int>(chosen, cv::CC_STAT_TOP),
        stats.at<int>(chosen, cv::CC_STAT_WIDTH), stats.at<int>(chosen, cv::CC_STAT_HEIGHT)};
    // The word shows only above the owner's picture, at the top right: in 21
    // matches every reading of the 512 owner shots had its part right of
    // the middle (2v2 at 785 px and more, 1v1 at 540 px and more). A part of
    // its shape anywhere else is not read as anyone's turn.
    if (badge != 0 && 2 * reading.box.x + reading.box.width < frame.cols)
        reading.owner = TurnOwner::Unknown;
    return reading;
}

void TurnHistory::observe(double timestamp, TurnOwner owner)
{
    if (!std::isfinite(timestamp))
        return;
    // A clock that went back belongs to another stream or replay.
    if (!readings_.empty() && timestamp <= readings_.back().first)
        readings_.clear();
    readings_.emplace_back(timestamp, owner);
    while (readings_.front().first < timestamp - keepSeconds)
        readings_.pop_front();
}

TurnHistory::Verdict TurnHistory::verdict(double until) const
{
    Verdict verdict;
    for (const auto& [time, owner] : readings_)
    {
        if (time < until - windowSeconds || time > until)
            continue;
        if (owner == TurnOwner::Mine)
            ++verdict.mine;
        else if (owner == TurnOwner::Other)
            ++verdict.other;
        else
            ++verdict.unclear;
    }
    if (verdict.mine + verdict.other + verdict.unclear < minReadings || verdict.unclear > 0)
        return verdict;
    if (verdict.other == 0)
        verdict.owner = TurnOwner::Mine;
    else if (verdict.mine == 0)
        verdict.owner = TurnOwner::Other;
    return verdict;
}

bool TurnGate::coveredBadge(double timestamp, const TurnReading& reading) const
{
    const int slack = (std::max)(4, badge_.width / 25);
    return mine_ && reading.owner == TurnOwner::Other && timestamp - last_ <= coveredSeconds &&
        reading.box.height < badge_.height && std::abs(reading.box.x - badge_.x) <= slack &&
        std::abs(reading.box.br().x - badge_.br().x) <= slack && std::abs(reading.box.br().y - badge_.br().y) <= slack;
}

bool TurnGate::mineAfter(double quiet) const
{
    const double now = time_ + (std::max)(quiet, 0.0);
    if (mine_)
        return last_ == time_ || now - last_ <= coveredSeconds;
    return seen_ >= settleReadings && now - since_ >= settleSeconds;
}

bool TurnGate::mineAt(double timestamp, const TurnReading& reading) const
{
    return mineAfter(timestamp - time_) && TurnGate(*this).observe(timestamp, reading);
}

bool TurnGate::observe(double timestamp, const TurnReading& reading)
{
    if (!std::isfinite(timestamp))
        return mine_;
    // A clock that went back belongs to another stream or replay.
    if (started_ && timestamp < time_)
        *this = {};
    started_ = true;
    time_ = timestamp;
    if (reading.owner == TurnOwner::Mine)
    {
        badge_ = reading.box;
        last_ = timestamp;
        if (seen_++ == 0)
            since_ = timestamp;
        mine_ = mine_ || (seen_ >= settleReadings && timestamp - since_ >= settleSeconds);
    }
    else if (!coveredBadge(timestamp, reading))
    {
        seen_ = 0;
        mine_ = false;
    }
    return mine_;
}
