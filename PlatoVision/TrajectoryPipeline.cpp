#include "TrajectoryPipeline.h"
#include "TextOverlay.h"
#include "LivePhysicsCalibrator.h"

#include "TrajectoryPrecision.h"
#include "ReboundCalibration.h"
#include "SpeculativeWork.h"
#include "TrajectoryValidator.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <limits>
#include <span>

TrajectoryPipeline::PowerBar TrajectoryPipeline::powerBar(const cv::Rect& tableRect)
{
    PowerBar bar;
    const auto bounds = ReboundCalibration::contactBounds(tableRect).reference;
    if (bounds.width <= 0 || bounds.height <= 0)
        return bar;
    // Positions relative to the calibrated cushion bounds in the reference capture.
    bar.centerX = bounds.x - 76.0f / 298.0f * bounds.width;
    bar.topY = bounds.y + 302.0f / 602.0f * bounds.height;
    bar.scaleY = bounds.height / 602.0f;
    bar.scaleX = bounds.width / 298.0f;
    bar.valid = true;
    return bar;
}

std::optional<float> TrajectoryPipeline::readShotPower(const cv::Mat& frame, const cv::Rect& tableRect)
{
    const auto bar = powerBar(tableRect);
    if (frame.type() != CV_8UC3 || !bar.valid)
        return std::nullopt;

    constexpr int barRows = PowerBar::rows;
    const float centerX = bar.centerX;
    const float topY = bar.topY;
    const float scaleY = bar.scaleY;
    const float scaleX = bar.scaleX;
    const int left = cvRound(centerX - 3.0f * scaleX);
    const int right = cvRound(centerX + 3.0f * scaleX);
    const int outerLeft = cvRound(centerX - 7.0f * scaleX);
    const int outerRight = cvRound(centerX + 7.0f * scaleX);
    if (outerLeft < 0 || outerRight >= frame.cols || cvRound(topY) < 0 ||
        cvRound(topY + (barRows - 1) * scaleY) >= frame.rows)
        return std::nullopt;

    int yellowRows = 0, redRows = 0;
    int markerStart = -1;
    int markerRun = 0;
    for (int row = 0; row < barRows; ++row)
    {
        const auto* pixels = frame.ptr<cv::Vec3b>(cvRound(topY + row * scaleY));
        // The bright gradient persists on both flanks even when the
        // central stick obscures most of the bar during a light pull.
        const auto& a = pixels[outerLeft];
        const auto& b = pixels[outerRight];
        const auto yellow = [](cv::Vec3b p) {
            return p[2] > 105 && p[1] > 145 && p[1] - p[0] > 70 && p[2] - p[0] > 55;
        };
        const auto red = [](cv::Vec3b p) {
            return p[2] > 145 && p[2] - p[1] > 65 && p[2] - p[0] > 75;
        };
        if (row >= 12 && row < 85 && yellow(a) && yellow(b)) ++yellowRows;
        if (row >= 220 && row < 298 && red(a) && red(b)) ++redRows;
        bool markerPixel = false;
        for (int x = left; x <= right; ++x)
        {
            const auto& pixel = pixels[x];
            markerPixel |= pixel[0] > 90 && pixel[2] > 150 &&
                pixel[0] > (a[0] + b[0]) / 2 + 55;
        }
        markerRun = markerPixel ? markerRun + 1 : 0;
        if (markerRun == 3 && markerStart < 0)
            markerStart = row - 2;
    }

    if (yellowRows < 48 || redRows < 51 || markerStart < 0)
        return std::nullopt;

    const float byRow = static_cast<float>(markerStart) / (barRows - 1);
    // The bar's end, where a full pull always stops.
    constexpr int fullRow = 301;
    if (markerStart >= fullRow)
        return byRow;

    // Between the rows: where the column's blue rises half way from the bar's
    // to the marker's, to a fraction of a pixel. Against the launch speeds of
    // 98 tracked strokes the spread falls from 0.19 % to 0.15 % (median).
    const auto blue = [&](int y)
    {
        const auto* pixels = frame.ptr<cv::Vec3b>(y);
        int sum = 0;
        for (int x = left; x <= right; ++x)
            sum += pixels[x][0];
        return static_cast<float>(sum) / (right - left + 1);
    };
    const int start = cvRound(topY + markerStart * scaleY);
    const int above = cvRound(4.0f * scaleY), before = cvRound(2.0f * scaleY);
    if (start - above < 0 || start + before >= frame.rows)
        return byRow;
    const float dark = (blue(start - above) + blue(start - above + 1) + blue(start - above + 2)) / 3.0f;
    float bright = 0.0f;
    for (int y = start; y <= start + before; ++y)
        bright = (std::max)(bright, blue(y));
    const float half = 0.5f * (dark + bright);
    if (bright - dark < 40.0f)
        return byRow;
    for (int y = start + before; y > start - above; --y)
    {
        const float here = blue(y), previous = blue(y - 1);
        if (here < half || previous >= half)
            continue;
        // Where the bar reads as the launch law takes it: 113 strokes'
        // tracked speeds, and the struck ball of 194 (flat within 0.15 row).
        constexpr float rowsAfterEdge = 0.37f;
        const float edge = y - 1 + (half - previous) / (here - previous);
        const float power = ((edge - topY) / scaleY + rowsAfterEdge) / (barRows - 1);
        return std::abs(power - byRow) <= 2.0f / (barRows - 1) ? power : byRow;
    }
    return byRow;
}

namespace
{
    // One bit per 24-bit BGR color: set where OpenCV's HSV conversion and the
    // felt's range test (H 35-90, S and V at least 50 and 40) accept it. Built
    // once with those same OpenCV calls over every color, so a lookup gives
    // exactly their answer without converting each frame.
    const std::vector<std::uint8_t>& feltColors()
    {
        static const auto bits = []
        {
            cv::Mat colors(4096, 4096, CV_8UC3), hsv, felt;
            for (int y = 0; y < colors.rows; ++y)
            {
                auto* row = colors.ptr<cv::Vec3b>(y);
                for (int x = 0; x < colors.cols; ++x)
                {
                    const int index = y * colors.cols + x;
                    row[x] = cv::Vec3b(index & 255, (index >> 8) & 255, (index >> 16) & 255);
                }
            }
            cv::cvtColor(colors, hsv, cv::COLOR_BGR2HSV);
            cv::inRange(hsv, cv::Scalar(35, 50, 40), cv::Scalar(90, 255, 255), felt);
            std::vector<std::uint8_t> packed(felt.total() / 8);
            const uchar* accepted = felt.ptr<uchar>();
            for (std::size_t i = 0; i < felt.total(); ++i)
                if (accepted[i])
                    packed[i >> 3] |= static_cast<std::uint8_t>(1u << (i & 7));
            return packed;
        }();
        return bits;
    }

    // Largest green felt region inside the area, in frame coordinates.
    cv::Rect largestFeltRegion(const cv::Mat& frame, const cv::Rect& area)
    {
        const cv::Mat pixels = frame(area);
        cv::Mat greenMask(pixels.size(), CV_8UC1);
        const std::uint8_t* bits = feltColors().data();
        cv::parallel_for_(cv::Range(0, pixels.rows), [&](const cv::Range& rows)
        {
            for (int y = rows.start; y < rows.end; ++y)
            {
                const uchar* p = pixels.ptr<uchar>(y);
                uchar* out = greenMask.ptr<uchar>(y);
                for (int x = 0; x < pixels.cols; ++x, p += 3)
                {
                    const unsigned index = p[0] | (p[1] << 8) | (p[2] << 16);
                    out[x] = (bits[index >> 3] >> (index & 7)) & 1 ? 255 : 0;
                }
            }
        }, 4);

        std::vector<std::vector<cv::Point>> contours;
        cv::findContours(greenMask, contours, cv::RETR_EXTERNAL, cv::CHAIN_APPROX_SIMPLE);
        cv::Rect tableRect;
        double largestArea = 1000.0;
        for (const auto& contour : contours)
        {
            const double contourArea = cv::contourArea(contour);
            if (contourArea > largestArea)
            {
                largestArea = contourArea;
                tableRect = cv::boundingRect(contour);
            }
        }
        if (!tableRect.empty())
            tableRect += area.tl();
        return tableRect;
    }

