#include "GameSimulation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace
{
    // Pixels on the reference table, per step of 1/90 s. First fitted on the
    // cue ball's tracks with the launch of each stroke free, which hid a
    // launch 0.15 % too fast. Fitted since on where the struck balls of 294
    // owner strokes went, each played 48 times with its readings off by what
    // they are off, so that no single step decides. Matches left out of the
    // fit gained: 1.00 to 0.89 degrees, 3.52 to 2.55 after three rails
    // (docs/collab/meetings/2026-12-16-week-release.md).
    constexpr double RESTITUTION = 0.94665;
    constexpr double FRICTION = 0.19589;
    constexpr double GRIP = 1.78118;             // what stops the surface sliding, against the ball's own turn
    constexpr double SPIN_GRIP = 1.59985;        // what the rubbing takes from the side spin
    constexpr double SIDE_SPIN_PER_DIAL = -1.36612;
    constexpr double DIAL_ZERO = 0.0105, DIAL_LEVEL = -0.0068;  // the marker in the middle reads this
    constexpr double DIAL_NOISE = 0.025, DIAL_EASE = 0.055;
    // The marker stops this far from the middle. Read from 0.585 to 0.597 in
    // 111 of 121 strokes with spin; none between 0.46 and 0.585.
    constexpr double DIAL_EDGE = 0.590, DIAL_NEAR_EDGE = 0.57;
    constexpr double BALL_RESTITUTION = 0.992;
    // Centers at the touch. The game's own ring stands this far from the ball
    // aimed at (47 strokes), and the struck balls of 53 straight strokes leave
    // closest to their tracks at 38.8-38.96.
    constexpr double TOUCH = 38.957;
    constexpr double STRAIGHT_GAIN = 0.00771;    // a stroke whose first event is a ball starts this much faster
    // Follow and draw push the ball along the stroke's line at every step, on
    // the same line after a rail: the path bends. From 15 strokes only.
    constexpr double PUSH = 0.0026, PUSH_FADE = 0.022;
    // A pocket takes a ball that crosses a rail's line this near the pocket's
    // center, along the rail, on a way passing this near that center (864
    // tracked crossings, 214 of them beside a pocket).
    constexpr double CORNER_MOUTH = 60.0, CORNER_REACH = 52.0;
    constexpr double SIDE_MOUTH = 39.0, SIDE_REACH = 41.0;
    constexpr double STOP_STEP = 0.104;
    constexpr double RESTS_BEHIND = 6.0;
    constexpr double EPS = 1e-9;
    constexpr int MAX_STEPS = 2500;
    constexpr double BEND_COSINE = 0.99985;      // one degree

    struct Slowing { double speed, share; };
    constexpr std::array<Slowing, 7> SLOWING{{{0.0, 0.00984}, {4.0, 0.01013}, {8.0, 0.0086}, {12.0, 0.00784},
        {16.0, 0.00693}, {20.0, 0.00657}, {25.0, 0.0066}}};

    double slowing(double speed)
    {
        if (speed >= SLOWING.back().speed)
            return SLOWING.back().share;
        std::size_t i = 1;
        while (speed >= SLOWING[i].speed)
            ++i;
        const auto& a = SLOWING[i - 1];
        const auto& b = SLOWING[i];
        return a.share + (speed - a.speed) / (b.speed - a.speed) * (b.share - a.share);
    }

    struct Ball
    {
        cv::Point2d at{}, step{}, push{};
        cv::Point2d drawn{};        // the direction of the last drawn point of a curved leg
        double side = 0.0;
        int cushions = 0;
        bool moving = false, done = false;
        GameSimulation::BallPath* path = nullptr;
    };

    struct Line
    {
        cv::Point2d normal;
        double offset;      // at . normal on the line
        std::vector<std::pair<double, double>> mouths;  // along the line, where a pocket opens it
    };

    // The cushion rubs the ball along itself until its surface stops sliding
    // there, by at most FRICTION of the speed into it.
    void rebound(Ball& ball, cv::Point2d normal)
    {
        const cv::Point2d along(normal.y, -normal.x);
        const double sliding = ball.step.dot(along), into = -ball.step.dot(normal);
        const double surface = sliding + ball.side, most = FRICTION * into;
        const double stop = -surface / (1.0 + GRIP);
        const double rub = std::abs(stop) < most ? stop : -std::copysign(most, surface);
        ball.step = along * (sliding + rub) + normal * (RESTITUTION * into);
        ball.side += SPIN_GRIP * rub;
    }

    // Where along a step from `from` by `step` the ball first comes within
    // `distance` of `center`: 0..1, or nothing.
    std::optional<double> reach(cv::Point2d from, cv::Point2d step, cv::Point2d center, double distance)
    {
        const cv::Point2d offset = from - center;
        const double a = step.dot(step), b = offset.dot(step), c = offset.dot(offset) - distance * distance;
        if (c <= 0.0)
            return b < 0.0 ? std::optional<double>(0.0) : std::nullopt;
        if (b >= 0.0 || a <= EPS)
            return std::nullopt;
        const double inside = b * b - a * c;
        if (inside < 0.0)
            return std::nullopt;
        const double share = (-b - std::sqrt(inside)) / a;
        return share <= 1.0 ? std::optional<double>(share) : std::nullopt;
    }

    cv::Point2d unit(cv::Point2d v)
    {
        const double length = cv::norm(v);
        return length > EPS ? v * (1.0 / length) : cv::Point2d{};
    }
}

