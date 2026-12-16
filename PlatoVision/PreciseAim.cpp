#include "PreciseAim.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <vector>

namespace
{
    constexpr double PI = CV_PI;
    constexpr double DRAWN = 20.4;              // the radius all distances below were measured at
    constexpr double NOT_READ = std::numeric_limits<double>::quiet_NaN();

    // What the rim's darkest circle sits off the center the game uses: against
    // the aim lines of 220 strokes for the cue ball, and against the ring that
    // touches them (always 38.96 px apart) for 47 object balls.
    const cv::Point2d CUE_RIM(0.0, -0.163), OBJECT_RIM(0.197, 0.0);
    // The stick's two edges are shaded differently: its axis reads this much
    // clockwise of the shot (120 strokes, 0.004 standard error).
    constexpr double STICK_TURN = 0.027;
    // Expected errors in degrees, for lengths in pixels.
    constexpr double RING_ERROR = 11.5, GUIDE_ERROR = 24.0, STICK_FLOOR = 0.025, STICK_ERROR = 9.0;
    constexpr double DISAGREE = 3.5;
    // Two frames of one aim give the same ring and guide to this, degrees:
    // 17517 pairs of neighbouring frames of 367 recorded strokes were within
    // 0.005 of each other, or 0.01 and more where the player turned the aim on.
    constexpr float SAME_DRAWING = 0.01f;
    // How long a better reading outlasts poorer ones that agree with it. The
    // game turns no aim while it is charged (none of 15621 pairs of frames);
    // before, the player may be turning it slowly.
    constexpr std::chrono::milliseconds HELD_CHARGED(15000), HELD(1000);
    // Nothing is drawn between the release and the stroke.
    constexpr std::chrono::milliseconds HELD_UNSEEN(600);
    constexpr std::chrono::milliseconds LOOK_EVERY(100);

    struct Color { float b, g, r; };

    // Between the four pixels around (x, y); black outside the frame.
    inline Color sample(const cv::Mat& bgr, double x, double y)
    {
        if (!(x >= 0.0 && y >= 0.0 && x < bgr.cols - 1 && y < bgr.rows - 1))
            return {};
        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
        const float fx = static_cast<float>(x - x0), fy = static_cast<float>(y - y0);
        const float w11 = fx * fy, w10 = fy - w11, w01 = fx - w11, w00 = 1.0f - fx - w10;
        const uchar* top = bgr.data + bgr.step[0] * y0 + 3 * static_cast<std::size_t>(x0);
        const uchar* bottom = top + bgr.step[0];
        return {top[0] * w00 + top[3] * w01 + bottom[0] * w10 + bottom[3] * w11,
            top[1] * w00 + top[4] * w01 + bottom[1] * w10 + bottom[4] * w11,
            top[2] * w00 + top[5] * w01 + bottom[2] * w10 + bottom[5] * w11};
    }

    double lowest(const Color& c) { return (std::min)({c.b, c.g, c.r}); }
    double highest(const Color& c) { return (std::max)({c.b, c.g, c.r}); }
    double felt(const Color& c) { return c.g - (std::max)(c.b, c.r); }

    double median(std::vector<double> values)
    {
        if (values.empty())
            return 0.0;
        const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
        std::nth_element(values.begin(), middle, values.end());
        return *middle;
    }

    double turn(double angle) { return std::remainder(angle, 2.0 * PI); }

    double degreesBetween(cv::Point2f a, cv::Point2f b)
    {
        return std::abs(std::atan2(a.cross(b), a.dot(b))) * 180.0 / PI;
    }

    struct Circle
    {
        cv::Point2d shift{};
        double radius = 0.0, spread = 0.0;
        int count = 0;
    };