    cv::Rect detectTableRect(const cv::Mat& frame, const cv::Rect& previous)
    {
        const cv::Rect frameBounds(0, 0, frame.cols, frame.rows);
        if (!previous.empty())
        {
            // The table rarely moves. Search a margin around the previous
            // rectangle first. A region that does not reach the margin is the
            // same connected component a full-frame search would return.
            const int margin = 8 + (std::max)(previous.width, previous.height) / 20;
            const cv::Rect area = cv::Rect(previous.x - margin, previous.y - margin,
                previous.width + 2 * margin, previous.height + 2 * margin) & frameBounds;
            const cv::Rect found = largestFeltRegion(frame, area);
            const auto touches = [&](int edge, int limit, int frameLimit)
            { return edge == limit && limit != frameLimit; };
            if (!found.empty() &&
                !touches(found.x, area.x, 0) && !touches(found.y, area.y, 0) &&
                !touches(found.x + found.width, area.x + area.width, frame.cols) &&
                !touches(found.y + found.height, area.y + area.height, frame.rows) &&
                found.area() * 2 >= previous.area())
                return found;
        }
        return largestFeltRegion(frame, frameBounds);
    }

    float tableShortSide(const cv::Rect& tableRect)
    {
        return static_cast<float>((std::min)(tableRect.width, tableRect.height));
    }

    std::optional<cv::Vec3b> feltSample(const cv::Mat& frame, cv::Point2f point)
    {
        const int x = cvRound(point.x), y = cvRound(point.y);
        if (x < 2 || x + 2 >= frame.cols || y < 2 || y + 2 >= frame.rows)
            return std::nullopt;

        std::array<std::array<uchar, 25>, 3> channels{};
        std::size_t n = 0;
        for (int dy = -2; dy <= 2; ++dy)
        {
            const auto* row = frame.ptr<cv::Vec3b>(y + dy);
            for (int dx = -2; dx <= 2; ++dx, ++n)
                for (int k = 0; k < 3; ++k)
                    channels[k][n] = row[x + dx][k];
        }

        cv::Vec3b color;
        for (int k = 0; k < 3; ++k)
        {
            auto& values = channels[k];
            std::nth_element(values.begin(), values.begin() + 12, values.end());
            color[k] = values[12];
        }
        if (color[1] - (std::max)(color[0], color[2]) < 25)
            return std::nullopt;
        return color;
    }

    bool hasBrightGuideRim(const cv::Mat& frame, const DetectedBall& ball, cv::Point2f across)
    {
        const float inner = 0.70f * ball.radius;
        const float outer = 1.10f * ball.radius;
        const int cx = cvRound(ball.center.x), cy = cvRound(ball.center.y), half = cvCeil(outer);
        if (cx - half < 0 || cx + half >= frame.cols || cy - half < 0 || cy + half >= frame.rows)
            return false;

        std::array<int, 2> sampled{}, bright{};
        for (int y = cy - half; y <= cy + half; ++y)
        {
            const auto* row = frame.ptr<cv::Vec3b>(y);
            for (int x = cx - half; x <= cx + half; ++x)
            {
                const cv::Point2f offset(x - ball.center.x, y - ball.center.y);
                const float squared = offset.dot(offset);
                const float side = offset.dot(across);
                if (squared < inner * inner || squared > outer * outer ||
                    std::abs(side) <= 0.20f * ball.radius)
                    continue;

                const int index = side < 0.0f ? 0 : 1;
                const auto& p = row[x];
                const int low = (std::min)({p[0], p[1], p[2]});
                const int high = (std::max)({p[0], p[1], p[2]});
                ++sampled[index];
                bright[index] += low >= 140 && high - low <= 55;
            }
        }
        return sampled[0] >= 8 && sampled[1] >= 8 &&
            5 * bright[0] >= sampled[0] && 5 * bright[1] >= sampled[1];
    }

    bool isRailGuideRing(
        const cv::Mat& frame,
        const cv::Rect2f& bounds,
        const DetectedAim& aim,
        const DetectedBall& ball)
    {
        // A guide ring has a felt-colored interior. Only consider green-heavy
        // candidates at the guide tip and near a calibrated cushion.
        const float radius = ball.radius;
        const double tipDistance = cv::norm(ball.center - aim.end);
        if (ball.isCueBall || ball.confidence > 0.33f || radius <= 0.0f)
            return false;

        const auto fromStart = ball.center - aim.start;
        const cv::Point2f across(-aim.direction.y, aim.direction.x);
        const float offset = std::abs(fromStart.dot(across));
        if (fromStart.dot(aim.direction) <= 0.0f || offset > radius)
            return false;
        if (tipDistance > 4.25f * radius &&
            ((ball.center - aim.end).dot(aim.direction) <= 0.0f || offset > 0.5f * radius))
            return false;

        const auto& c = ball.center;
        const float side = (std::min)(std::abs(c.x - bounds.x), std::abs(c.x - (bounds.x + bounds.width)));
        const float end = (std::min)(std::abs(c.y - bounds.y), std::abs(c.y - (bounds.y + bounds.height)));
        if ((std::min)(side, end) > 1.25f * radius)
            return false;

        const float sampleDistance = 2.1f * radius;
        const cv::Point2f alongRail = side < end
            ? cv::Point2f(0, sampleDistance) : cv::Point2f(sampleDistance, 0);
        const auto left = feltSample(frame, c - alongRail);
        const auto right = feltSample(frame, c + alongRail);
        if (!left && !right)
            return false;

        const float inner = 0.70f * radius;
        const int cx = cvRound(c.x), cy = cvRound(c.y), half = cvCeil(inner);
        if (cx - half < 0 || cx + half >= frame.cols || cy - half < 0 || cy + half >= frame.rows)
            return false;

        const auto similar = [](const cv::Vec3b& pixel, const std::optional<cv::Vec3b>& reference)
        {
            if (!reference)
                return false;
            return std::abs(pixel[0] - (*reference)[0]) <= 30 &&
                std::abs(pixel[1] - (*reference)[1]) <= 30 &&
                std::abs(pixel[2] - (*reference)[2]) <= 30;
        };
        int sampled = 0, matchingLeft = 0, matchingRight = 0;
        for (int y = cy - half; y <= cy + half; ++y)
        {
            const auto* row = frame.ptr<cv::Vec3b>(y);
            for (int x = cx - half; x <= cx + half; ++x)
            {
                const cv::Point2f point(static_cast<float>(x), static_cast<float>(y));
                const auto fromCenter = point - c;
                if (fromCenter.dot(fromCenter) > inner * inner ||
                    std::abs((point - aim.start).dot(across)) <= 0.18f * radius)
                    continue;

                ++sampled;
                matchingLeft += similar(row[x], left);
                matchingRight += similar(row[x], right);
            }
        }
        if (sampled < 8)
            return false;

        const int matching = (std::max)(matchingLeft, matchingRight);
        if (tipDistance <= 2.0f * radius && ball.confidence <= 0.30f &&
            5 * matching >= 2 * sampled)
            return true;

        // When the detected line ends early or shading covers part of the
        // interior, confirm the pale ring on both sides of the guide.
        return 4 * matching >= sampled && hasBrightGuideRim(frame, ball, across);
    }

    bool hasBallOrPocketContact(const PhysicsResult& prediction)
    {
        return std::any_of(prediction.cuePath.begin(), prediction.cuePath.end(),
            [](const TrajectorySegment& leg)
            {
                return leg.endType == CollisionType::Ball || leg.endType == CollisionType::Pocket;
            });
    }