float GameSimulation::launchStep(float charge)
{
    const double p = std::clamp(static_cast<double>(charge), 0.0, 1.0);
    return static_cast<float>((std::max)(0.0, -0.991 + 26.856 * p + 0.581 * p * (1.0 - p)));
}

bool GameSimulation::covers(const TableModel& table, std::optional<float> charge)
{
    return charge && std::isfinite(*charge) && *charge > 0.0f && launchStep(*charge) > STOP_STEP &&
        table.valid && table.gameLines.width > 0.0f && table.gameLines.height > 0.0f && table.gameScale > 0.0f;
}

GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::vector<DetectedBall>& balls,
    int cueIndex, cv::Point2f direction, float charge, float sideSpin, float verticalSpin, int maxCushions, bool cueAfter)
{
    Stroke stroke;
    const double scale = table.gameScale;
    const auto& field = table.gameLines;
    const double left = field.x, right = field.x + field.width, top = field.y, bottom = field.y + field.height;
    std::array<Line, 4> lines{{{{1, 0}, left, {}}, {{-1, 0}, -right, {}}, {{0, 1}, top, {}}, {{0, -1}, -bottom, {}}}};
    // The side pockets are the two nearest the table's middle.
    const double middle = 0.5 * (top + bottom), height = bottom - top;
    const auto isSide = [&](const DetectedPocket& pocket) { return std::abs(pocket.center.y - middle) < 0.25 * height; };
    for (auto& line : lines)
    {
        const bool upright = line.normal.x != 0.0;
        for (const auto& pocket : table.pockets)
        {
            const double mouth = (isSide(pocket) ? SIDE_MOUTH : CORNER_MOUTH) * scale;
            if (std::abs(cv::Point2d(pocket.center).dot(line.normal) - line.offset) < 2.0 * TOUCH * scale)
                line.mouths.emplace_back((upright ? pocket.center.y : pocket.center.x) - mouth,
                    (upright ? pocket.center.y : pocket.center.x) + mouth);
        }
    }
    const auto onCushion = [](const Line& line, double along)
    {
        return std::none_of(line.mouths.begin(), line.mouths.end(),
            [&](const auto& mouth) { return along > mouth.first && along < mouth.second; });
    };

    // A ball can rest a little behind a line; one read further behind a
    // cushion is put there.
    const auto seat = [&](cv::Point2f read)
    {
        cv::Point2d at(read);
        for (const auto& line : lines)
        {
            const double behind = line.offset - at.dot(line.normal) - RESTS_BEHIND * scale;
            const double along = line.normal.x != 0.0 ? at.y : at.x;
            if (behind > 0.0 && behind <= 0.5 * TOUCH * scale && onCushion(line, along))
                at += line.normal * behind;
        }
        return at;
    };
    std::vector<cv::Point2d> resting(balls.size());
    for (std::size_t i = 0; i < balls.size(); ++i)
        resting[i] = seat(balls[i].center);

    const cv::Point2d way = unit(cv::Point2d(direction));
    Ball cue;
    cue.at = resting[cueIndex];
    cue.path = &stroke.cue;
    stroke.cue.start = cue.at;
    cue.moving = true;

    // What the stroke meets first decides how the game finds the contact.
    double toRail = std::numeric_limits<double>::max();
    for (const auto& line : lines)
    {
        const double closing = -way.dot(line.normal);
        if (closing > EPS)
            toRail = (std::min)(toRail, (cue.at.dot(line.normal) - line.offset) / closing);
    }
    for (std::size_t i = 0; i < balls.size(); ++i)
        if (static_cast<int>(i) != cueIndex && balls[i].radius > 0.0f)
            if (const auto touch = reach(cue.at, way * (2.0 * (field.width + field.height)), resting[i], TOUCH * scale))
                stroke.straight = stroke.straight || *touch * 2.0 * (field.width + field.height) < toRail;

    const double launch = launchStep(charge) * scale * (stroke.straight ? 1.0 + STRAIGHT_GAIN : 1.0);
    cue.step = way * launch;
    const double vertical = std::isfinite(verticalSpin) ? std::clamp(static_cast<double>(verticalSpin), -1.0, 1.0) : 0.0;
    double dial = std::clamp(static_cast<double>(std::isfinite(sideSpin) ? sideSpin : 0.0f), -1.0, 1.0) - DIAL_ZERO;
    if (const double out = std::hypot(dial, vertical - DIAL_LEVEL); out > DIAL_NEAR_EDGE)
        dial *= DIAL_EDGE / out;
    cue.side = SIDE_SPIN_PER_DIAL * dial * launch *
        std::clamp((std::abs(dial) - DIAL_NOISE) / DIAL_EASE, 0.0, 1.0);
    if (std::abs(vertical) > DIAL_NOISE + DIAL_EASE)
        cue.push = cue.step * vertical;
    cue.drawn = way;

    Ball object;
    object.path = &stroke.object;
    int struck = -1;

    const auto note = [](Ball& ball, CollisionType type, cv::Point2d normal, int other, int step)
    { ball.path->events.push_back({type, cv::Point2f(ball.at), cv::Point2f(normal), other, step}); };
    const auto finish = [&](Ball& ball, CollisionType type, cv::Point2d normal, int other, int step)
    {
        note(ball, type, normal, other, step);
        ball.moving = false;
        ball.done = true;
    };
    // The cue ball at `cue.at` sends the resting ball `index` off.
    const auto strike = [&](int index, int step)
    {
        struck = index;
        stroke.objectIndex = index;
        stroke.incoming = unit(cue.step);
        object.at = resting[index];
        stroke.object.start = object.at;
        const cv::Point2d line = unit(object.at - cue.at);
        note(cue, CollisionType::Ball, -line, index, step);
        const double given = 0.5 * (1.0 + BALL_RESTITUTION) * cue.step.dot(line);
        object.step = line * given;
        object.moving = given > STOP_STEP * scale;
        object.done = !object.moving;
        cue.step -= line * given;
        cue.drawn = unit(cue.step);
        // The way on after the ball shows its next rail whatever came before.
        cue.cushions = (std::min)(cue.cushions, maxCushions - 1);
        if (!cueAfter)
            cue.moving = false, cue.done = true;
    };
    const auto enters = [&](const Ball& ball) -> std::optional<std::pair<double, int>>
    {
        std::optional<std::pair<double, int>> first;
        for (int i = 0; i < static_cast<int>(table.pockets.size()); ++i)
            if (const auto share = reach(ball.at, ball.step, table.pockets[i].center, table.pockets[i].radius))
                if (!first || *share < first->first)
                    first = std::pair{*share, i};
        return first;
    };

    // The cloth's share of a step, and the push of follow or draw.
    const auto slow = [&](Ball& ball, int step)
    {
        const double speed = cv::norm(ball.step);
        const double keep = 1.0 - slowing(speed / scale);
        ball.step *= keep;
        ball.side *= keep;
        if (ball.push == cv::Point2d{})
        {
            if (speed * keep < STOP_STEP * scale)
                finish(ball, CollisionType::Rest, {}, -1, step);
            return;
        }
        ball.step += ball.push * PUSH;
        ball.push *= 1.0 - PUSH_FADE;
        // The path bends: a point for every degree it has turned.
        const cv::Point2d now = unit(ball.step);
        if (cv::norm(ball.step) < STOP_STEP * scale)
            finish(ball, CollisionType::Rest, {}, -1, step);
        else if (now.dot(ball.drawn) < BEND_COSINE)
        {
            note(ball, CollisionType::Bend, {}, -1, step);
            ball.drawn = now;
        }
    };
    // How many steps neither moving ball can reach a rail line, a pocket or
    // another ball in: an unpushed ball only slows.
    const auto quietSteps = [&]
    {
        double least = MAX_STEPS;
        for (const Ball* ball : {&cue, &object})
        {
            if (!ball->moving)
                continue;
            if (ball->push != cv::Point2d{})
                return 0;
            double room = (std::min)((std::min)(ball->at.x - left, right - ball->at.x),
                (std::min)(ball->at.y - top, bottom - ball->at.y));
            for (const auto& pocket : table.pockets)
                room = (std::min)(room, cv::norm(cv::Point2d(pocket.center) - ball->at) - pocket.radius);
            for (std::size_t i = 0; i < balls.size(); ++i)
                if (static_cast<int>(i) != cueIndex && static_cast<int>(i) != struck && balls[i].radius > 0.0f)
                {
                    const cv::Point2d line = resting[i] - ball->at;
                    const double reachable = room + TOUCH * scale;
                    if (std::abs(line.x) < reachable && std::abs(line.y) < reachable)
                        room = (std::min)(room, cv::norm(line) - TOUCH * scale);
                }
            least = (std::min)(least, room / cv::norm(ball->step));
        }
        if (struck >= 0 && (cue.moving || object.moving))
            least = (std::min)(least, (cv::norm(object.at - cue.at) - TOUCH * scale) /
                ((cue.moving ? cv::norm(cue.step) : 0.0) + (object.moving ? cv::norm(object.step) : 0.0)));
        return static_cast<int>(std::floor((std::max)(0.0, least)));
    };

    // The step of a straight touch: the struck ball starts with the next one,
    // as it does after a touch found at a step's end.
    int touchedOn = 0;
    const auto waits = [&](const Ball* ball, int step) { return !ball->moving || (ball == &object && step == touchedOn); };
    for (int step = 1; step <= MAX_STEPS && (cue.moving || object.moving); ++step)
    {
        for (Ball* ball : {&cue, &object})
        {
            if (waits(ball, step))
                continue;
            const auto pocket = enters(*ball);
            if (ball == &cue && stroke.straight && struck < 0)
            {
                // Straight from the stroke the touch is found along the step.
                std::optional<std::pair<double, int>> first;
                for (int i = 0; i < static_cast<int>(balls.size()); ++i)
                    if (i != cueIndex && balls[i].radius > 0.0f)
                        if (const auto share = reach(cue.at, cue.step, resting[i], TOUCH * scale))
                            if (!first || *share < first->first)
                                first = std::pair{*share, i};
                if (first && (!pocket || first->first < pocket->first))
                {
                    cue.at += cue.step * first->first;
                    strike(first->second, step);
                    touchedOn = step;
                    cue.at += cue.step * (1.0 - first->first);
                    continue;
                }
            }
            if (pocket)
            {
                ball->at += ball->step * pocket->first;
                finish(*ball, CollisionType::Pocket, {}, pocket->second, step);
                continue;
            }
            ball->at += ball->step;
        }

        for (Ball* ball : {&cue, &object})
        {
            if (waits(ball, step))
                continue;
            slow(*ball, step);
        }

        // Balls closer than the contact distance at the step's end.
        if (cue.moving && struck < 0)
        {
            int nearest = -1;
            double least = TOUCH * scale;
            for (int i = 0; i < static_cast<int>(balls.size()); ++i)
                if (i != cueIndex && balls[i].radius > 0.0f)
                {
                    const cv::Point2d line = resting[i] - cue.at;
                    const double gap = cv::norm(line);
                    if (gap < least && line.dot(cue.step) > 0.0)
                        least = gap, nearest = i;
                }
            if (nearest >= 0)
                strike(nearest, step);
        }
        else if (struck >= 0)
        {
            for (Ball* ball : {&cue, &object})
                for (int i = 0; i < static_cast<int>(balls.size()) && ball->moving; ++i)
                    if (i != cueIndex && i != struck && balls[i].radius > 0.0f)
                    {
                        const cv::Point2d line = resting[i] - ball->at;
                        const double gap = cv::norm(line);
                        if (gap < TOUCH * scale && line.dot(ball->step) > 0.0)
                            finish(*ball, CollisionType::Ball, -unit(line), i, step);
                    }
            // The two can meet again, off a rail.
            const cv::Point2d line = object.at - cue.at;
            if (!cue.done && !object.done && cv::norm(line) < TOUCH * scale &&
                (cue.step - object.step).dot(line) > 0.0 && step > stroke.cue.events.back().step + 1)
            {
                finish(cue, CollisionType::Ball, -unit(line), struck, step);
                finish(object, CollisionType::Ball, unit(line), cueIndex, step);
            }
        }

        for (Ball* ball : {&cue, &object})
        {
            if (waits(ball, step))
                continue;
            for (const auto& line : lines)
            {
                const double behind = line.offset - ball->at.dot(line.normal);
                if (behind <= 0.0 || ball->step.dot(line.normal) >= 0.0)
                    continue;
                const double along = line.normal.x != 0.0 ? ball->at.y : ball->at.x;
                if (!onCushion(line, along))
                {
                    // A pocket's mouth: into the pocket, or the path ends
                    // there. What the jaws do with the ball is not known.
                    const cv::Point2d on = unit(ball->step) * (4.0 * TOUCH * scale);
                    int into = -1;
                    for (int i = 0; i < static_cast<int>(table.pockets.size()) && into < 0; ++i)
                        if (reach(ball->at, on, table.pockets[i].center, (isSide(table.pockets[i]) ? SIDE_REACH : CORNER_REACH) * scale))
                            into = i;
                    if (into >= 0)
                    {
                        // Drawn on to the pocket, or to the nearest its way passes.
                        const cv::Point2d center(table.pockets[into].center);
                        const auto share = reach(ball->at, on, center, table.pockets[into].radius);
                        const double nearest = (std::max)(0.0, (center - ball->at).dot(on) / on.dot(on));
                        ball->at += on * (share ? *share : nearest);
                    }
                    finish(*ball, into >= 0 ? CollisionType::Pocket : CollisionType::None, {}, into, step);
                    break;
                }
                if (ball->cushions >= (struck < 0 ? maxCushions + 2 : maxCushions))
                {
                    finish(*ball, CollisionType::None, {}, -1, step);
                    break;
                }
                ++ball->cushions;
                note(*ball, CollisionType::Cushion, line.normal, -1, step);
                rebound(*ball, line.normal);
                ball->drawn = unit(ball->step);
            }
        }

        // Steps on which neither ball can reach anything only move them.
        for (int quiet = quietSteps(); quiet > 0 && step < MAX_STEPS && (cue.moving || object.moving); --quiet)
        {
            ++step;
            for (Ball* ball : {&cue, &object})
                if (ball->moving)
                {
                    ball->at += ball->step;
                    slow(*ball, step);
                }
        }
    }
    return stroke;
}