    // The circle through edge distances seen from a point near its center, one
    // per direction; distances that leave it are dropped.
    std::optional<Circle> circleThrough(const std::vector<double>& distance, const std::vector<cv::Point2d>& ray,
        int needed, double floor)
    {
        std::vector<std::uint8_t> used(distance.size());
        for (std::size_t i = 0; i < distance.size(); ++i)
            used[i] = std::isfinite(distance[i]);
        Circle circle;
        for (int pass = 0; pass < 4; ++pass)
        {
            cv::Matx33d a = cv::Matx33d::zeros();
            cv::Vec3d b(0, 0, 0);
            int count = 0;
            for (std::size_t i = 0; i < distance.size(); ++i)
            {
                if (!used[i])
                    continue;
                const cv::Vec3d row(ray[i].x, ray[i].y, 1.0);
                a += row * row.t();
                b += row * distance[i];
                ++count;
            }
            if (count < needed || std::abs(cv::determinant(a)) < 1e-6)
                return std::nullopt;
            const cv::Vec3d fit = a.inv() * b;
            double squares = 0.0;
            for (std::size_t i = 0; i < distance.size(); ++i)
                if (used[i])
                    squares += std::pow(distance[i] - (ray[i].x * fit[0] + ray[i].y * fit[1] + fit[2]), 2);
            circle = {{fit[0], fit[1]}, fit[2], std::sqrt(squares / count), count};
            const double limit = (std::max)(floor, 2.5 * circle.spread);
            for (std::size_t i = 0; i < distance.size(); ++i)
                used[i] = used[i] && std::abs(distance[i] - (ray[i].x * fit[0] + ray[i].y * fit[1] + fit[2])) < limit;
        }
        return circle;
    }

    std::vector<cv::Point2d> rays(int count)
    {
        std::vector<cv::Point2d> result(count);
        for (int i = 0; i < count; ++i)
            result[i] = {std::cos(2.0 * PI * i / count), std::sin(2.0 * PI * i / count)};
        return result;
    }

    struct Line
    {
        cv::Point2d point{}, way{};
        double length = 0.0;        // from the cue ball's center to where its white ends
        double read = 0.0;          // what of it was fitted
    };

    // A straight line y = slope * x + offset through points, close to least
    // squares for the many and deaf to the few that stray.
    void fitLine(const std::vector<double>& x, const std::vector<double>& y, double soft, double& slope, double& offset,
        double& spread)
    {
        slope = offset = 0.0;
        std::vector<double> weight(x.size(), 1.0);
        for (int pass = 0; pass < 8; ++pass)
        {
            double w = 0, sx = 0, sy = 0, xx = 0, xy = 0;
            for (std::size_t i = 0; i < x.size(); ++i)
            {
                w += weight[i];
                sx += weight[i] * x[i];
                sy += weight[i] * y[i];
                xx += weight[i] * x[i] * x[i];
                xy += weight[i] * x[i] * y[i];
            }
            const double d = w * xx - sx * sx;
            if (std::abs(d) < 1e-9)
                return;
            slope = (w * xy - sx * sy) / d;
            offset = (sy - slope * sx) / w;
            double squares = 0.0;
            for (std::size_t i = 0; i < x.size(); ++i)
            {
                const double off = y[i] - slope * x[i] - offset;
                squares += off * off;
                weight[i] = 1.0 / (1.0 + (off / soft) * (off / soft));
            }
            spread = std::sqrt(squares / static_cast<double>(x.size()));
        }
    }