    bool sameVisibleRoute(
        const PhysicsResult& current,
        const PhysicsResult& stabilized,
        const TableModel& table,
        float tolerance)
    {
        if (!stabilized.valid || current.cuePath.size() != stabilized.cuePath.size())
            return false;

        for (std::size_t i = 0; i < current.cuePath.size(); ++i)
        {
            const auto& a = current.cuePath[i];
            const auto& b = stabilized.cuePath[i];
            if (a.endType != b.endType || a.contactNormal != b.contactNormal)
                return false;
        }

        const auto currentCount =
            TrajectoryValidator::drawablePrefix(current.cuePath, table, table.ballRadius);
        const auto stabilizedCount =
            TrajectoryValidator::drawablePrefix(stabilized.cuePath, table, table.ballRadius);
        if (currentCount != stabilizedCount)
            return false;
        for (std::size_t i = 0; i < currentCount; ++i)
        {
            if (cv::norm(current.cuePath[i].end - stabilized.cuePath[i].end) > tolerance)
                return false;
        }
        return true;
    }

    cv::Rect strokeBounds(const TrajectorySegment& leg, float edge, const cv::Rect& clip)
    {
        const int x = cvFloor((std::min)(leg.start.x, leg.end.x) - edge);
        const int y = cvFloor((std::min)(leg.start.y, leg.end.y) - edge);
        const int right = cvCeil((std::max)(leg.start.x, leg.end.x) + edge) + 1;
        const int bottom = cvCeil((std::max)(leg.start.y, leg.end.y) + edge) + 1;
        return cv::Rect(x, y, right - x, bottom - y) & clip;
    }

    void rasterizeStroke(
        cv::Mat& mask, const cv::Rect& clip, const TrajectorySegment& leg,
        float radius, int opacity)
    {
        const float edge = radius + 0.5f;
        const cv::Rect area = strokeBounds(leg, edge, clip);
        const auto delta = leg.end - leg.start;
        const float lengthSquared = delta.dot(delta);
        if (area.empty() || lengthSquared <= 0.0f)
            return;

        for (int y = area.y; y < area.y + area.height; ++y)
        {
            // Find the horizontal range intersected by the capsule on this row.
            int left = area.x;
            int right = area.x + area.width;
            const float dy = y - leg.start.y;
            if (delta.y != 0.0f)
            {
                const float t0 = std::clamp((dy - edge) / delta.y, 0.0f, 1.0f);
                const float t1 = std::clamp((dy + edge) / delta.y, 0.0f, 1.0f);
                const float x0 = leg.start.x + t0 * delta.x;
                const float x1 = leg.start.x + t1 * delta.x;
                left = (std::max)(left, cvFloor((std::min)(x0, x1) - edge));
                right = (std::min)(right, cvCeil((std::max)(x0, x1) + edge) + 1);
            }

            auto* row = mask.ptr<uchar>(y - clip.y);
            for (int x = left; x < right; ++x)
            {
                const cv::Point2f offset(x - leg.start.x, dy);
                const float t = std::clamp(offset.dot(delta) / lengthSquared, 0.0f, 1.0f);
                const auto normal = offset - delta * t;
                const float distanceSquared = normal.dot(normal);
                if (distanceSquared >= edge * edge)
                    continue;

                const float coverage = (std::min)(1.0f, edge - std::sqrt(distanceSquared));
                auto& alpha = row[x - clip.x];
                // A retraced or overlapping line shares the same coverage mask.
                alpha = (std::max)(alpha, static_cast<uchar>(cvRound(opacity * coverage)));
            }
        }
    }

    // A disc (ring == 0) or a ring of the given half width around radius.
    struct Marker
    {
        cv::Point2f center;
        float radius = 0.0f;
        float ring = 0.0f;
        int opacity = 255;
    };

    cv::Rect markerBounds(const Marker& marker, float grow, const cv::Rect& clip)
    {
        const float edge = marker.radius + marker.ring + grow + 0.5f;
        const int x = cvFloor(marker.center.x - edge);
        const int y = cvFloor(marker.center.y - edge);
        const int right = cvCeil(marker.center.x + edge) + 1;
        const int bottom = cvCeil(marker.center.y + edge) + 1;
        return cv::Rect(x, y, right - x, bottom - y) & clip;
    }

    void rasterizeMarker(cv::Mat& mask, const cv::Rect& clip, const Marker& marker, float grow, int opacity)
    {
        const cv::Rect area = markerBounds(marker, grow, clip);
        for (int y = area.y; y < area.y + area.height; ++y)
        {
            auto* row = mask.ptr<uchar>(y - clip.y);
            for (int x = area.x; x < area.x + area.width; ++x)
            {
                const float distance = static_cast<float>(
                    cv::norm(cv::Point2f(static_cast<float>(x), static_cast<float>(y)) - marker.center));
                const float inside = marker.ring > 0.0f
                    ? marker.ring + grow - std::abs(distance - marker.radius)
                    : marker.radius + grow - distance;
                const float coverage = std::clamp(inside + 0.5f, 0.0f, 1.0f);
                if (coverage <= 0.0f)
                    continue;
                auto& alpha = row[x - clip.x];
                alpha = (std::max)(alpha, static_cast<uchar>(cvRound(opacity * coverage)));
            }
        }
    }

    void blendMask(cv::Mat& frame, const cv::Rect& clip, const cv::Mat& mask, const std::array<int, 3>& color)
    {
        for (int y = 0; y < clip.height; ++y)
        {
            auto* pixels = frame.ptr<cv::Vec3b>(clip.y + y) + clip.x;
            const auto* alpha = mask.ptr<uchar>(y);
            for (int x = 0; x < clip.width; ++x)
            {
                if (alpha[x] == 0)
                    continue;
                for (int channel = 0; channel < 3; ++channel)
                {
                    pixels[x][channel] = static_cast<uchar>(
                        (pixels[x][channel] * (255 - alpha[x]) + color[channel] * alpha[x] + 127) / 255);
                }
            }
        }
    }
}

double PipelineTimings::total() const
{
    double sum = 0.0;
    for (const double value : microseconds)
        sum += value;
    return sum;
}

const char* PipelineTimings::name(PipelineStage stage)
{
    static constexpr const char* names[] = {
        "table", "pockets", "shot_power", "track", "balls", "cue_refine",
        "motion", "aim", "prediction", "drawing"};
    static_assert(std::size(names) == static_cast<std::size_t>(PipelineStage::Count));
    return names[static_cast<std::size_t>(stage)];
}

namespace
{
    // Attribute the time since the previous mark to a stage.
    class StageClock
    {
    public:
        explicit StageClock(PipelineTimings& timings) : timings_(timings) {}

        void mark(PipelineStage stage)
        {
            const auto now = std::chrono::steady_clock::now();
            timings_[stage] += std::chrono::duration<double, std::micro>(now - last_).count();
            last_ = now;
        }

    private:
        PipelineTimings& timings_;
        std::chrono::steady_clock::time_point last_ = std::chrono::steady_clock::now();
    };
}

LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point captured,
    std::optional<std::chrono::microseconds> mediaTime)
{
    LiveAnalysisStats stats;
    StageClock clock(stats.timings);

    // While aiming, start the aim search on the last cue-ball measurement
    // before the table and balls are found: it is used only when this frame
    // measures the same table, cue center and radius, so it is the search a
    // serial detection would run. Any return stops it and waits for it. It
    // reads the frame, so it has returned before anything is drawn on it.
    std::optional<AimInput> speculativeInput;
    SpeculativeWork<DetectedAim> speculativeAim;
    if (parallelAim_ && lastAimInput_ && !movingCue_ && !frame.empty() && frame.type() == CV_8UC3)
    {
        speculativeInput = lastAimInput_;
        speculativeAim.start([&frame, input = *lastAimInput_](const std::atomic<bool>& stop)
            { return AimDetector{}.detect(frame, input.table, input.center, input.radius, &stop); });
    }

    // Whose turn the player bar shows, read before anything is drawn on the
    // frame and while the aim search runs. Only what is learned from a shot
    // depends on it; the aim and the drawn guide never do.
    if (mediaTime)
    {
        const auto reading = readTurnBadge(frame);
        stats.turn = reading.owner;
        stats.turnBox = reading.box;
        if (calibration_)
            calibration_->observeTurn(std::chrono::duration<double>(*mediaTime).count(), stats.turn);
    }

    if (!frame.empty() && frame.type() == CV_8UC3)
        stats.tableRect = detectTableRect(frame, lastTableRect_);
    clock.mark(PipelineStage::Table);
    lastTableRect_ = stats.tableRect;
    if (dialTable_ != stats.tableRect)
    {
        previewDial_ = {};
        dialTable_ = stats.tableRect;
        aimHold_.reset();
        placedBalls_.clear();
    }
    if (stats.tableRect.empty())
    {
        previous_.reset();
        motionTracker_.reset();
        motionTable_ = {};
        movingCue_.reset();
        restingCue_.reset();
        if (calibration_)
            calibration_->interrupt();
        // The detector can cache temporarily occluded mouths within a scene.
        pocketDetector_ = PocketDetector{};
        return stats;
    }

    const auto pockets = pocketDetector_.detect(frame, stats.tableRect);
    stats.pocketCount = pockets.size();
    clock.mark(PipelineStage::Pockets);
    if (pockets.size() != 6)
    {
        previewDial_ = {};
        // Menus, including the expanded spin picker, can look like felt.
        // Six pocket anchors are required for every usable measurement.
        movingCue_.reset();
        previous_.reset();
        // Felt without six pockets is not a table, so the next frame searches
        // the whole frame instead of only around it: on 2026-12-04 a 64 x 59
        // felt-colored icon held the local search for two minutes while the
        // real table was on screen. On a real table that briefly lost a pocket
        // the whole-frame search returns the same rectangle, a few ms later.
        lastTableRect_ = {};
        return stats;
    }
    // Log the raw control while the six pockets identify the layout, even
    // when the cue or guide disappears between charging and release.
    if (calibration_ && mediaTime)
        stats.shotPower = readShotPower(frame, stats.tableRect);
    clock.mark(PipelineStage::ShotPower);
    if (movingCue_ && mediaTime && *mediaTime > lastTrackTime_ &&
        *mediaTime - lastTrackTime_ <= std::chrono::milliseconds(50) &&
        *mediaTime - lastFullTime_ < std::chrono::milliseconds(250) &&
        motionTable_ == stats.tableRect)
    {
        const auto dt = std::chrono::duration<float>(*mediaTime - lastTrackTime_).count();
        const float maxTravel = 4.0f * stats.tableRect.height * dt + movingCue_->radius;
        auto cue = ballDetector_.trackCue(frame, stats.tableRect, *movingCue_, maxTravel);
        if (cue)
        {
            cue->radius = TableGeometry::drawnBallRadius(stats.tableRect);
            const auto table = tableGeometry_.build(stats.tableRect, pockets, cue->radius);
            cv::Point2f center;
            TrajectoryPrecision::refineCueCenter(frame, *cue, &center);
            center = TrajectoryPrecision::cueCenter(frame, center, cue->radius);
            const double seconds = std::chrono::duration<double>(*mediaTime).count();
            // Commit this observation only if it is still a moving-ball frame.
            // A stop, obscured ball, or layout change takes the full path below.
            auto tracker = motionTracker_;
            const auto motion = table.valid ? tracker.observeCue(center, seconds, table) : TimedCueMotion{};
            if (motion.moving && motion.velocity)
            {
                previewDial_ = {};
                struckHolds_ = true;
                restingCue_.reset();
                aimHold_.reset();
                placedBalls_.clear();
                motionTracker_ = std::move(tracker);
                movingCue_ = cue;
                lastTrackTime_ = *mediaTime;
                stats.motion = motion;
                stats.measuredCue = center;
                stats.cueRadius = cue->radius;
                stats.cueFound = stats.localCueTrack = stats.geometryValid = true;
                if (calibration_)
                    calibration_->observe(seconds, stats.tableRect, table, *cue, center, {},
                        {}, std::nullopt, motion, frame);
                clock.mark(PipelineStage::Track);
                return stats;
            }
        }
        clock.mark(PipelineStage::Track);
    }
    movingCue_.reset();
    if (mediaTime)
        lastFullTime_ = *mediaTime;
    if (speculativeInput && speculativeInput->table != stats.tableRect)
    {
        speculativeAim.requestStop();
        speculativeInput.reset();
    }
    lastAimInput_.reset();
    auto balls = ballDetector_.detect(frame, stats.tableRect);
    // The black hole of a corner pocket can be found as a dark ball: before
    // 471 of 492 owner strokes of MatchLogs قيم-0001..0037 one stood inside a
    // pocket's circle, mostly 20 px from the centers of the top-right (410)
    // and bottom-left (350) pockets, at (864,658) and (214,1974). A drawn
    // struck ball met it in the jaws and stopped short: of 55 balls that went
    // in where the line showed no pocket, 28 ended on such a ball. A ball
    // whose center lies inside a pocket's circle has dropped.
    std::erase_if(balls, [&](const DetectedBall& ball)
    {
        return std::any_of(pockets.begin(), pockets.end(), [&](const DetectedPocket& pocket)
            { return cv::norm(ball.center - pocket.center) < pocket.radius; });
    });
    stats.ballCount = balls.size();
    clock.mark(PipelineStage::Balls);
    auto cue = std::find_if(balls.begin(), balls.end(),
        [](const DetectedBall& ball) { return ball.isCueBall; });
    const float drawnRadius = TableGeometry::drawnBallRadius(stats.tableRect);
    DetectedBall refinedFound{};
    cv::Point2f foundMotion{};
    cv::Point2f foundOutline{};
    float foundWhite = 0.0f;
    if (cue != balls.end() && cue->radius > 0.0f)
    {
        refinedFound = *cue;
        TrajectoryPrecision::refineCueCenter(frame, refinedFound, mediaTime ? &foundMotion : nullptr);
        foundWhite = BallDetector::whiteShare(frame, refinedFound.center, drawnRadius);
        // The holding rules below read the brightness center; the line and
        // the motion start from the center of the ball's outline.
        foundOutline = TrajectoryPrecision::cueCenter(frame, refinedFound.center, drawnRadius);
        if (mediaTime)
            foundMotion = foundOutline;
    }

    // Aimed into a near cushion, the game draws its ghost ball over the cue
    // ball: a white ring with dark edges that covers part of it and shades
    // the rest. The ball was then not found, or a striped ball as white as
    // the covered cue ball (0.76 against 0.73-0.77) was taken for it, and the
    // guide vanished for the last 3.4 and 5.8 s before the stroke (MatchLogs
    // قيم-0013 #53, قيم-0014 #47). A ball does not move while it is aimed, so
    // it stays where it was last seen clear and at rest while that spot is
    // still white (0.59 with the stick's tip on it at the stroke) and no clear
    // cue ball is found. Whiteness is read around the refined center: a
    // circle fit that took in the shadow below a clear ball sits 3-4 px low
    // and reads 0.80-0.89 there (قيم-0013 718.4-719.9 s). The guide is drawn
    // from the held ball; motion is measured as before from the ball found
    // at its spot, even under the ring: at the stroke the tip moves it a few
    // pixels before it leaves, and that sample starts the motion on the next
    // frame (قيم-0013 at 42.07 and 117.16 s).
    constexpr float clearCue = 0.9f, stillWhite = 0.5f;
    std::optional<RestingCue> resting;
    // No other ball fits within 1.5 radii of the cue ball.
    bool foundAtSpot = false;
    if (restingCue_)
    {
        const auto& held = *restingCue_;
        const cv::Point tableShift = stats.tableRect.tl() - held.table.tl();
        if (cv::norm(tableShift) > drawnRadius || std::abs(stats.tableRect.width - held.table.width) > drawnRadius ||
            std::abs(stats.tableRect.height - held.table.height) > drawnRadius)
            restingCue_.reset();
        else
        {
            foundAtSpot = cue != balls.end() && cv::norm(cue->center - held.found.center) <= 1.5f * drawnRadius;
            if ((cue == balls.end() || foundWhite < clearCue) &&
                BallDetector::whiteShare(frame, held.refined.center, drawnRadius) >= stillWhite)
                resting = held;
        }
    }
    stats.cueHeld = resting.has_value();
    if (resting)
    {
        // Whatever was taken for the cue ball is an object ball, and nothing
        // found within 1.5 radii of the cue ball is a ball: the ghost ball's
        // ring.
        for (auto& ball : balls)
            ball.isCueBall = false;
        std::erase_if(balls, [&](const DetectedBall& ball)
            { return cv::norm(ball.center - resting->found.center) < 1.5f * drawnRadius; });
        balls.push_back(resting->found);
        cue = std::prev(balls.end());
    }
    if (cue == balls.end() || cue->radius <= 0.0f)
    {
        previous_.reset();
        return stats;
    }

    stats.cueFound = true;
    const auto found = *cue;
    const auto detectedCenter = cue->center;
    *cue = resting ? resting->refined : refinedFound;
    const cv::Point2f motionCenter = resting ? resting->motionCenter : foundMotion;
    // What the motion tracker and the shot files see: the ball found at its
    // spot, as before; a held ball seen nowhere gives no motion sample.
    const bool sampled = !resting || foundAtSpot;
    const cv::Point2f sampleCenter = sampled ? foundMotion : motionCenter;
    // Filtering guide rings below can move or erase vector entries. Preserve
    // the exact cue-ball sample used to build this frame's table and motion.
    const auto refinedCue = *cue;
    // The circle fit sets the scale for finding the aim around the ball.
    // Motion limits, pocket gaps and the shot files use the radius the balls
    // are drawn at, which the fit misses by up to 15% from frame to frame.
    auto measuredCue = refinedCue;
    measuredCue.radius = TableGeometry::drawnBallRadius(stats.tableRect);
    const auto table = tableGeometry_.build(stats.tableRect, pockets, measuredCue.radius);
    stats.geometryValid = table.valid;
    stats.gameSteps = table.valid && table.gameLines.width > 0.0f;
    clock.mark(PipelineStage::CueRefine);
    if (!table.valid)
    {
        previous_.reset();
        return stats;
    }
    const auto collect = [&](const DetectedAim& aim, std::optional<float> power)
    {
        if (calibration_ && mediaTime)
            calibration_->observe(std::chrono::duration<double>(*mediaTime).count(),
                stats.tableRect, table, measuredCue, sampleCenter, balls, aim, power, stats.motion, frame);
    };

    if (mediaTime)
    {
        const cv::Point2f tableOffset(
            static_cast<float>(stats.tableRect.x - motionTable_.x),
            static_cast<float>(stats.tableRect.y - motionTable_.y));
        if (motionTable_.empty() || cv::norm(tableOffset) > measuredCue.radius ||
            std::abs(stats.tableRect.width - motionTable_.width) > measuredCue.radius ||
            std::abs(stats.tableRect.height - motionTable_.height) > measuredCue.radius)
            motionTracker_.reset();
        motionTable_ = stats.tableRect;
        const double seconds = std::chrono::duration<double>(*mediaTime).count();
        stats.measuredCue = sampleCenter;
        stats.cueRadius = measuredCue.radius;
        if (sampled)
            stats.motion = motionTracker_.observeCue(sampleCenter, seconds, table);
        if (stats.motion.moving)
        {
            restingCue_.reset();
            steadyAim_.reset();
            aimHold_.reset();
            placedBalls_.clear();
            previewDial_ = {};
            struckHolds_ = true;    // the next stroke's line is judged anew
            if (stats.motion.velocity)
            {
                lastTrackTime_ = *mediaTime;
                movingCue_ = measuredCue;
            }
            collect({}, std::nullopt);
            previous_.reset();
            clock.mark(PipelineStage::Motion);
            return stats;
        }
        clock.mark(PipelineStage::Motion);
    }
    if (!resting && foundWhite >= clearCue)
        restingCue_ = RestingCue{stats.tableRect, found, refinedCue, mediaTime ? motionCenter : foundOutline,
            foundOutline};

    const AimInput aimInput{stats.tableRect, detectedCenter, refinedCue.radius};
    lastAimInput_ = aimInput;
    DetectedAim aim;
    if (speculativeInput && *speculativeInput == aimInput)
    {
        aim = speculativeAim.take();
        stats.aimReused = true;
    }
    else
    {
        // The unused search stops at its next check, usually before this
        // search ends; it must have returned before the guide is drawn.
        speculativeAim.requestStop();
        aim = aimDetector_.detect(frame, stats.tableRect, detectedCenter, refinedCue.radius);
        speculativeAim.cancel();
    }
    stats.aimValid = aim.valid;
    stats.aimConfidence = aim.confidence;
    stats.aim = aim;
    clock.mark(PipelineStage::Aim);
    const auto sampleTime = mediaTime
        ? Clock::time_point(std::chrono::duration_cast<Clock::duration>(*mediaTime)) : captured;
    // Once the power is let go the game hides its guide and stick for 0.1-
    // 0.37 s before the ball moves (MatchLogs قيم-0037; the line went for part
    // of that time on 31 of 38 owner strokes of قيم-0016). The aim is fixed by then,
    // so the last steady aim is drawn until the ball leaves its spot, for at
    // most half a second, with the power then read: the bar goes on the same
    // frame. An aim read in another direction, the player turning the stick,
    // is drawn as read. The shot log keeps the aim and power as read. The
    // spot is the refined center: the found one moved 3.2 px when the ring
    // left a ball aimed at a near rail (قيم-0008 at 1192.15 s), the refined
    // one under 0.01 px.
    const DetectedAim detectedAim = aim;
    const bool steady = aim.valid &&
        (aim.stick.valid || cv::norm(aim.end - aim.start) >= 15.0f * refinedCue.radius);
    if (steady)
        steadyAim_ = SteadyAim{stats.tableRect, refinedCue.center, aim, sampleTime, stats.shotPower};
    else if (steadyAim_ && steadyAim_->table == stats.tableRect &&
        cv::norm(refinedCue.center - steadyAim_->center) <= 0.15f * measuredCue.radius &&
        sampleTime >= steadyAim_->time && sampleTime - steadyAim_->time <= std::chrono::milliseconds(500) &&
        (!aim.valid || std::abs(TrajectoryValidator::signedDirectionError(
            steadyAim_->aim.direction, aim.direction)) <= 2.0))
    {
        aim = steadyAim_->aim;
        stats.aimHeld = true;
    }
    if (!aim.valid)
    {
        collect({}, stats.shotPower);
        previous_.reset();
        clock.mark(PipelineStage::Motion);
        return stats;
    }

    // The stick's tip and its crossing of the rail can be read as balls, and
    // so can the cue ball's edge where the guide leaves it (قيم-0040, 114.98 s).
    std::erase_if(balls, [&](const DetectedBall& ball)
    {
        return isRailGuideRing(frame, table.bounds, aim, ball) || (!ball.isCueBall &&
            (AimDetector::isStickArtifact(frame, aim.stick, aim.start, ball.center, refinedCue.radius,
                table.bounds) ||
             AimDetector::isCueEdgeArtifact(frame, aim.start, ball.center, refinedCue.radius)));
    });
    clock.mark(PipelineStage::Aim);
    if (!calibration_ || !mediaTime)
        stats.shotPower = readShotPower(frame, stats.tableRect);
    clock.mark(PipelineStage::ShotPower);
    if (steady)
        steadyAim_->power = stats.shotPower;
    const auto power = stats.aimHeld ? steadyAim_->power : stats.shotPower;
    collect(detectedAim.valid ? detectedAim : DetectedAim{}, stats.shotPower);
    auto profile = calibration_ ? calibration_->profile() : nullptr;
    std::optional<TableModel> adjustedTable;
    if (profile && profile->matches(stats.tableRect, measuredCue.radius))
        adjustedTable = tableGeometry_.build(stats.tableRect, pockets, measuredCue.radius, profile.get());
    if (!adjustedTable || !adjustedTable->valid)
        profile.reset();
    const auto& predictionTable = profile ? *adjustedTable : table;
    const double seconds = std::chrono::duration<double>(sampleTime.time_since_epoch()).count();
    float sideSpin = 0.0f, verticalSpin = 0.0f;
    if (calibration_ && mediaTime)
    {
        sideSpin = calibration_->previewSideSpin(seconds);
        verticalSpin = calibration_->previewVerticalSpin(seconds);
    }
    else
    {
        previewDial_.observe(readTableSpinIndicator(frame, stats.tableRect, seconds));
        if (auto dial = previewDial_.latest(seconds))
        {
            sideSpin = dial->tip.x;
            verticalSpin = dial->tip.y;
        }
    }
    stats.previewSideSpin = sideSpin;
    stats.previewVerticalSpin = verticalSpin;
    // The engine starts the cue ball from the center of its outline, and takes
    // the aim and every ball's center where the game draws them.
    auto engineCue = refinedCue;
    engineCue.center = resting ? resting->outline : foundOutline;
    readPrecisely(frame, detectedAim, aim, balls, engineCue, table, sampleTime, power.has_value());
    auto prediction = predictCue(stats.tableRect, predictionTable, balls, engineCue, aim,
        power, sampleTime, profile.get(), sideSpin, verticalSpin);
    if (calibration_ && mediaTime)
        calibration_->notePrediction(seconds, prediction);
    // The charges compared on this aim and spin; a stroke that meets no ball
    // has nothing to put in a pocket.
    if (prediction.valid && !prediction.objectPath.empty())
        stats.powerAdvice = powerAdvisor_.advise(predictionTable, balls, aim, power, profile, sideSpin, learned_,
            verticalSpin);
    clock.mark(PipelineStage::Prediction);
    // On recorded games a guide of 15 radii or more is read to 0.1 degree at
    // the 90th percentile, like the stick; shorter guides alone drift more.
    stats.aimSteady = aim.stick.valid || cv::norm(aim.end - aim.start) >= 15.0f * refinedCue.radius ||
        (aim.error > 0.0f && aim.error <= 0.1f);
    // Once faint, the struck ball's line turns full only when it clearly holds.
    struckHolds_ = !stats.powerAdvice.valid || stats.powerAdvice.steady >= (struckHolds_ ? PowerAdvisor::holds : PowerAdvisor::holdsAgain);
    stats.struckHolds = struckHolds_;
    stats.predictionValid = drawPrediction(frame, stats.tableRect, predictionTable, prediction, stats.aimSteady,
        struckHolds_);
    if (stats.predictionValid && stats.powerAdvice.valid)
        drawPowerAdvice(frame, stats.tableRect, predictionTable, stats.powerAdvice);
    clock.mark(PipelineStage::Drawing);
    stats.prediction = std::move(prediction);
    return stats;
}

TrajectoryPipeline::PlacedBall TrajectoryPipeline::placeBall(const cv::Mat& frame, cv::Point2f found, float radius, bool cueBall,
    Clock::time_point time, std::span<const PreciseAim::CoveredArc> covered, int& readsLeft)
{
    // The detector finds a resting ball at whole or half pixels, up to two
    // pixels apart from frame to frame. Once balls have moved all are read anew.
    auto known = std::find_if(placedBalls_.begin(), placedBalls_.end(), [&](const PlacedBall& ball)
        { return ball.cueBall == cueBall && cv::norm(ball.found - found) <= 0.15f * radius; });
    const bool isNew = known == placedBalls_.end();
    if (isNew)
    {
        placedBalls_.push_back({found, std::nullopt, time, time, cueBall});
        known = std::prev(placedBalls_.end());
    }
    known->seen = time;
    const auto again = known->center ? std::chrono::milliseconds(1000) : std::chrono::milliseconds(400);
    if ((isNew || time - known->read >= again) && readsLeft > 0)
    {
        --readsLeft;
        known->read = time;
        known->tried = true;
        // What is drawn over the rim now may not have been before: an earlier
        // center is kept when this frame shows none.
        if (const auto center = PreciseAim::ballCenter(frame, found, radius, cueBall, covered))
        {
            const bool same = known->center && cv::norm(*known->center - *center) <= 0.02f * radius;
            known->reads = same ? (std::min)(known->reads + 1, 8) : 1;
            known->center = same ? *known->center + (*center - *known->center) / static_cast<float>(known->reads) : *center;
        }
    }
    else if (isNew)
        known->read = time - again;
    return *known;
}