    // The middle of the guide's white across the line, row by row, then the
    // line through them.
    bool refine(const cv::Mat& bgr, Line& line, double scale)
    {
        const double from = 1.3 * DRAWN * scale, to = line.length;
        for (int pass = 0; pass < 2; ++pass)
        {
            const cv::Point2d across(-line.way.y, line.way.x);
            const double stride = (std::max)(1.0, (to - from) / 260.0);
            std::vector<double> along, off;
            constexpr int HALF = 12;            // half pixels
            std::array<double, 2 * HALF + 1> row{};
            for (double s = from; s < to; s += stride)
            {
                const cv::Point2d base = line.point + line.way * s;
                for (int i = -HALF; i <= HALF; ++i)
                    row[i + HALF] = lowest(sample(bgr, base.x + across.x * 0.5 * i * scale, base.y + across.y * 0.5 * i * scale));
                const int reach = pass == 0 ? 8 : 5;
                int peak = HALF - reach;
                for (int i = HALF - reach; i <= HALF + reach; ++i)
                    if (row[i] > row[peak])
                        peak = i;
                if (row[peak] < 150.0)
                    continue;
                const double level = 0.6 * row[peak];
                int a = peak, b = peak;
                while (a > 0 && row[a - 1] > level)
                    --a;
                while (b < 2 * HALF && row[b + 1] > level)
                    ++b;
                if (a == 0 || b == 2 * HALF)
                    continue;
                const double left = a - (row[a] - level) / (std::max)(1e-6, row[a] - row[a - 1]);
                const double right = b + (row[b] - level) / (std::max)(1e-6, row[b] - row[b + 1]);
                const double width = 0.5 * (right - left);
                if (width < 2.0 || width > 7.0)
                    continue;
                along.push_back(s);
                off.push_back((0.5 * (left + right) - HALF) * 0.5 * scale);
            }
            if (along.size() < 20 || along.back() - along.front() < 25.0 * scale)
                return false;
            double slope = 0.0, offset = 0.0, spread = 0.0;
            fitLine(along, off, 0.35 * scale, slope, offset, spread);
            line.read = along.back() - along.front();
            line.point += across * offset;
            line.way = line.way + across * slope;
            line.way *= 1.0 / cv::norm(line.way);
        }
        return true;
    }

    // Walk the guide from the ball until its white ends.
    std::optional<double> whiteEnd(const cv::Mat& bgr, const Line& line, double scale, bool wide)
    {
        const cv::Point2d across(-line.way.y, line.way.x);
        double end = 0.0;
        for (double s = 1.18 * DRAWN * scale; s < 1500.0 * scale; s += 1.0)
        {
            const cv::Point2d base = line.point + line.way * s;
            bool white = false;
            for (int i = -2; i <= 2 && !white; ++i)
            {
                const double off = (wide ? 2.0 : 1.0) * i * scale;
                white = lowest(sample(bgr, base.x + across.x * off, base.y + across.y * off)) > 170.0;
            }
            if (white)
                end = s;
            else if (end == 0.0 ? s > 2.2 * DRAWN * scale : s - end > 8.0 * scale)
                break;
        }
        return end > 0.0 ? std::optional<double>(end) : std::nullopt;
    }

    // The ghost ball's ring: a white circle of radius 17.5 px on a 20.4 px
    // ball. `guide` is the direction its guide comes from.
    std::optional<std::pair<cv::Point2d, double>> ringAt(const cv::Mat& bgr, cv::Point2d center, double scale, double guide)
    {
        constexpr int RAYS = 90, STEPS = 46;    // 13-22 px, a fifth of a pixel apart
        static const auto ray = rays(RAYS);
        std::vector<double> distance(RAYS);
        std::array<double, STEPS> row{};
        std::optional<Circle> circle;
        for (int pass = 0; pass < 4; ++pass)
        {
            for (int i = 0; i < RAYS; ++i)
            {
                distance[i] = NOT_READ;
                if (std::abs(turn(2.0 * PI * i / RAYS - guide)) < 0.35)
                    continue;
                int peak = 0;
                for (int k = 0; k < STEPS; ++k)
                {
                    const double r = (13.0 + 0.2 * k) * scale;
                    row[k] = lowest(sample(bgr, center.x + ray[i].x * r, center.y + ray[i].y * r));
                    if (row[k] > row[peak])
                        peak = k;
                }
                if (row[peak] < 140.0 || peak < 2 || peak > STEPS - 3)
                    continue;
                const double level = 0.6 * row[peak];
                int a = peak, b = peak;
                while (a > 0 && row[a - 1] > level)
                    --a;
                while (b < STEPS - 1 && row[b + 1] > level)
                    ++b;
                if (a == 0 || b == STEPS - 1)
                    continue;
                const double in = a - (row[a] - level) / (row[a] - row[a - 1]);
                const double out = b + (row[b] - level) / (row[b] - row[b + 1]);
                distance[i] = (13.0 + 0.1 * (in + out)) * scale;
            }
            circle = circleThrough(distance, ray, RAYS / 2, 0.3 * scale);
            if (!circle || cv::norm(circle->shift) > 6.0 * scale)
                return std::nullopt;
            center += circle->shift;
            if (cv::norm(circle->shift) < 0.02)
                break;
        }
        if (circle->spread >= 0.2 * scale || std::abs(circle->radius - 17.5 * scale) >= 0.4 * scale)
            return std::nullopt;
        return std::pair{center, circle->spread};
    }