void TrajectoryPipeline::readPrecisely(const cv::Mat& frame, const DetectedAim& detected, DetectedAim& aim,
    std::vector<DetectedBall>& balls, DetectedBall& cue, const TableModel& table, Clock::time_point time, bool charged)
{
    const auto placeCue = [&]
    {
        for (auto& ball : balls)
            if (ball.isCueBall)
                ball.center = cue.center;
    };
    placeCue();
    if (frame.type() != CV_8UC3)
        return;
    const float radius = table.ballRadius;
    std::erase_if(placedBalls_, [&](const PlacedBall& ball)
        { return time < ball.seen || time - ball.seen > std::chrono::milliseconds(1500); });
    int readsLeft = 3;
    const DetectedAim& hint = detected.valid ? detected : aim;
    const PreciseAim::CoveredArc guide{std::atan2(hint.direction.y, hint.direction.x), 0.3f};
    cue.center = placeBall(frame, cue.center, radius, true, time, {&guide, 1}, readsLeft).center.value_or(cue.center);
    placeCue();

    auto reading = aimHold_.unlooked(cue.center, hint.direction, radius, time, charged);
    if (!reading)
        reading = aimHold_.take(PreciseAim::read(frame, cue.center, radius, hint.direction), cue.center, aim.direction,
            radius, time, charged);
    const auto ring = reading ? reading->ring : std::nullopt;

    const float length = static_cast<float>(cv::norm(aim.end - aim.start));
    if (reading)
    {
        aim.direction = reading->direction;
        aim.angle = static_cast<float>(std::atan2(aim.direction.y, aim.direction.x) * 180.0 / CV_PI);
        aim.error = reading->error;
    }
    aim.start = cue.center;
    aim.end = aim.start + aim.direction * length;

    // Felt beside the ring, between the stick and a ball, or the stick on the
    // cushion, is found as a ball with no rim of its own (قيم-0048 #15,
    // قيم-0049 #6, and eight strokes of قيم-0004..0020). What may be such is
    // looked at first, and taken away only once no rim was found.
    std::vector<std::uint8_t> stands(balls.size(), true), rimless(balls.size());
    const auto suspect = [&](const DetectedBall& ball)
    {
        float toPocket = (std::numeric_limits<float>::max)();
        for (const auto& pocket : table.pockets)
            toPocket = (std::min)(toPocket, static_cast<float>(cv::norm(ball.center - pocket.center)));
        return !ball.isCueBall && (PreciseAim::isArtifactInRail(ball.center, table.bounds, toPocket, radius) ||
            (ring && PreciseAim::isArtifactBeside(ball.center, ball.confidence, *ring, radius)) ||
            std::any_of(balls.begin(), balls.end(), [&](const DetectedBall& other)
                { return &other != &ball && !other.isCueBall && stands[&other - balls.data()] &&
                    PreciseAim::isArtifactBeside(ball.center, ball.confidence, other.center, radius); }));
    };
    std::vector<std::size_t> order;
    for (const bool first : {true, false})
        for (std::size_t i = 0; i < balls.size(); ++i)
            if (!balls[i].isCueBall && suspect(balls[i]) == first)
                order.push_back(i);
    for (const std::size_t i : order)
    {
        // The ghost ball's ring touches the ball aimed at, and that ball's own
        // guide leaves it on the far side.
        std::array<PreciseAim::CoveredArc, 2> covered;
        std::size_t arcs = 0;
        auto& ball = balls[i];
        const cv::Point2f found = ball.center;
        if (ring && cv::norm(*ring - found) < 3.0f * radius)
        {
            const cv::Point2f toRing = *ring - found;
            const float angle = std::atan2(toRing.y, toRing.x);
            covered = {{{angle, 0.75f}, {angle + static_cast<float>(CV_PI), 0.5f}}};
            arcs = 2;
        }
        const auto place = placeBall(frame, found, radius, false, time, {covered.data(), arcs}, readsLeft);
        // The ring's own dark edge is no ball's rim.
        stands[i] = place.center && !(ring && cv::norm(*ring - *place.center) < radius);
        rimless[i] = place.tried && !stands[i];
        if (stands[i])
            ball.center = *place.center;
    }
    std::vector<std::uint8_t> artifact(balls.size());
    for (const std::size_t i : order)
        artifact[i] = rimless[i] && suspect(balls[i]);
    std::size_t kept = 0;
    for (std::size_t i = 0; i < balls.size(); ++i)
        if (!artifact[i])
            balls[kept++] = balls[i];
    balls.resize(kept);
}