    struct Stick
    {
        cv::Point2d way{};
        double span = 0.0;
    };

    // The axis of the drawn stick behind the ball, from its two edges on the
    // felt. The stick is the longest straight run there: a ball behind the cue
    // ball neither hides it nor is taken for it (قيم-0049 #25).
    std::optional<Stick> stickBehind(const cv::Mat& bgr, cv::Point2d center, cv::Point2d way, double scale)
    {
        constexpr int HALF = 32;                // half pixels: 16 px to each side
        std::array<double, 2 * HALF + 1> row{};
        double span = 0.0;
        for (int pass = 0; pass < 2; ++pass)
        {
            // Every other row turns the rows onto the stick; then all are read.
            const double stride = (pass == 0 ? 6.0 : 3.0) * scale;
            const int needed = pass == 0 ? 8 : 12;
            const cv::Point2d across(-way.y, way.x);
            std::vector<double> along, off;
            for (double s = 45.0 * scale; s < 700.0 * scale; s += stride)
            {
                const cv::Point2d base = center - way * s;
                if (base.x < 0 || base.y < 0 || base.x >= bgr.cols || base.y >= bgr.rows)
                    break;
                for (int i = -HALF; i <= HALF; ++i)
                    row[i + HALF] = felt(sample(bgr, base.x + across.x * 0.5 * i * scale, base.y + across.y * 0.5 * i * scale));
                int dark = HALF - 16;
                for (int i = HALF - 16; i <= HALF + 16; ++i)
                    if (row[i] < row[dark])
                        dark = i;
                if (row[dark] > 8.0)
                    continue;
                int a = dark, b = dark;
                while (a > 0 && row[a - 1] < 25.0)
                    --a;
                while (b < 2 * HALF && row[b + 1] < 25.0)
                    ++b;
                if (a < 5 || b > 2 * HALF - 5)
                    continue;
                const double left = median({row[a - 5], row[a - 4], row[a - 3], row[a - 2]});
                const double right = median({row[b + 2], row[b + 3], row[b + 4], row[b + 5]});
                if ((std::min)(left, right) < 30.0)
                    continue;
                a = b = dark;
                while (a > 0 && row[a - 1] < 0.5 * left)
                    --a;
                while (b < 2 * HALF && row[b + 1] < 0.5 * right)
                    ++b;
                if (a == 0 || b == 2 * HALF)
                    continue;
                const double low = a - (0.5 * left - row[a]) / (row[a - 1] - row[a]);
                const double high = b + (0.5 * right - row[b]) / (row[b + 1] - row[b]);
                const double width = 0.5 * (high - low);
                if (width <= 9.0 || width >= 24.0)
                    continue;
                along.push_back(s);
                off.push_back((0.5 * (low + high) - HALF) * 0.5 * scale);
            }
            const int count = static_cast<int>(along.size());
            if (count < needed)
                return std::nullopt;
            // The line most rows lie on, among lines through pairs of them.
            constexpr int PICKS = 18;
            int most = 0;
            double slope = 0.0, offset = 0.0;
            const auto near = [&](int i, double m, double c) { return std::abs(off[i] - m * along[i] - c) < 0.5 * scale; };
            for (int p = 0; p < PICKS; ++p)
                for (int q = p + 1; q < PICKS; ++q)
                {
                    const int i = p * (count - 1) / (PICKS - 1), j = q * (count - 1) / (PICKS - 1);
                    if (along[j] - along[i] < 20.0 * scale)
                        continue;
                    const double m = (off[j] - off[i]) / (along[j] - along[i]), c = off[i] - m * along[i];
                    if (std::abs(m) > 0.09)
                        continue;
                    int on = 0;
                    for (int k = 0; k < count; ++k)
                        on += near(k, m, c);
                    if (on > most)
                    {
                        most = on;
                        slope = m;
                        offset = c;
                    }
                }
            if (most < needed)
                return std::nullopt;
            std::vector<double> x, y;
            for (int k = 0; k < count; ++k)
                if (near(k, slope, offset))
                {
                    x.push_back(along[k]);
                    y.push_back(off[k]);
                }
            double spread = 0.0;
            fitLine(x, y, 0.15 * scale, slope, offset, spread);
            if (spread >= 0.3 * scale)
                return std::nullopt;
            span = x.back() - x.front();
            // Along the stick runs against the shot.
            center += across * offset;
            way = way - across * slope;
            way *= 1.0 / cv::norm(way);
        }
        const double t = -STICK_TURN * PI / 180.0;
        return Stick{{way.x * std::cos(t) - way.y * std::sin(t), way.x * std::sin(t) + way.y * std::cos(t)}, span};
    }
}