PhysicsResult TrajectoryPipeline::predictCue(
    const cv::Rect& tableRect,
    const TableModel& table,
    const std::vector<DetectedBall>& balls,
    const DetectedBall& cue,
    const DetectedAim& aim,
    std::optional<float> power,
    Clock::time_point captured,
    const LivePhysicsProfile* profile, float sideSpin, float verticalSpin)
{
    auto current = physicsEngine_.predict(table, balls, aim, power, PredictionScope::CueAndObject, profile, sideSpin,
        learned_, verticalSpin);
    const auto prior = previous_;
    previous_.reset();
    if (!current.valid || hasBallOrPocketContact(current))
        return current;

    previous_ = Sample{tableRect, cue.center, aim.direction, power, sideSpin, verticalSpin, captured};
    // Cap the change to half a pixel at the recording scale. Real aim changes,
    // missed frames, and configuration changes use their current result immediately.
    const float tolerance = 0.5f * tableShortSide(tableRect) / 307.0f;
    if (!prior || prior->tableRect != tableRect || prior->power != power || prior->sideSpin != sideSpin ||
        prior->verticalSpin != verticalSpin ||
        captured <= prior->time || captured - prior->time > std::chrono::milliseconds(100) ||
        cv::norm(cue.center - prior->center) > tolerance)
        return current;

    // A stick-steadied aim moves under 0.02 degrees per frame at the 90th
    // percentile on recorded games, so averaging it only adds lag. So does
    // averaging one read to a fraction of a pixel.
    if (aim.stick.valid || (aim.error > 0.0f && aim.error <= 0.1f))
        return current;

    // This is the rounded 95th percentile of adjacent static-guide changes on
    // fit clips. Use just the previous raw sample so small changes cannot accumulate.
    constexpr double staticChangeDegrees = 0.115;
    const auto change = std::abs(TrajectoryValidator::signedDirectionError(
        prior->direction, aim.direction));
    if (change == 0.0 || change > staticChangeDegrees)
        return current;

    DetectedAim stabilizedAim = aim;
    stabilizedAim.direction = aim.direction + prior->direction;
    auto stabilized = physicsEngine_.predict(
        table, balls, stabilizedAim, power, PredictionScope::CueAndObject, profile, sideSpin, learned_,
        verticalSpin);
    if (stabilized.valid && !hasBallOrPocketContact(stabilized) &&
        sameVisibleRoute(current, stabilized, table, tolerance))
        return stabilized;
    return current;
}

bool TrajectoryPipeline::drawPrediction(
    cv::Mat& frame,
    const cv::Rect& tableRect,
    const TableModel& table,
    const PhysicsResult& prediction,
    bool steadyAim,
    bool struckHolds)
{
    if (!prediction.valid)
        return false;

    const bool targetDrawn = drawPath(frame, tableRect, table, prediction.objectPath, true, steadyAim && struckHolds);
    const bool cueDrawn = drawPath(frame, tableRect, table, prediction.cuePath, false, steadyAim);
    // Mark the pocket a drawn path ends in: green when the target goes in,
    // red when the cue ball would follow it (a scratch).
    constexpr std::array<int, 3> greenBgr{90, 225, 70};
    constexpr std::array<int, 3> redBgr{60, 50, 240};
    const DetectedPocket* targetPocket = targetDrawn
        ? drawPocketRing(frame, tableRect, table, prediction.objectPath, greenBgr, 0) : nullptr;
    if (cueDrawn)
        // Outside the green ring when both balls end in the same pocket.
        drawPocketRing(frame, tableRect, table, prediction.cuePath, redBgr, targetPocket);
    return targetDrawn || cueDrawn;
}

void TrajectoryPipeline::drawPowerAdvice(
    cv::Mat& frame,
    const cv::Rect& tableRect,
    const TableModel& table,
    const PowerAdvice& advice)
{
    using Color = std::array<int, 3>;
    constexpr Color greenBgr{90, 225, 70};
    constexpr Color amberBgr{40, 200, 255};
    constexpr Color redBgr{60, 50, 240};
    constexpr Color whiteBgr{240, 246, 248};
    constexpr Color outlineBgr{18, 22, 16};
    const cv::Rect frameBounds(0, 0, frame.cols, frame.rows);
    const float width = std::clamp(tableShortSide(tableRect) / 150.0f, 2.0f, 6.0f);
    const float halo = (std::max)(1.0f, 0.45f * width);
    const float ballRadius = table.ballRadius > 0.0f ? table.ballRadius : 20.0f;

    // Lines and dots of one color, outlined like the drawn paths.
    const auto paint = [&](const std::vector<std::pair<TrajectorySegment, float>>& lines,
        const std::vector<Marker>& dots, const Color& color)
    {
        cv::Rect clip;
        for (const auto& [line, radius] : lines)
            clip |= strokeBounds(line, radius + halo + 0.5f, frameBounds);
        for (const auto& dot : dots)
            clip |= markerBounds(dot, halo, frameBounds);
        if (clip.empty())
            return;
        haloMask_.create(clip.height, clip.width, CV_8UC1);
        haloMask_.setTo(cv::Scalar(0));
        opacityMask_.create(clip.height, clip.width, CV_8UC1);
        opacityMask_.setTo(cv::Scalar(0));
        for (const auto& [line, radius] : lines)
        {
            rasterizeStroke(haloMask_, clip, line, radius + halo, 160);
            rasterizeStroke(opacityMask_, clip, line, radius, 240);
        }
        for (const auto& dot : dots)
        {
            rasterizeMarker(haloMask_, clip, dot, halo, 160);
            rasterizeMarker(opacityMask_, clip, dot, 0.0f, dot.opacity);
        }
        blendMask(frame, clip, haloMask_, outlineBgr);
        blendMask(frame, clip, opacityMask_, color);
    };
    const auto line = [](cv::Point2f a, cv::Point2f b) { return TrajectorySegment{a, b, CollisionType::None, {}}; };

    // The pocket's mouth: the room the ball's center has between the jaws,
    // and where it crosses at the charge now held - green with room to
    // spare, amber when in but not confident, red outside.
    if (advice.pocket >= 0 && advice.pocket < static_cast<int>(table.pockets.size()))
    {
        const auto& pocket = table.pockets[advice.pocket];
        cv::Point2f across = advice.current.across;
        if (cv::norm(across) < 0.5 && advice.best)
            for (const auto& sample : advice.samples)
                if (sample.power == *advice.best)
                    across = sample.entry.across;
        if (cv::norm(across) >= 0.5)
        {
            const cv::Point2f in(across.y, -across.x);
            const cv::Point2f a = pocket.center - across * pocket.radius, b = pocket.center + across * pocket.radius;
            const float tick = 0.45f * ballRadius;
            paint({{line(a, b), 0.3f * width}, {line(a - in * tick, a + in * tick), 0.45f * width},
                {line(b - in * tick, b + in * tick), 0.45f * width}}, {}, whiteBgr);
            if (advice.current.pocket == advice.pocket)
            {
                const Color& color = confidentEntry(advice.current, ballRadius) ? greenBgr
                    : advice.current.entered ? amberBgr : redBgr;
                paint({}, {Marker{advice.current.mouth, 0.32f * ballRadius, 0.0f, 255}}, color);
            }
        }
    }

    // Beside the charge bar: the range that keeps the room, and the best
    // charge across the bar.
    const auto bar = powerBar(tableRect);
    if (bar.valid && advice.best)
    {
        const float x = bar.centerX + 11.0f * bar.scaleX;
        paint({{line({x, bar.y(advice.low)}, {x, bar.y(advice.high)}), 2.0f * bar.scaleX}}, {},
            advice.lowConfidence ? amberBgr : greenBgr);
        const float y = bar.y(*advice.best);
        paint({{line({bar.centerX - 9.0f * bar.scaleX, y}, {bar.centerX + 15.0f * bar.scaleX, y}),
            0.9f * bar.scaleY}}, {}, whiteBgr);
    }

    // The label under the bar, below the table's frame.
    const wchar_t* text = advice.adjustAim ? adjustAimLabel : advice.lowConfidence ? lowConfidenceLabel : nullptr;
    if (text && bar.valid)
    {
        const int height = (std::max)(12, cvRound(1.1f * ballRadius));
        auto& mask = labels_[{text, height}];
        if (mask.empty())
            mask = renderTextMask(text, height);
        if (!mask.empty())
        {
            const int pad = (std::max)(2, height / 6);
            const float below = (std::max)(bar.y(1.0f) + 1.5f * ballRadius,
                static_cast<float>(tableRect.y + tableRect.height) + 3.0f * ballRadius);
            const cv::Point at(cvRound((std::max)(2.0f * pad, bar.centerX - 0.5f * mask.cols)), cvRound(below));
            const cv::Rect box = cv::Rect(at.x - pad, at.y - pad, mask.cols + 2 * pad, mask.rows + 2 * pad) & frameBounds;
            if (!box.empty())
            {
                cv::Mat shade(box.size(), CV_8UC1, cv::Scalar(170));
                blendMask(frame, box, shade, outlineBgr);
            }
            const cv::Rect place = cv::Rect(at, mask.size()) & frameBounds;
            if (!place.empty())
            {
                const cv::Mat ink = mask(cv::Rect(place.tl() - at, place.size()));
                blendMask(frame, place, ink, advice.adjustAim ? redBgr : amberBgr);
            }
        }
    }
}