std::optional<cv::Point2f> PreciseAim::ballCenter(const cv::Mat& bgr, cv::Point2f around, float radius, bool cueBall,
    std::span<const CoveredArc> covered)
{
    if (bgr.empty() || bgr.type() != CV_8UC3 || !(radius > 0.0f) || !std::isfinite(around.x) || !std::isfinite(around.y))
        return std::nullopt;
    constexpr int RAYS = 120, STEPS = 66;       // 14-27 px, a fifth of a pixel apart
    constexpr int FELT = 10;                    // the last two pixels, on the felt
    static const auto ray = rays(RAYS);
    const double scale = radius / DRAWN;
    cv::Point2d center(around);
    std::vector<double> distance(RAYS);
    std::array<double, STEPS> dark{}, green{};
    std::optional<Circle> circle;
    for (int pass = 0; pass < 5; ++pass)
    {
        for (int i = 0; i < RAYS; ++i)
        {
            distance[i] = NOT_READ;
            const double angle = 2.0 * PI * i / RAYS;
            if (std::any_of(covered.begin(), covered.end(), [&](const CoveredArc& arc)
                { return std::abs(turn(angle - arc.angle)) < arc.halfWidth; }))
                continue;
            for (int k = 0; k < STEPS; ++k)
            {
                const double r = (14.0 + 0.2 * k) * scale;
                const auto color = sample(bgr, center.x + ray[i].x * r, center.y + ray[i].y * r);
                dark[k] = cueBall ? lowest(color) : highest(color);
                green[k] = felt(color);
            }
            int from = 1, to = STEPS - 6;       // to 26 px
            if (!cueBall)
            {
                // Under the half-way point from the felt to the rim.
                std::array<double, FELT> end{};
                std::copy(green.end() - FELT, green.end(), end.begin());
                std::sort(end.begin(), end.end());
                const double level = 0.5 * end[FELT / 2];
                if (level < 15.0 || end.front() < 1.2 * level)
                    continue;
                int edge = STEPS - 1;
                while (edge >= 0 && green[edge] >= level)
                    --edge;
                if (edge < 0 || edge >= STEPS - 1)
                    continue;
                from = (std::max)(1, edge - 16);
                to = (std::min)(STEPS - 2, edge + 4);
            }
            int low = from;
            for (int k = from; k <= to; ++k)
                if (dark[k] < dark[low])
                    low = k;
            if (low <= 1 || low >= STEPS - 2)
                continue;
            const double bend = dark[low - 1] - 2.0 * dark[low] + dark[low + 1];
            const double shift = bend > 1e-3 ? 0.5 * (dark[low - 1] - dark[low + 1]) / bend : 0.0;
            distance[i] = (14.0 + 0.2 * (low + std::clamp(shift, -0.5, 0.5))) * scale;
        }
        circle = circleThrough(distance, ray, cueBall ? RAYS * 2 / 5 : RAYS / 3, 0.25 * scale);
        if (!circle)
            return std::nullopt;
        center += circle->shift;
        if (cv::norm(center - cv::Point2d(around)) > 5.0 * scale)
            return std::nullopt;
        if (cv::norm(circle->shift) < 0.03)
            break;
    }
    const double usual = (cueBall ? 19.89 : 19.61) * scale;
    if (circle->spread > 0.45 * scale || std::abs(circle->radius - usual) > 0.6 * scale)
        return std::nullopt;
    return cv::Point2f(center - (cueBall ? CUE_RIM : OBJECT_RIM) * scale);
}

std::optional<PreciseAim::Reading> PreciseAim::read(const cv::Mat& bgr, cv::Point2f center, float radius,
    cv::Point2f direction)
{
    const double length = cv::norm(direction);
    if (bgr.empty() || bgr.type() != CV_8UC3 || !(radius > 0.0f) || !(length > 0.0) ||
        !std::isfinite(center.x) || !std::isfinite(center.y))
        return std::nullopt;
    const double scale = radius / DRAWN;
    const cv::Point2d from(center);
    Line line{from, cv::Point2d(direction) * (1.0 / length)};
    const cv::Point2d first = line.way;
    Reading result;

    enum class Drawn { Ring, Guide, Stick };
    struct Source { Drawn drawn; cv::Point2d way; double error; };
    std::vector<Source> sources;
    cv::Point2f ringCenter{};
    double stickSpan = 0.0;

    // The aim may start a little off: the walk, the line it gives, and the
    // walk again along that.
    bool guided = false;
    double end = 0.0;
    for (int pass = 0; pass < 3; ++pass)
    {
        const auto walked = whiteEnd(bgr, line, scale, pass == 0);
        if (!walked)
            break;
        const bool further = std::abs(*walked - end) > 2.0 * scale;
        line.length = end = *walked;
        if (pass > 0 && !further)
            break;
        guided = refine(bgr, line, scale);
        if (!guided)
            break;
    }
    if (end > 0.0 && line.way.dot(first) > std::cos(3.0 * PI / 180.0))
    {
        const double back = std::atan2(-line.way.y, -line.way.x);
        std::optional<std::pair<cv::Point2d, double>> ring;
        // The walk stops at the ring's near wall or runs on through a wall.
        for (const double past : {16.0, 19.0, 13.0, -19.0, -16.0})
        {
            const auto found = ringAt(bgr, line.point + line.way * (end + past * scale), scale, back);
            if (found && (!ring || found->second < ring->second))
                ring = found;
            if (ring && ring->second < 0.08 * scale)
                break;
        }
        if (ring)
        {
            const cv::Point2d way = ring->first - from;
            const double reach = cv::norm(way);
            if (reach > 2.0 * radius && way.dot(first) > 0.0)
            {
                sources.push_back({Drawn::Ring, way * (1.0 / reach), RING_ERROR * scale / reach});
                ringCenter = cv::Point2f(ring->first);
            }
        }
        // Its ends are on whole pixels of the screen, however small the table.
        if (guided)
            sources.push_back({Drawn::Guide, line.way,
                GUIDE_ERROR * (std::max)(1.0, scale) / (std::max)(60.0 * scale, line.read)});
    }
    if (const auto stick = stickBehind(bgr, from, sources.empty() ? first : sources.front().way, scale);
        stick && stick->span >= 60.0 * scale)
    {
        sources.push_back({Drawn::Stick, stick->way, std::hypot(STICK_FLOOR, STICK_ERROR * scale / stick->span)});
        stickSpan = stick->span;
    }
    if (sources.empty())
        return std::nullopt;

    while (true)
    {
        double weights = 0.0;
        cv::Point2d sum{};
        for (const auto& source : sources)
        {
            const double weight = 1.0 / (source.error * source.error);
            weights += weight;
            sum += source.way * weight;
        }
        sum *= 1.0 / cv::norm(sum);
        auto worst = sources.begin();
        double off = 0.0;
        for (auto source = sources.begin(); source != sources.end(); ++source)
        {
            const double miss = std::abs(std::asin(std::clamp(sum.cross(source->way), -1.0, 1.0))) * 180.0 / PI / source->error;
            if (miss > off)
            {
                off = miss;
                worst = source;
            }
        }
        if (sources.size() == 1 || off < DISAGREE)
        {
            result.direction = cv::Point2f(sum);
            result.error = static_cast<float>(1.0 / std::sqrt(weights));
            for (const auto& source : sources)
            {
                if (source.drawn == Drawn::Ring)
                {
                    result.ring = ringCenter;
                    result.reach = static_cast<float>(cv::norm(ringCenter - center));
                }
                else if (source.drawn == Drawn::Guide)
                    result.guideAngle = static_cast<float>(std::atan2(source.way.y, source.way.x) * 180.0 / PI);
                else
                    result.stickSpan = static_cast<float>(stickSpan);
            }
            return result;
        }
        sources.erase(worst);
    }
}