const DetectedPocket* TrajectoryPipeline::drawPocketRing(
    cv::Mat& frame,
    const cv::Rect& tableRect,
    const TableModel& table,
    std::span<const TrajectorySegment> path,
    const std::array<int, 3>& color,
    const DetectedPocket* inside)
{
    const auto drawable = TrajectoryValidator::drawablePrefix(path, table, table.ballRadius);
    if (drawable == 0 || path[drawable - 1].endType != CollisionType::Pocket)
        return nullptr;
    const auto end = path[drawable - 1].end;
    const DetectedPocket* pocket = nullptr;
    for (const auto& candidate : table.pockets)
    {
        if (!pocket || cv::norm(candidate.center - end) < cv::norm(pocket->center - end))
            pocket = &candidate;
    }
    if (!pocket || cv::norm(pocket->center - end) > pocket->radius + 2.0f * table.ballRadius)
        return nullptr;

    const float width = std::clamp(tableShortSide(tableRect) / 150.0f, 2.0f, 6.0f);
    const float offset = pocket == inside ? 2.3f * width : 0.6f * width;
    const Marker ring{pocket->center, pocket->radius + offset, 0.6f * width, 255};
    const float halo = (std::max)(1.0f, 0.45f * width);
    const cv::Rect clip = markerBounds(ring, halo, cv::Rect(0, 0, frame.cols, frame.rows));
    if (clip.empty())
        return nullptr;
    haloMask_.create(clip.height, clip.width, CV_8UC1);
    haloMask_.setTo(cv::Scalar(0));
    opacityMask_.create(clip.height, clip.width, CV_8UC1);
    opacityMask_.setTo(cv::Scalar(0));
    rasterizeMarker(haloMask_, clip, ring, halo, 150);
    rasterizeMarker(opacityMask_, clip, ring, 0.0f, 235);
    blendMask(frame, clip, haloMask_, {18, 22, 16});
    blendMask(frame, clip, opacityMask_, color);
    return pocket;
}

bool TrajectoryPipeline::drawPath(
    cv::Mat& frame,
    const cv::Rect& tableRect,
    const TableModel& table,
    std::span<const TrajectorySegment> path,
    bool target,
    bool steadyAim)
{
    const auto drawable =
        TrajectoryValidator::drawablePrefix(path, table, table.ballRadius);
    const auto legs = path.first(drawable);
    // About 3.6 px on the recorded 548 px wide table: thick enough to read
    // next to the game's own guide, thin enough to keep the pockets visible.
    const float width = std::clamp(tableShortSide(tableRect) / 150.0f, 2.0f, 6.0f);
    const float radius = 0.5f * width;
    // A dark outline keeps both colors readable on felt, rails and balls.
    const float halo = (std::max)(1.0f, 0.45f * width);
    constexpr int haloPercent = 55;

    // Later legs fade: each rebound adds uncertainty to where the ball goes.
    constexpr std::array<int, 4> cueOpacity{235, 190, 150, 120};
    constexpr std::array<int, 4> targetOpacity{255, 225, 195, 165};
    const auto& opacity = target ? targetOpacity : cueOpacity;
    std::vector<std::pair<const TrajectorySegment*, int>> strokes;
    std::vector<Marker> markers;
    std::size_t legIndex = 0;
    for (const auto& leg : legs)
    {
        // An unsteady aim, and a struck ball the smallest slip would turn
        // (PowerAdvice::steady), draw at 60%, so the player can tell at a
        // glance that the line is less sure.
        const int full = opacity[(std::min)(legIndex, opacity.size() - 1)];
        const int alpha = steadyAim ? full : full * 3 / 5;
        strokes.emplace_back(&leg, alpha);
        if (leg.endType == CollisionType::Cushion)
            markers.push_back({leg.end, 1.1f * width, 0.0f, alpha});
        else if (!target && leg.endType == CollisionType::Ball)
            // Where the cue ball sits when it meets the target.
            markers.push_back({leg.end, table.ballRadius, 0.35f * width, alpha});
        // Keep the white continuation readable even when the cue reaches
        // the target after several cushions.
        legIndex = !target && leg.endType == CollisionType::Ball ? 0 : legIndex + 1;
    }

    const cv::Rect frameBounds(0, 0, frame.cols, frame.rows);
    cv::Rect clip;
    for (const auto& [leg, alpha] : strokes)
        clip |= strokeBounds(*leg, radius + halo + 0.5f, frameBounds);
    for (const auto& marker : markers)
        clip |= markerBounds(marker, halo, frameBounds);
    if (clip.empty())
        return false;

    haloMask_.create(clip.height, clip.width, CV_8UC1);
    haloMask_.setTo(cv::Scalar(0));
    opacityMask_.create(clip.height, clip.width, CV_8UC1);
    opacityMask_.setTo(cv::Scalar(0));
    for (const auto& [leg, alpha] : strokes)
    {
        rasterizeStroke(haloMask_, clip, *leg, radius + halo, alpha * haloPercent / 100);
        rasterizeStroke(opacityMask_, clip, *leg, radius, alpha);
    }
    for (const auto& marker : markers)
    {
        rasterizeMarker(haloMask_, clip, marker, halo, marker.opacity * haloPercent / 100);
        rasterizeMarker(opacityMask_, clip, marker, 0.0f, marker.opacity);
    }

    // The cue ball path is white like the ball; the target path is amber so
    // it never reads as the game's own white guide.
    constexpr std::array<int, 3> whiteBgr{240, 246, 248};
    constexpr std::array<int, 3> amberBgr{40, 200, 255};
    constexpr std::array<int, 3> outlineBgr{18, 22, 16};
    blendMask(frame, clip, haloMask_, outlineBgr);
    blendMask(frame, clip, opacityMask_, target ? amberBgr : whiteBgr);
    return true;
}