bool PreciseAim::isArtifactBeside(cv::Point2f ball, float confidence, cv::Point2f stands, float radius)
{
    return confidence <= 0.5f && cv::norm(ball - stands) < 1.75f * radius;
}

bool PreciseAim::isArtifactInRail(cv::Point2f ball, const cv::Rect2f& lines, float toPocket, float radius)
{
    const float beyond = (std::max)({lines.x - ball.x, ball.x - (lines.x + lines.width),
        lines.y - ball.y, ball.y - (lines.y + lines.height)});
    return !lines.empty() && beyond > 0.4f * radius && toPocket > 3.0f * radius;
}

bool PreciseAim::agree(const Reading& a, const Reading& b)
{
    if (degreesBetween(a.direction, b.direction) > 3.0 * std::hypot(a.error, b.error))
        return false;
    // Not by the ring's direction: that also turns as the cue ball's center is
    // read again.
    if (a.ring && b.ring && cv::norm(*a.ring - *b.ring) > SAME_DRAWING * PI / 180.0 * b.reach)
        return false;
    // NaN, where either frame lacks the guide, is no difference.
    return !(std::abs(std::remainder(b.guideAngle - a.guideAngle, 360.0f)) > SAME_DRAWING);
}

std::optional<PreciseAim::Reading> PreciseAim::AimHold::unlooked(cv::Point2f cue, cv::Point2f aim, float radius, Time now,
    bool charged)
{
    if (!held_ || !charged || now < held_->looked || now - held_->looked >= LOOK_EVERY || held_->best.error > 0.05f ||
        now - held_->agreed > HELD_UNSEEN || cv::norm(held_->cue - cue) > 0.05f * radius ||
        degreesBetween(held_->best.direction, aim) > 1.0)
        return std::nullopt;
    auto reading = held_->best;
    reading.ring = held_->ring;
    return reading;
}

std::optional<PreciseAim::Reading> PreciseAim::AimHold::take(const std::optional<Reading>& read, cv::Point2f cue, cv::Point2f aim,
    float radius, Time now, bool charged)
{
    if (held_ && (now < held_->looked || cv::norm(held_->cue - cue) > 0.05f * radius))
        held_.reset();
    if (held_)
    {
        held_->looked = now;
        held_->ring = read ? read->ring : std::nullopt;
        const bool better = read && held_->best.error < 0.8f * read->error && agree(held_->best, *read) &&
            now - held_->read <= (charged ? HELD_CHARGED : HELD);
        if (better)
            held_->agreed = now;
        if (better || (!read && now - held_->agreed <= HELD_UNSEEN && degreesBetween(held_->best.direction, aim) <= 2.0))
        {
            auto reading = held_->best;
            reading.ring = held_->ring;
            return reading;
        }
        // For good, once nothing has shown it for that long.
        if (read || now - held_->agreed > HELD_UNSEEN)
            held_.reset();
    }
    if (read)
        held_ = Held{cue, *read, now, now, now, read->ring};
    return read;
}
