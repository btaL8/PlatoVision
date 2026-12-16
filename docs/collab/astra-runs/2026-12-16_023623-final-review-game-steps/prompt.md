[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# Final review: the game's own steps in the engine

You analysed the raw tracks independently (this thread). Your findings and mine agreed on: fixed step of 1/90 s, contacts resolved at the end of a step without correction, e about .945, mu about .195, different contact distance for a first event and after a rail. The engine now plays that simulation. Please review the change as a second expert. Read only the attachments (no repository exploration needed).

Attachments: GameSimulation.cpp (the simulation), PowerAdvisor.cpp (chance and best charge), shot_diagnosis.py (the automatic diagnosis, measures only), final_strokes.csv (288 confirmed owner strokes, the same readings taken before the stroke played by the previous and the new engine; *_deg is the struck ball's leaving direction error, *_cue_px the worst distance of the tracked cue ball from its drawn path before the contact, *_share the share of the struck ball's tracked way within one ball radius of the drawn path, end_ok the pocket verdict, steady3 the share of 13 slightly different readings that keep the line within 3 degrees).

Measured results:
- 288 strokes, constants fitted on these matches: median 2.86 -> 1.72 deg, over 10 deg 45 -> 29, whole path right 83 -> 114, pocket verdict right 204 -> 220. 43 strokes became whole, 12 stopped being whole.
- Earlier leave-matches-out cross-validation of the constants: 3.14 -> 2.15 and 1.67 -> 1.46 deg.
- One held-out match never used for any fit or threshold, its recording read again by the current reader: 67 strokes, median 1.73 -> 1.14 deg, p90 11.2 -> 7.1, over 10 deg 8 -> 4, pocket verdict right 34/59 -> 41/61.
- Of the strokes with side spin, the tracked cue path is followed to a median of 0.98 px; nearly all large misses go away with an aim change of at most .12 deg or a charge change of at most .4 % (so they stand on the edge of a step).
- Frame time unchanged within run-to-run noise (13.4 against 13.5 ms and 14.6 against 14.8 ms mean).

Questions, most important first:
1. Is there an error in GameSimulation.cpp: order of operations in a step, the swept first contact against the end-of-step contact, skipping of quiet steps, scaling to another table size, spin after several rails, pocket mouths?
2. Is the comparison fair, and is any claim above stronger than the data allows?
3. The 8 worst three-rail regressions (see the file) are all edge-of-step cases. Is marking the line as less sure (steady3 < .8) the right answer, or do you see a better estimator from the same readings that does not average two branches?
4. Is the advisor's choice (middle of the widest run of charges with the highest local share, rechecked with 12 slips) statistically sound?
5. What is the single next measurement or change with the largest expected gain in play?

Answer in at most 900 words, findings ranked by severity, each with the line or the number it rests on.

## مرفق: PlatoVision/GameSimulation.cpp

```
#include "GameSimulation.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>

namespace
{
    // Pixels on the reference table, per step of 1/90 s. Fitted on the cue
    // ball's tracks (305 owner strokes) with the launch of each stroke free;
    // fitting on 0001-0038 or on 0040-0047 alone gives the same numbers to
    // the digits that matter (restitution 0.9464 and 0.9469, friction 0.1942
    // and 0.1944, couplings 1.789/1.626 and 1.787/1.624).
    constexpr double RESTITUTION = 0.94643;
    constexpr double FRICTION = 0.19424;
    constexpr double GRIP = 1.79618;             // what stops the surface sliding, against the ball's own turn
    constexpr double SPIN_GRIP = 1.6261;         // what the rubbing takes from the side spin
    constexpr double SIDE_SPIN_PER_DIAL = -1.37227;
    constexpr double DIAL_ZERO = 0.0105;
    constexpr double DIAL_NOISE = 0.025, DIAL_EASE = 0.055;
    constexpr double BALL_RESTITUTION = 0.992;
    constexpr double TOUCH_SWEPT = 39.112;       // centers at the touch, straight from the stroke
    constexpr double TOUCH_STEP = 39.16;         // centers closer than this at a step's end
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
    return static_cast<float>((std::max)(0.0, -0.991 + 26.883 * p + 0.528 * p * (1.0 - p)));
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
            if (std::abs(cv::Point2d(pocket.center).dot(line.normal) - line.offset) < 2.0 * TOUCH_STEP * scale)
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
            if (behind > 0.0 && behind <= 0.5 * TOUCH_STEP * scale && onCushion(line, along))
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
            if (const auto touch = reach(cue.at, way * (2.0 * (field.width + field.height)), resting[i], TOUCH_SWEPT * scale))
                stroke.straight = stroke.straight || *touch * 2.0 * (field.width + field.height) < toRail;

    const double launch = launchStep(charge) * scale * (stroke.straight ? 1.0 + STRAIGHT_GAIN : 1.0);
    cue.step = way * launch;
    const double dial = std::clamp(static_cast<double>(std::isfinite(sideSpin) ? sideSpin : 0.0f), -1.0, 1.0) - DIAL_ZERO;
    cue.side = SIDE_SPIN_PER_DIAL * dial * launch *
        std::clamp((std::abs(dial) - DIAL_NOISE) / DIAL_EASE, 0.0, 1.0);
    const double vertical = std::isfinite(verticalSpin) ? std::clamp(static_cast<double>(verticalSpin), -1.0, 1.0) : 0.0;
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
                    const double reachable = room + TOUCH_STEP * scale;
                    if (std::abs(line.x) < reachable && std::abs(line.y) < reachable)
                        room = (std::min)(room, cv::norm(line) - TOUCH_STEP * scale);
                }
            least = (std::min)(least, room / cv::norm(ball->step));
        }
        if (struck >= 0 && (cue.moving || object.moving))
            least = (std::min)(least, (cv::norm(object.at - cue.at) - TOUCH_STEP * scale) /
                ((cue.moving ? cv::norm(cue.step) : 0.0) + (object.moving ? cv::norm(object.step) : 0.0)));
        return static_cast<int>(std::floor((std::max)(0.0, least)));
    };

    for (int step = 1; step <= MAX_STEPS && (cue.moving || object.moving); ++step)
    {
        for (Ball* ball : {&cue, &object})
        {
            if (!ball->moving)
                continue;
            const auto pocket = enters(*ball);
            if (ball == &cue && stroke.straight && struck < 0)
            {
                // Straight from the stroke the touch is found along the step.
                std::optional<std::pair<double, int>> first;
                for (int i = 0; i < static_cast<int>(balls.size()); ++i)
                    if (i != cueIndex && balls[i].radius > 0.0f)
                        if (const auto share = reach(cue.at, cue.step, resting[i], TOUCH_SWEPT * scale))
                            if (!first || *share < first->first)
                                first = std::pair{*share, i};
                if (first && (!pocket || first->first < pocket->first))
                {
                    cue.at += cue.step * first->first;
                    strike(first->second, step);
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
            if (!ball->moving)
                continue;
            slow(*ball, step);
        }

        // Balls closer than the contact distance at the step's end.
        if (cue.moving && struck < 0)
        {
            int nearest = -1;
            double least = TOUCH_STEP * scale;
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
                        if (gap < TOUCH_STEP * scale && line.dot(ball->step) > 0.0)
                            finish(*ball, CollisionType::Ball, -unit(line), i, step);
                    }
            // The two can meet again, off a rail.
            const cv::Point2d line = object.at - cue.at;
            if (!cue.done && !object.done && cv::norm(line) < TOUCH_STEP * scale &&
                (cue.step - object.step).dot(line) > 0.0 && step > stroke.cue.events.back().step + 1)
            {
                finish(cue, CollisionType::Ball, -unit(line), struck, step);
                finish(object, CollisionType::Ball, unit(line), cueIndex, step);
            }
        }

        for (Ball* ball : {&cue, &object})
        {
            if (!ball->moving)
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
                    const cv::Point2d on = unit(ball->step) * (4.0 * TOUCH_STEP * scale);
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
```

## مرفق: PlatoVision/PowerAdvisor.cpp

```
#include "PowerAdvisor.h"
#include "LiveLearning.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <numeric>

namespace
{
    constexpr double degreesPerRadian = 180.0 / 3.14159265358979323846;
    // Room, path and cue rails of a confident entry (PowerAdvisor.h).
    constexpr float confidentDegrees = 1.0f;
    constexpr float confidentRadii = 24.5f;
    constexpr int confidentCueRails = 2;
    // The dial reads 0 or about 0.58 on recorded owner strokes.
    constexpr float spinReading = 0.15f;

    // How far the readings before a stroke are from the stroke played: the aim
    // in degrees, the charge between the rows of the bar, a ball's center in
    // pixels of the reference table (246 tracked strokes; one sigma).
    constexpr double aimSlip = 0.045;
    constexpr float chargeSlip = 0.0012f, ballSlip = 0.35f;
    constexpr float fingerSlip = 0.01f;     // how far off a charge is pulled; not measured
    // Six ways of being off, each played both ways, in sigmas: normal
    // quantiles, shuffled so that no two readings slip together.
    struct Slip { float aim, charge, x, y; };
    constexpr std::array<Slip, 6> slips{{{0.10f, 1.15f, -0.81f, 0.55f}, {0.32f, -0.32f, 1.73f, -0.81f},
        {0.55f, 0.81f, 0.10f, -1.73f}, {0.81f, -1.73f, 0.55f, 0.32f}, {1.15f, 0.55f, -0.32f, 1.15f},
        {1.73f, -0.10f, 1.15f, 0.10f}}};
    // The aims of neighbouring charges, so that the charges around one tell
    // what a slip of either does.
    constexpr std::array<float, 5> sampleSlips{0.0f, 1.28f, -0.52f, 0.52f, -1.28f};
    constexpr int reachOfChance = 2;    // samples on either side of a charge
    constexpr double sameLineDegrees = 3.0;

    cv::Point2f turned(cv::Point2f way, double degrees)
    {
        const double a = degrees / degreesPerRadian;
        return {static_cast<float>(way.x * std::cos(a) - way.y * std::sin(a)),
            static_cast<float>(way.x * std::sin(a) + way.y * std::cos(a))};
    }

    double degreesBetween(cv::Point2f a, cv::Point2f b)
    {
        return std::abs(std::atan2(static_cast<double>(a.x) * b.y - static_cast<double>(a.y) * b.x, a.dot(b))) * degreesPerRadian;
    }

    float length(const TrajectorySegment& leg)
    {
        return static_cast<float>(cv::norm(leg.end - leg.start));
    }

    int nearestPocket(const TableModel& table, cv::Point2f point)
    {
        int best = -1;
        for (int i = 0; i < static_cast<int>(table.pockets.size()); ++i)
            if (best < 0 || cv::norm(table.pockets[i].center - point) < cv::norm(table.pockets[best].center - point))
                best = i;
        return best;
    }
}

PocketEntry pocketEntry(const PhysicsResult& prediction, const TableModel& table, int pocket)
{
    PocketEntry entry;
    const auto& path = prediction.objectPath;
    if (path.empty() || table.pockets.empty())
        return entry;
    const bool endsInPocket = path.back().endType == CollisionType::Pocket;
    const int ending = endsInPocket ? nearestPocket(table, path.back().end) : -1;
    if (pocket < 0)
        pocket = ending;
    if (pocket < 0 || pocket >= static_cast<int>(table.pockets.size()))
        return entry;
    const auto& target = table.pockets[pocket];
    entry.pocket = pocket;
    entry.entered = ending == pocket &&
        cv::norm(path.back().end - target.center) <= target.radius + 2.0f * table.ballRadius;

    // The leg that passes the pocket: the last one when the ball goes in,
    // else the one whose nearest point comes closest to the pocket's center.
    std::size_t used = path.size() - 1;
    float along = 0.0f;
    if (entry.entered)
    {
        const auto& leg = path.back();
        const float l = length(leg);
        const cv::Point2f way = l > 0.0f ? (leg.end - leg.start) * (1.0f / l) : cv::Point2f{};
        along = (target.center - leg.start).dot(way);
    }
    else
    {
        float closest = -1.0f;
        for (std::size_t i = 0; i < path.size(); ++i)
        {
            const auto& leg = path[i];
            const float l = length(leg);
            if (l <= 0.0f)
                continue;
            const cv::Point2f way = (leg.end - leg.start) * (1.0f / l);
            const float t = std::clamp((target.center - leg.start).dot(way), 0.0f, l);
            const float gap = static_cast<float>(cv::norm(leg.start + way * t - target.center));
            if (closest < 0.0f || gap < closest)
                closest = gap, used = i, along = t;
        }
        if (closest < 0.0f)
            return entry;
    }
    const auto& leg = path[used];
    const float l = length(leg);
    if (l <= 0.0f)
        return entry;
    const cv::Point2f way = (leg.end - leg.start) * (1.0f / l);
    entry.across = {-way.y, way.x};
    const cv::Point2f passing = leg.start + way * along;
    entry.offset = (passing - target.center).dot(entry.across);
    if (!entry.entered && along >= l)
        // Past the end of a leg that stops short or turns: the distance is
        // to where the ball turned, whichever side it is on.
        entry.offset = std::copysign(static_cast<float>(cv::norm(passing - target.center)),
            entry.offset == 0.0f ? 1.0f : entry.offset);
    entry.mouth = target.center + entry.across * entry.offset;
    entry.marginPixels = target.radius - std::abs(entry.offset);
    for (std::size_t i = 0; i < used; ++i)
    {
        entry.pathLength += length(path[i]);
        entry.bank = entry.bank || path[i].endType == CollisionType::Cushion;
    }
    entry.pathLength += (std::max)(0.0f, along);
    entry.marginDegrees = static_cast<float>(
        std::atan2(entry.marginPixels, (std::max)(entry.pathLength, 1.0f)) * degreesPerRadian);
    for (const auto& cueLeg : prediction.cuePath)
    {
        if (cueLeg.endType == CollisionType::Ball)
            break;
        entry.cueRails += cueLeg.endType == CollisionType::Cushion;
    }
    return entry;
}

bool confidentEntry(const PocketEntry& entry, float ballRadius)
{
    if (entry.chance >= 0.0f)
        return entry.chance >= PowerAdvisor::confidentChance;
    return entry.entered && entry.marginDegrees >= confidentDegrees &&
        entry.pathLength <= confidentRadii * ballRadius && !entry.bank && entry.cueRails <= confidentCueRails &&
        !entry.spin;
}

bool PowerAdvisor::Inputs::near(const Inputs& other) const
{
    const auto close = [&](cv::Point2f a, cv::Point2f b) { return cv::norm(a - b) <= ballSlip * ballRadius / 20.4f; };
    const double turn = std::atan2(direction.x * other.direction.y - direction.y * other.direction.x,
        direction.dot(other.direction)) * degreesPerRadian;
    if (!close(start, other.start) || std::abs(turn) > aimSlip || balls.size() != other.balls.size())
        return false;
    for (std::size_t i = 0; i < balls.size(); ++i)
        if (balls[i][2] != other.balls[i][2] || !close({balls[i][0], balls[i][1]}, {other.balls[i][0], other.balls[i][1]}))
            return false;
    Inputs moved = other;
    moved.balls = balls;
    moved.start = start;
    moved.direction = direction;
    return *this == moved;
}

const PowerAdvice& PowerAdvisor::advise(
    const TableModel& table,
    const std::vector<DetectedBall>& balls,
    const DetectedAim& aim,
    std::optional<float> current,
    const std::shared_ptr<const LivePhysicsProfile>& profile,
    float sideSpin,
    const ReboundLearning* learned,
    float verticalSpin)
{
    Inputs inputs{table.bounds, table.ballRadius, {}, {}, aim.start, aim.direction, sideSpin, verticalSpin, profile,
        learned, learned ? learned->revision() : 0};
    inputs.pockets.reserve(table.pockets.size());
    for (const auto& pocket : table.pockets)
        inputs.pockets.emplace_back(pocket.center.x, pocket.center.y, pocket.radius);
    inputs.balls.reserve(balls.size());
    for (const auto& ball : balls)
        inputs.balls.emplace_back(ball.center.x, ball.center.y, ball.isCueBall ? 1.0f : 0.0f);
    const bool gameSteps = table.gameLines.width > 0.0f;
    const auto predictAt = [&](std::optional<float> power, double off, const std::vector<DetectedBall>& placed)
    {
        DetectedAim way = aim;
        if (off != 0.0)
            way.direction = turned(aim.direction, off);
        return engine_.predict(table, placed, way, power, PredictionScope::Object, profile.get(), sideSpin, learned,
            verticalSpin);
    };
    const bool spin = std::abs(sideSpin) > spinReading || std::abs(verticalSpin) > spinReading;
    const auto entryOf = [&](const PhysicsResult& prediction, int pocket = -1)
    {
        auto entry = pocketEntry(prediction, table, pocket);
        entry.spin = spin;
        return entry;
    };
    const bool sameShot = inputs_ && inputs_->near(inputs);
    if (sameShot && heldInputs_ && *heldInputs_ == inputs && current_ && *current_ == current)
        return advice_;
    if (!sameShot)
    {
        advice_ = {};
        inputs_ = inputs;
        checked_.reset();
        const int count = static_cast<int>(std::lround(0.975f / step));
        for (int i = 4; i <= count + 1; ++i)
        {
            const float power = i <= count ? i * step : fullCharge;
            const auto prediction = predictAt(power, i <= count ? aimSlip * sampleSlips[i % sampleSlips.size()] : 0.0, balls);
            advice_.valid = advice_.valid || (prediction.valid && !prediction.objectPath.empty());
            advice_.samples.push_back({power, entryOf(prediction)});
        }
        // A full pull always gives the same charge: only the aim slips.
        fullPockets_.clear();
        for (const float slip : sampleSlips)
        {
            const auto entry = slip == 0.0f ? advice_.samples.back().entry
                : entryOf(predictAt(fullCharge, aimSlip * slip, balls));
            fullPockets_.push_back(entry.entered ? entry.pocket : -1);
        }
    }
    heldInputs_ = inputs;
    current_ = current;
    advice_.best.reset();
    advice_.pocket = -1;
    advice_.adjustAim = false;
    advice_.lowConfidence = false;
    advice_.low = advice_.high = 0.0f;
    advice_.current = {};
    if (!advice_.valid)
        return advice_;

    // The pocket: the one the held charge goes into, else the one most
    // charges go into.
    const auto now = predictAt(current, 0.0, balls);
    const auto held = entryOf(now);
    int pocket = held.entered ? held.pocket : -1;
    if (pocket < 0)
    {
        std::vector<int> counts(table.pockets.size(), 0);
        for (const auto& sample : advice_.samples)
            if (sample.entry.entered)
                ++counts[sample.entry.pocket];
        for (int i = 0; i < static_cast<int>(counts.size()); ++i)
            if (counts[i] > 0 && (pocket < 0 || counts[i] > counts[pocket]))
                pocket = i;
    }
    advice_.pocket = pocket;
    advice_.current = held.entered || pocket < 0 ? held : entryOf(now, pocket);
    advice_.steady = 1.0f;
    if (gameSteps && !now.objectPath.empty())
    {
        // The charge now held, with every reading a little off.
        const int struck = static_cast<int>(std::min_element(balls.begin(), balls.end(), [&](const auto& a, const auto& b)
            {
                const auto from = now.objectPath.front().start;
                return (a.isCueBall ? 1e9 : cv::norm(a.center - from)) < (b.isCueBall ? 1e9 : cv::norm(b.center - from));
            }) - balls.begin());
        const cv::Point2f drawn = now.objectPath.front().end - now.objectPath.front().start;
        int in = held.entered, along = 1;
        auto placed = balls;
        for (const auto& slip : slips)
            for (const float side : {1.0f, -1.0f})
            {
                placed[struck].center = balls[struck].center +
                    cv::Point2f(slip.x, slip.y) * (side * ballSlip * table.ballRadius / 20.4f);
                auto charge = current;
                if (charge && *charge < 0.975f)
                    *charge += side * slip.charge * chargeSlip;
                const auto slipped = predictAt(charge, side * slip.aim * aimSlip, placed);
                const auto entry = pocketEntry(slipped, table);
                in += entry.entered && entry.pocket == pocket;
                along += !slipped.objectPath.empty() &&
                    cv::norm(slipped.objectPath.front().start - placed[struck].center) < table.ballRadius &&
                    degreesBetween(drawn, slipped.objectPath.front().end - slipped.objectPath.front().start) <= sameLineDegrees;
            }
        const float plays = static_cast<float>(1 + 2 * slips.size());
        advice_.steady = along / plays;
        if (pocket >= 0)
            advice_.current.chance = in / plays;
    }
    if (pocket < 0)
    {
        advice_.adjustAim = true;
        return advice_;
    }

    auto& samples = advice_.samples;
    const auto into = [&](std::size_t i)
    { return samples[i].entry.entered && samples[i].entry.pocket == pocket; };
    const std::size_t full = samples.size() - 1;
    for (std::size_t i = 0; i < full; ++i)
    {
        const std::size_t from = i < reachOfChance ? 0 : i - reachOfChance, to = (std::min)(full - 1, i + reachOfChance);
        int in = 0;
        for (std::size_t k = from; k <= to; ++k)
            in += into(k);
        samples[i].chance = static_cast<float>(in) / (to - from + 1);
    }
    samples[full].chance = static_cast<float>(std::count(fullPockets_.begin(), fullPockets_.end(), pocket)) / fullPockets_.size();
    const auto top = std::max_element(samples.begin(), samples.end(),
        [](const auto& a, const auto& b) { return a.chance < b.chance; })->chance;
    if (top <= 0.0f)
    {
        advice_.adjustAim = true;
        return advice_;
    }
    // The middle of the widest run of charges that go in most often.
    std::size_t first = 0, last = 0, widest = 0;
    for (std::size_t i = 0; i < samples.size();)
    {
        std::size_t end = i;
        while (end < samples.size() && samples[end].chance >= top)
            ++end;
        if (end - i > widest)
            widest = end - i, first = i, last = end - 1;
        i = (std::max)(end, i + 1);
    }
    const std::size_t chosen = (first + last) / 2;
    advice_.best = samples[chosen].power;
    // Five samples can agree by luck: the chosen charge is played twelve more
    // times, the charge off by as much as a finger misses it.
    if (gameSteps && (!checked_ || checked_->power != samples[chosen].power || checkedPocket_ != pocket))
    {
        int in = 0;
        for (const auto& slip : slips)
            for (const float side : {1.0f, -1.0f})
            {
                const float charge = chosen == full ? fullCharge
                    : samples[chosen].power + side * slip.charge * fingerSlip;
                const auto entry = entryOf(predictAt((std::min)(charge, fullCharge), side * slip.aim * aimSlip, balls));
                in += entry.entered && entry.pocket == pocket;
            }
        checked_ = PowerSample{samples[chosen].power, samples[chosen].entry, static_cast<float>(in) / (2 * slips.size())};
        checkedPocket_ = pocket;
    }
    advice_.lowConfidence = gameSteps ? (std::min)(samples[chosen].chance, checked_->chance) < confidentChance
        : samples[chosen].chance < confidentChance || spin || samples[chosen].entry.bank;
    std::size_t lo = chosen, hi = chosen;
    const float enough = (std::min)(confidentChance, samples[chosen].chance);
    while (lo > 0 && samples[lo - 1].chance >= enough)
        --lo;
    while (hi + 1 < samples.size() && samples[hi + 1].chance >= enough)
        ++hi;
    advice_.low = samples[lo].power;
    advice_.high = samples[hi].power;
    return advice_;
}
```

## مرفق: tools/shot_diagnosis.py

```
"""Find each match's errors: where the drawn line and the balls first part, why, and by how much.

    python tools/shot_diagnosis.py [--matches 46 47] [--all] [--engine x64/Release/PlatoVision.exe]

For every owner stroke («دورك» badge settled) of the matches in MatchLogs:
- shown: the line logged live just before the stroke (or, where the live log has none, the one the replay of
  the recording drew, marked rebuilt);
- now: the line the engine given by --engine draws from the same readings (PlatoVision --predict-strokes);
- what happened: every ball's track (track_export).
The first point where a ball leaves its line is found frame by frame, with its size and place. Its cause is
looked for by playing the stroke again with the aim and the charge a little off: a change as small as the
readings' own error that puts the line on the balls says the stroke stood on the edge of a step of the game; a
larger one names the aim or the charge; none means the laws or the contact.

This only measures. It writes to MatchLogs/تشخيص and never to a profile, a law or the live learning. Match 39
is held out of the totals (kept for a final check, 2026-12-14). Only the standard library is needed.
"""
import argparse
import csv
import html
import json
import math
import subprocess
import sys
import tempfile
from collections import Counter, namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import match_logs as ml  # noqa: E402

FOLDER = "تشخيص"
FORMAT = "shot-diagnosis-v1"
HELD_OUT = {39}
TOLERANCE = 6.0            # px off the line; a resting ball is read to 1 px, a fast one to 2-3
STRUCK_TOLERANCE = 10.0    # the struck ball, half a ball's radius
GOOD_DEGREES = 2.0
AIM_SIGMA, CHARGE_SIGMA = 0.045, 0.25     # the readings' own error: degrees, percent of the launch speed
EDGE_SIZE = 1.6            # a change this many sigmas or less is within the readings' error
AIMS = (0.0, 0.03, -0.03, 0.06, -0.06, 0.1, -0.1, 0.15, -0.15, 0.2, -0.2, 0.3, -0.3, 0.5, -0.5)
CHARGES = (0.0, 0.15, -0.15, 0.3, -0.3, 0.5, -0.5, 0.8, -0.8, 1.2, -1.2, 2.0, -2.0)
POCKETS = [(199.43, 644.34), (878.00, 644.35), (199.45, 1988.26), (878.03, 1988.29), (180.65, 1316.22), (896.82, 1316.15)]
FELT = (190, 638, 698, 1360)
LINES = (226.45, 851.05, 672.0, 1958.2)   # left, right, top, bottom
KINDS = {0: "start", 1: "ball", 2: "wall", 3: "pocket", 4: "rest", 5: "bend"}
CUTS = ("كاملة <15°", "متوسطة 15-45°", "رفيعة 45-65°", "رفيعة جدًا >65°", ml.UNKNOWN)
CAUSES = {
    "ok": "مطابقة",
    "edge": "على حدّ خطوة: فرق ضمن دقة القراءة",
    "aim": "قراءة اتجاه العصا",
    "charge": "قراءة الشحن",
    "rail": "ارتداد البيضاء",
    "before": "البيضاء قبل أي حدث",
    "small": "فرق زاوية صغير (≤2°) كبر مع المسافة",
    "contact": "التصادم بين الكرتين",
    "struck_rail": "ارتداد الكرة المستهدفة",
    "travel": "مسافة التوقف",
    "pocket": "فم الجيب",
    "other_ball": "أصابت البيضاء كرة أخرى أو لم تصب",
    "tracking": "المسار المرصود ناقص",
}

# One try of the engine: the aim and the charge moved by this much, how far the cue ball then is from its
# line at worst (px), and the struck ball's first direction (degrees; None: not struck).
Trial = namedtuple("Trial", "aim_deg charge_percent cue_px struck_deg")


def counts_in_totals(match):
    return match not in HELD_OUT


# ---- geometry ----

def walk(line, points):
    """Follow tracked points (t, x, y) along a drawn line [(x, y, kind)], never backwards."""
    legs, s = [], 0.0
    for a, b in zip(line, line[1:]):
        n = math.hypot(b[0] - a[0], b[1] - a[1])
        legs.append((s, n, a, b))
        s += n
    out, at, last = [], 0.0, None
    for t, x, y in points:
        moved = math.hypot(x - last[0], y - last[1]) if last else 0.0
        best = None
        for i, (s0, n, a, b) in enumerate(legs):
            if n <= 0 or s0 + n < at - 8 or s0 > at + 1.6 * moved + 60:
                continue
            f = max(0.0, min(1.0, ((x - a[0]) * (b[0] - a[0]) + (y - a[1]) * (b[1] - a[1])) / (n * n)))
            d = math.hypot(x - a[0] - f * (b[0] - a[0]), y - a[1] - f * (b[1] - a[1]))
            if best is None or d < best[0]:
                best = (d, s0 + f * n, i)
        if best is None:
            best = (math.hypot(x - line[-1][0], y - line[-1][1]), at, len(legs) - 1)
        at, last = max(at, best[1]), (x, y)
        rails = sum(1 for p in line[1:best[2] + 1] if p[2] == "wall")
        out.append({"t": t, "x": x, "y": y, "pixels": best[0], "rails": rails, "s": best[1]})
    return {"points": out, "worst": max((p["pixels"] for p in out), default=0.0), "length": s}


def first_deviation(walked, tolerance=TOLERANCE):
    """The first of three readings in a row (or of the last ones) off the line by more than `tolerance`."""
    p = walked["points"]
    for i in range(len(p)):
        run = p[i:i + 3]
        if len(run) >= min(3, len(p)) and len(run) >= 2 and all(q["pixels"] > tolerance for q in run):
            return dict(p[i])
    return None


def ended_before(walked, margin=30.0):
    """The ball followed a line to the line's end and went on."""
    points = walked["points"]
    return bool(points) and points[-1]["s"] >= walked["length"] - margin


def fit_direction(points):
    if len(points) < 2:
        return None
    mx, my = (sum(p[k] for p in points) / len(points) for k in (1, 2))
    sxx = sum((p[1] - mx) ** 2 for p in points)
    syy = sum((p[2] - my) ** 2 for p in points)
    sxy = sum((p[1] - mx) * (p[2] - my) for p in points)
    th = 0.5 * math.atan2(2 * sxy, sxx - syy)
    if (points[-1][1] - points[0][1]) * math.cos(th) + (points[-1][2] - points[0][2]) * math.sin(th) < 0:
        th += math.pi
    return math.degrees(th)


def first_direction(x, y, path):
    """The way a ball at rest at (x, y) left, from its readings before its first rail or ball."""
    run = [(0.0, x, y)]
    for p in path:
        gone = math.hypot(p[1] - x, p[2] - y)
        if gone < 8.0:
            continue
        if len(run) > 1:
            step = math.degrees(math.atan2(p[2] - run[-1][2], p[1] - run[-1][1]))
            so_far = math.degrees(math.atan2(run[-1][2] - y, run[-1][1] - x))
            if abs(turn(so_far, step)) > 12.0 or gone > 220.0:
                break
        run.append(p)
    # One reading 30 px or more away, or two: the direction to within 2 degrees or so.
    if len(run) > 2 or (len(run) == 2 and math.hypot(run[1][1] - x, run[1][2] - y) >= 30.0):
        return fit_direction(run)
    return None


def turn(a, b):
    return ml.signed_angle_difference(a, b)


def leg_direction(line):
    for a, b in zip(line, line[1:]):
        if math.hypot(b[0] - a[0], b[1] - a[1]) > 1.0:
            return math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
    return None


def nearest_pocket(x, y):
    return min(range(6), key=lambda i: math.hypot(x - POCKETS[i][0], y - POCKETS[i][1]))


# ---- cause ----

def cause_of(tried, first, same_ball, tracked):
    """Why the line and the balls part, from the engine's tries with the readings moved."""
    if not tracked:
        return {"kind": "tracking"}
    good = [t for t in tried if t.cue_px <= TOLERANCE and t.struck_deg is not None and abs(t.struck_deg) <= GOOD_DEGREES]
    if good:
        size = lambda t: math.hypot(t.aim_deg / AIM_SIGMA, t.charge_percent / CHARGE_SIGMA)  # noqa: E731
        best = min(good, key=size)
        found = {"aim_deg": best.aim_deg, "charge_percent": best.charge_percent, "sigmas": round(size(best), 1)}
        if size(best) <= EDGE_SIZE:
            found["kind"] = "edge"
        else:
            found["kind"] = "aim" if abs(best.aim_deg) / AIM_SIGMA >= abs(best.charge_percent) / CHARGE_SIGMA else "charge"
        return found
    if not same_ball:
        return {"kind": "other_ball"}
    if first["ball"] == "cue":
        return {"kind": "rail" if first["rails"] else "before", "rail": first["rails"]}
    return {"kind": "struck_rail" if first["rails"] else "contact", "rail": first["rails"]}


# ---- classes ----

def power_class(p):
    if p is None or p < 0:
        return ml.UNKNOWN
    return "<50%" if p < 0.5 else "50-70%" if p < 0.7 else "70-95%" if p < 0.95 else "سحب كامل"


def spin_class(side, vertical):
    side, vertical = side or 0.0, vertical or 0.0
    if abs(vertical) > 0.15:
        return ("أمامي" if vertical > 0 else "خلفي") + (" + جانبي" if abs(side) > 0.15 else "")
    return "بلا سبين" if abs(side) <= 0.15 else "جانبي كامل" if abs(side) > 0.45 else "نصف جانبي"


def place_class(x, y):
    if min(math.hypot(x - a, y - b) for a, b in POCKETS) < 90:
        return "قرب جيب"
    near = min(x - LINES[0], LINES[1] - x, y - LINES[2], LINES[3] - y)
    return "ملتصقة بالجدار" if near < 6 else "قرب الجدار" if near < 40 else "مفتوحة"


def classes(drawn, power, side, vertical, first_wall):
    cue, struck = drawn["cue"], drawn["struck"]
    rails = 0
    for p in cue[1:]:
        if p[2] == "ball":
            break
        rails += p[2] == "wall"
    cut = None
    for a, b in zip(cue, cue[1:]):
        if b[2] == "ball" and struck:
            u = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            cut = abs(turn(u, math.degrees(math.atan2(struck[0][1] - b[1], struck[0][0] - b[0]))))
            break
    return {"rails": str(rails) if rails < 4 else "4+", "cut_deg": None if cut is None else round(cut, 1),
            "cut": CUTS[4] if cut is None else CUTS[0] if cut < 15 else CUTS[1] if cut < 45 else CUTS[2] if cut < 65 else CUTS[3],
            "power": power_class(power), "spin": spin_class(side, vertical),
            "wall": ml.WALL_NAMES.get(first_wall, "لا جدار"), "cue_place": place_class(cue[0][0], cue[0][1]),
            "struck_place": place_class(struck[0][0], struck[0][1]) if struck else ml.UNKNOWN,
            "bank": any(p[2] == "wall" for p in struck[1:]) if struck else False}


# ---- reading a match ----

def drawn_lines(m):
    """The logged line of a motion as {"cue": [...], "struck": [...], "wall": first rail}."""
    rows = getattr(m, "drawn", None) or m.predicted
    cue = [(r[4], r[5], r[2]) for r in sorted((r for r in rows if r[0] == "cue"), key=lambda r: r[1])]
    struck = [(r[4], r[5], r[2]) for r in sorted((r for r in rows if r[0] == "object"), key=lambda r: r[1])]
    wall = next((r[3] for r in sorted((r for r in rows if r[0] == "cue"), key=lambda r: r[1]) if r[2] == "wall"), None)
    return {"cue": cue, "struck": struck, "wall": wall} if len(cue) >= 2 else None


def tracked_ends(text):
    ends = {}
    for line in text.splitlines():
        f = line.split(",")
        if f[0] == "end" and len(f) >= 7:
            ends[(f[1], f[2])] = (f[3], float(f[4]), float(f[5]), float(f[6]))
    return ends


def came_near(cue, x, y, reach=2 * 20.4 + 12.0):
    """Did the cue ball's way, carried on by one reading, touch a ball at (x, y)? Balls set up anew do not count."""
    if len(cue) < 2:
        return False
    a, b = cue[-2], cue[-1]
    way = [p[1:3] for p in cue] + [(2 * b[1] - a[1], 2 * b[2] - a[2])]
    for (x0, y0), (x1, y1) in zip(way, way[1:]):
        n = (x1 - x0) ** 2 + (y1 - y0) ** 2
        f = max(0.0, min(1.0, ((x - x0) * (x1 - x0) + (y - y0) * (y1 - y0)) / n)) if n else 0.0
        if math.hypot(x - x0 - f * (x1 - x0), y - y0 - f * (y1 - y0)) <= reach:
            return True
    return False


def observed(tracks, ends, m):
    """The stroke's tracks: the cue ball to its first ball, the ball it struck and where that went."""
    shots, balls, positions = tracks
    nearby = [(abs(t - m.start), sid) for sid, (t, _) in shots.items() if abs(t - m.start) < 0.4]
    if not nearby:
        return None
    sid = min(nearby)[1]
    cue = next((b for b in balls.get(sid, []) if b[1]), None)
    if cue is None:
        return None
    seen = sorted(positions.get((sid, cue[0]), []))
    first = None
    for bid, is_cue, x, y in balls.get(sid, []):
        if is_cue or not came_near(seen, x, y):
            continue
        path = sorted(positions.get((sid, bid), []))
        for k, (t, px, py) in enumerate(path):
            if math.hypot(px - x, py - y) > 6.0 and any(math.hypot(q[1] - x, q[2] - y) > 8.0 for q in path[k + 1:k + 4]):
                if first is None or t < first[0]:
                    # Until the last reading at rest the cue ball was on its way.
                    still = path[k - 1][0] if k else t
                    first = (t, bid, x, y, path[k:], still)
                break
    rest = [(x, y) for _, is_cue, x, y in balls.get(sid, []) if not is_cue]
    out = {"shot": sid, "cue": [p for p in seen if p[0] >= shots[sid][0] - 0.05], "others": rest, "hit": None}
    moving = [p for p in out["cue"] if math.hypot(p[1] - cue[2], p[2] - cue[3]) > 4.0]
    out["cue"] = moving
    if first:
        t, bid, x, y, path, still = first
        end = ends.get((sid, bid))
        out["hit"] = {"id": bid, "t": t, "x": x, "y": y, "path": path}
        last = path[-1]
        if end and end[0] == "rest":
            out["hit"]["end"] = {"state": "rest", "x": end[2], "y": end[3]}
        else:
            j = nearest_pocket(last[1], last[2])
            near = math.hypot(last[1] - POCKETS[j][0], last[2] - POCKETS[j][1])
            out["hit"]["end"] = {"state": "pocket" if near < 110 else "lost", "pocket": j if near < 110 else None,
                                 "x": last[1], "y": last[2]}
        out["cue_to_hit"] = [p for p in moving if p[0] <= still + 0.001]
        gap = [b[0] - a[0] for a, b in zip(out["cue_to_hit"], out["cue_to_hit"][1:])]
        out["tracked"] = len(out["cue_to_hit"]) >= 3 and max(gap, default=0.0) < 0.35
    else:
        out["cue_to_hit"], out["tracked"] = moving, len(moving) >= 3
    return out


def measure(line, seen):
    """One drawn line against the tracks."""
    hit = seen["hit"]
    r = {"cue_first": None, "struck_first": None, "struck_deg": None, "cue_px": None, "same_ball": None,
         "drawn_pocket": None, "real_pocket": None, "pocket_ok": None, "end_px": None, "struck_px": None, "beyond": False}
    cue = line["cue"]
    to_ball = []
    for p in cue:
        to_ball.append(p)
        if p[2] == "ball":
            break
    walked = walk(to_ball, seen["cue_to_hit"])
    r["cue_px"], r["cue_first"] = round(walked["worst"], 1), first_deviation(walked)
    struck = line["struck"]
    if hit is None:
        # Followed to the drawn ball, which no track shows moving: met as drawn, its way not measured.
        r["same_ball"] = not struck or (r["cue_first"] is None and ended_before(walked, 60.0))
        return r
    if not struck and ended_before(walked):
        # The guide is drawn over a limited number of rails: the ball was met beyond its end.
        r["same_ball"], r["beyond"] = True, True
        return r
    r["same_ball"] = bool(struck) and math.hypot(struck[0][0] - hit["x"], struck[0][1] - hit["y"]) < 12.0
    real = hit["end"].get("pocket") if hit["end"]["state"] == "pocket" else -1 if hit["end"]["state"] == "rest" else None
    r["real_pocket"] = real
    if not r["same_ball"]:
        return r
    path = hit["path"]
    way = first_direction(hit["x"], hit["y"], path)
    drawn_way = leg_direction(struck)
    if way is not None and drawn_way is not None:
        r["struck_deg"] = round(turn(drawn_way, way), 2)
    walked = walk(struck, path)
    r["struck_px"], r["struck_first"] = round(walked["worst"], 1), first_deviation(walked, STRUCK_TOLERANCE)
    drawn = nearest_pocket(struck[-1][0], struck[-1][1]) if struck[-1][2] == "pocket" else -1
    r["drawn_pocket"] = drawn
    if real is not None:
        r["pocket_ok"] = drawn == real
        if drawn == -1 and real == -1 and struck[-1][2] == "rest":
            r["end_px"] = round(math.hypot(struck[-1][0] - hit["end"]["x"], struck[-1][1] - hit["end"]["y"]), 1)
    return r


# ---- the engine ----

def launch_speed(p):
    return -0.991 + 26.883 * p + 0.528 * p * (1.0 - p)      # GameSimulation::launchStep


def moved_charge(p, percent):
    """The charge whose launch speed is `percent` more."""
    if percent == 0.0:
        return p
    return p + launch_speed(p) * percent / 100.0 / (26.883 + 0.528 * (1.0 - 2.0 * p))


def parse_legs(text):
    out = []
    for item in text.split(";"):
        if item:
            x, y, k = item.split(":")
            out.append((float(x), float(y), KINDS.get(int(float(k)), "end")))
    if out:
        out[0] = (out[0][0], out[0][1], "start")
    return out


class Engine:
    """PlatoVision --predict-strokes (or replay_predict)."""

    def __init__(self, exe):
        self.exe = Path(exe).resolve() if exe else None
        self.works = bool(self.exe and self.exe.exists())

    def play(self, rows):
        if not self.works or not rows:
            return {}
        with tempfile.TemporaryDirectory() as folder:
            a, b = Path(folder) / "in.csv", Path(folder) / "out.csv"
            a.write_text("\n".join(",".join(r) for r in rows) + "\n", encoding="utf-8")
            command = [str(self.exe)] + (["--predict-strokes"] if "platovision" in self.exe.name.lower() else [])
            done = subprocess.run(command + [str(a), str(b)], capture_output=True, text=True,
                                  creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
            if done.returncode != 0 or not b.exists():
                self.works = False
                print(f"The engine could not play the strokes ({done.returncode}): {done.stderr.strip()}", file=sys.stderr)
                return {}
            out = {}
            with b.open(encoding="utf-8") as f:
                for row in csv.reader(f):
                    if len(row) == 3 and row[0] != "key":
                        out[row[0]] = {"struck": parse_legs(row[1]), "cue": parse_legs(row[2])}
            return out


def stroke_row(key, line, m, seen, aim_deg=0.0, charge_percent=0.0):
    (x0, y0, _), (x1, y1, _) = line["cue"][0], line["cue"][1]
    a = math.atan2(y1 - y0, x1 - x0) + math.radians(aim_deg)
    p = m.power if m.power is not None else -1.0
    if p > 0:
        p = moved_charge(p, charge_percent)
    others = [(x, y) for x, y in seen["others"] if math.hypot(x - x0, y - y0) > 30.0]
    target = line["struck"][0] if line["struck"] else None
    if seen["hit"]:
        target = (seen["hit"]["x"], seen["hit"]["y"])
    if target is None:
        target = others[0] if others else (0.0, 0.0)
    rest = [o for o in others if math.hypot(o[0] - target[0], o[1] - target[1]) > 12.0]
    return [key, f"{x0:.3f}", f"{y0:.3f}", f"{math.cos(a):.7f}", f"{math.sin(a):.7f}", f"{p:.5f}",
            f"{m.spin_x or 0.0:.4f}", f"{m.spin_y or 0.0:.4f}", f"{target[0]:.3f}", f"{target[1]:.3f}", "20.4",
            ";".join(f"{x:.2f}:{y:.2f}" for x, y in rest)]


# ---- a match ----

def launched(seen):
    """Without a charge reading: did the cue ball run like a struck one, or was it carried by hand?"""
    run = seen["cue_to_hit"]
    if len(run) < 5:
        return False
    length = sum(math.hypot(b[1] - a[1], b[2] - a[2]) for a, b in zip(run, run[1:]))
    chord = math.hypot(run[4][1] - run[0][1], run[4][2] - run[0][2])
    first = sum(math.hypot(b[1] - a[1], b[2] - a[2]) for a, b in zip(run[:5], run[1:5]))
    return length > 150.0 and first > 0 and chord / first > 0.98


def supported(text):
    for line in text.splitlines():
        if line.startswith("shot,"):
            f = [float(v) for v in line.split(",")[3:7]]
            return all(abs(a - b) <= 3 for a, b in zip(f, FELT))
    return False


def struck_error(r, seen):
    """The struck ball's direction error of a try; 0 where no ball was struck or drawn, None where it was another."""
    if not r["same_ball"]:
        return None
    return 0.0 if seen["hit"] is None or r["beyond"] else r["struck_deg"]


def is_wrong(r):
    return (not r["same_ball"] or r["cue_first"] is not None or r["struck_first"] is not None or
            r["pocket_ok"] is False or (r["struck_deg"] is not None and abs(r["struck_deg"]) > GOOD_DEGREES))


def diagnose(entry, engine):
    """Every measurable owner stroke of one match, and why the others were left out."""
    files, info = entry["files"], entry["info"]
    result = {"format": FORMAT, "match": info["match"], "name": info["name"], "strokes": [], "left_out": {}}
    left = Counter()
    text = files.get(f"{ml.TRACKS}/tracks.csv")
    live, replay = ml.motions_from(files, ml.LIVE), ml.motions_from(files, ml.REPLAY)
    motions = live or replay
    if text is None:
        result["left_out"] = {"لا توجد مسارات للكرات (track_export)": sum(m.turn == "mine" for m in motions)}
        return result
    text = text.decode("utf-8")
    if not supported(text):
        result["left_out"] = {"شكل طاولة غير المسجّل": sum(m.turn == "mine" for m in motions)}
        return result
    tracks, ends = ml.read_tracks(text), tracked_ends(text)
    found = []
    for number, m in enumerate(motions, 1):
        if m.turn != "mine":
            left["ليست ضربة مؤكدة بشارة «دورك»"] += 1
            continue
        line, source, read = drawn_lines(m), "shown" if live else "rebuilt", m
        if line is None and live:
            twin = ml.near_motion(replay, m.start)
            if twin:
                line, source, read = drawn_lines(twin), "rebuilt", twin
        if line is None:
            left["لا خط مؤكد قبل الحركة"] += 1
            continue
        seen = observed(tracks, ends, m)
        if read.power is None and (seen is None or not launched(seen)):
            left["تحريك البيضاء باليد: لا شحن ولا انطلاق ضربة"] += 1
            continue
        if seen is None or len(seen["cue_to_hit"]) < 3 and seen["hit"] is None:
            left["لا مسار مرصود لهذه الحركة"] += 1
            continue
        found.append((number, read, line, source, seen))
    now = engine.play([stroke_row(str(i), f[2], f[1], f[4]) for i, f in enumerate(found)])
    asked, tries = [], {}
    for i, (number, m, line, source, seen) in enumerate(found):
        shown = measure(line, seen)
        engine_line = now.get(str(i))
        current = measure(engine_line, seen) if engine_line and len(engine_line["cue"]) >= 2 else None
        judged = current or shown
        stroke = {"motion": number, "t": round(m.start, 2), "source": source, "power": m.power, "spin_x": m.spin_x,
                  "spin_y": m.spin_y, "classes": classes(engine_line or line, m.power, m.spin_x, m.spin_y, line["wall"]),
                  "shown": shown, "now": current, "wrong": is_wrong(judged), "shown_wrong": is_wrong(shown),
                  "line": {"shown": [line["cue"], line["struck"]],
                           "now": [engine_line["cue"], engine_line["struck"]] if engine_line else None},
                  "seen": {"cue": [p[1:] for p in seen["cue"]], "struck": [p[1:] for p in seen["hit"]["path"]] if seen["hit"] else [],
                           "from": [seen["hit"]["x"], seen["hit"]["y"]] if seen["hit"] else None,
                           "end": seen["hit"]["end"] if seen["hit"] else None, "others": seen["others"]}}
        result["strokes"].append(stroke)
        if stroke["wrong"] and current:
            for a in AIMS:
                for c in (CHARGES if m.power is not None and 0 < m.power < 0.975 else (0.0,)):
                    key = f"{i}|{a}|{c}"
                    asked.append(stroke_row(key, line, m, seen, a, c))
    for key, played in engine.play(asked).items():
        i, a, c = key.split("|")
        seen = found[int(i)][4]
        if len(played["cue"]) < 2:
            continue
        r = measure(played, seen)
        tries.setdefault(int(i), []).append(
            Trial(float(a), float(c), r["cue_px"], struck_error(r, seen)))
    for i, stroke in enumerate(result["strokes"]):
        judged = stroke["now"] or stroke["shown"]
        if not stroke["wrong"]:
            stroke["cause"] = {"kind": "ok"}
            continue
        seen = found[i][4]
        if judged["cue_first"]:
            first = dict(judged["cue_first"], ball="cue")
        elif judged["struck_first"]:
            first = dict(judged["struck_first"], ball="struck")
        else:
            first = {"rails": 0, "ball": "struck" if judged["same_ball"] else "cue", "pixels": None, "x": None, "y": None, "t": None}
        stroke["first"] = first
        direction_ok = judged["same_ball"] and judged["struck_deg"] is not None and abs(judged["struck_deg"]) <= GOOD_DEGREES
        if direction_ok and judged["cue_first"] is None:
            # Left as drawn: what differs is further on.
            if judged["struck_first"] is None:
                kind = "pocket" if judged["pocket_ok"] is False and judged["real_pocket"] is not None and (
                    judged["drawn_pocket"] >= 0 or judged["real_pocket"] >= 0) else "travel"
            else:
                kind = "struck_rail" if judged["struck_first"]["rails"] else "small"
            stroke["cause"] = {"kind": kind, "rail": first["rails"]}
        else:
            stroke["cause"] = cause_of(tries.get(i, []), first, judged["same_ball"], seen["tracked"])
    result["left_out"] = dict(left)
    return result


# ---- reports ----

def quantile(v, q):
    v = sorted(v)
    return v[min(len(v) - 1, int(q * len(v)))] if v else None


def numbers(strokes, which):
    rows = [s[which] for s in strokes if s[which]]
    e = [abs(r["struck_deg"]) for r in rows if r["struck_deg"] is not None]
    pots = [r for r in rows if r["pocket_ok"] is not None and r["same_ball"]]
    drawn_in = [r for r in pots if r["drawn_pocket"] >= 0]
    return {"strokes": len(rows), "measured": len(e), "median_deg": quantile(e, 0.5), "p90_deg": quantile(e, 0.9),
            "over_10deg": sum(v > 10 for v in e), "under_2deg": sum(v <= 2 for v in e),
            "other_ball": sum(not r["same_ball"] for r in rows),
            "cue_off": sum(r["cue_first"] is not None for r in rows),
            "pocket_verdicts": len(pots), "pocket_right": sum(r["pocket_ok"] for r in pots),
            "drawn_in": len(drawn_in), "drawn_in_right": sum(r["pocket_ok"] for r in drawn_in)}


def numbers_text(n):
    show = lambda v: ml.NOT_MEASURED if v is None else f"{v:.1f}°"  # noqa: E731
    return (f"{n['strokes']} ضربة؛ اتجاه الكرة المستهدفة: وسيط {show(n['median_deg'])}، p90 {show(n['p90_deg'])}، "
            f"≤2° {n['under_2deg']} من {n['measured']}، >10° {n['over_10deg']}؛ كرة أخرى {n['other_ball']}؛ "
            f"حكم الجيب الصحيح {n['pocket_right']} من {n['pocket_verdicts']} (رُسم داخلًا {n['drawn_in']}، دخل {n['drawn_in_right']})")


def cause_text(stroke):
    c = stroke["cause"]
    text = CAUSES[c["kind"]]
    if c["kind"] in ("rail", "struck_rail") and c.get("rail"):
        text += f" بعد الجدار {c['rail']}"
    if "aim_deg" in c:
        parts = []
        if c["aim_deg"]:
            parts.append(f"{c['aim_deg']:+.2f}° في الاتجاه")
        if c["charge_percent"]:
            parts.append(f"{c['charge_percent']:+.2f}% في السرعة")
        text += " (" + " و".join(parts or ["بلا تغيير"]) + ")"
    return text


def first_text(stroke):
    f = stroke.get("first")
    if not f or f.get("pixels") is None:
        return "—"
    ball = "البيضاء" if f["ball"] == "cue" else "المستهدفة"
    return f"{ball} عند ({f['x']:.0f}، {f['y']:.0f})، بعد {f['rails']} جدار، {f['pixels']:.0f} بكسل"


def breakdown(strokes):
    """Errors by class: where the next improvement pays most."""
    out = {}
    for name, key in (("عدد الجدران قبل الكرة", "rails"), ("القوة", "power"), ("السبين", "spin"), ("القطع", "cut"),
                      ("أول جدار", "wall"), ("مكان البيضاء", "cue_place"), ("مكان المستهدفة", "struck_place")):
        groups = {}
        for s in strokes:
            groups.setdefault(s["classes"][key], []).append(s)
        out[name] = {k: {**numbers(v, "now" if all(s["now"] for s in v) else "shown"),
                         "causes": dict(Counter(s["cause"]["kind"] for s in v if s["wrong"]))}
                     for k, v in sorted(groups.items())}
    return out


def picture(stroke, width=300):
    """The table with what was shown (dashes), the engine's line now and the balls' tracks."""
    x0, y0, w, h = FELT
    k = width / (w + 40)
    at = lambda p: f"{(p[0] - x0 + 20) * k:.1f},{(p[1] - y0 + 20) * k:.1f}"  # noqa: E731
    line = lambda pts, color, extra="": (f'<polyline points="{" ".join(at(p) for p in pts)}" fill="none" '  # noqa: E731
                                         f'stroke="{color}" stroke-width="2" {extra}/>') if len(pts) > 1 else ""
    parts = [f'<svg viewBox="0 0 {width} {(h + 40) * k:.0f}" width="{width}" role="img">',
             f'<rect x="{20 * k:.1f}" y="{20 * k:.1f}" width="{w * k:.1f}" height="{h * k:.1f}" fill="#1f5f45"/>']
    parts += [f'<circle cx="{at(p).split(",")[0]}" cy="{at(p).split(",")[1]}" r="{32 * k:.1f}" fill="#0c1a14"/>' for p in POCKETS]
    parts += [f'<circle cx="{at(p).split(",")[0]}" cy="{at(p).split(",")[1]}" r="{20.4 * k:.1f}" fill="#8fa39a" opacity="0.5"/>'
              for p in stroke["seen"]["others"]]
    shown, now = stroke["line"]["shown"], stroke["line"]["now"]
    parts += [line(shown[0], "#ffffff", 'stroke-dasharray="5 4" opacity="0.8"'), line(shown[1], "#ffd24a", 'stroke-dasharray="5 4" opacity="0.8"')]
    if now:
        parts += [line(now[0], "#ffffff"), line(now[1], "#ffd24a")]
    for pts, color in ((stroke["seen"]["cue"], "#58c7ff"), (stroke["seen"]["struck"], "#ff6b5e")):
        parts += [f'<circle cx="{at(p).split(",")[0]}" cy="{at(p).split(",")[1]}" r="1.8" fill="{color}"/>' for p in pts]
    f = stroke.get("first")
    if f and f.get("x") is not None:
        cx, cy = at((f["x"], f["y"])).split(",")
        parts.append(f'<circle cx="{cx}" cy="{cy}" r="8" fill="none" stroke="#ff3df2" stroke-width="2"/>')
    return "".join(parts) + "</svg>"


STYLE = """body{font:15px/1.7 'Segoe UI',Tahoma,sans-serif;margin:24px auto;max-width:1100px;padding:0 16px;background:#f6f7f5;color:#1c2420}
h1{font-size:22px}h2{font-size:17px;margin-top:32px}table{border-collapse:collapse;width:100%;background:#fff}
td,th{border:1px solid #d7ddd8;padding:5px 8px;text-align:right;font-size:13.5px}
.strokes{display:grid;grid-template-columns:repeat(auto-fill,minmax(310px,1fr));gap:18px}
.stroke{background:#fff;border:1px solid #d7ddd8;padding:10px}.stroke p{margin:4px 0}.ok{color:#2b7a4b}.bad{color:#b3371f}
.key span{margin-inline-end:16px}"""
KEY = ('<p class="key"><span>أبيض/أصفر متصل: خط النسخة الحالية</span><span>متقطع: الخط المسجّل قبل الضربة</span>'
       '<span>نقاط زرقاء: البيضاء فعليًا</span><span>نقاط حمراء: المستهدفة فعليًا</span><span>دائرة بنفسجية: أول انحراف</span></p>')


def table(rows, head):
    cells = lambda r, tag: "<tr>" + "".join(f"<{tag}>{html.escape(str(v))}</{tag}>" for v in r) + "</tr>"  # noqa: E731
    return "<table>" + cells(head, "th") + "".join(cells(r, "td") for r in rows) + "</table>"


def severity(stroke):
    r = stroke["now"] or stroke["shown"]
    return (stroke["wrong"], (r["pocket_ok"] is False) * 8 + (not r["same_ball"]) * 20 + min(30.0, abs(r["struck_deg"] or 0.0)))


def page(title, strokes, left_out, pictures=True):
    causes = Counter(s["cause"]["kind"] for s in strokes if s["wrong"])
    e = lambda v: "—" if v is None else f"{v:+.1f}°"  # noqa: E731
    body = [f"<h1>{html.escape(title)}</h1>",
            f"<p>الخط المسجّل قبل الضربة: {html.escape(numbers_text(numbers(strokes, 'shown')))}</p>",
            f"<p>خط النسخة الحالية من نفس القراءات: {html.escape(numbers_text(numbers(strokes, 'now')))}</p>",
            "<h2>أسباب الأخطاء الباقية</h2>",
            table([(CAUSES[k], n) for k, n in causes.most_common()], ("السبب", "الضربات")),
            "<h2>أين تتركز</h2>"]
    for name, groups in breakdown(strokes).items():
        body.append(table([(k, g["strokes"], e(g["median_deg"]).replace("+", ""), g["over_10deg"],
                            f"{g['pocket_right']}/{g['pocket_verdicts']}",
                            "، ".join(f"{CAUSES[c]} {n}" for c, n in sorted(g["causes"].items(), key=lambda q: -q[1])[:3]))
                           for k, g in groups.items()], (name, "الضربات", "وسيط الخطأ", ">10°", "حكم الجيب", "أكثر الأسباب")) + "<br>")
    if left_out:
        body += ["<h2>ما استُبعد</h2>", table(sorted(left_out.items(), key=lambda q: -q[1]), ("السبب", "الحركات"))]
    if pictures:
        body += ["<h2>الضربات، الأكبر خطأ أولًا</h2>", KEY, '<div class="strokes">']
        for s in sorted(strokes, key=severity, reverse=True):
            r, shown = s["now"] or s["shown"], s["shown"]
            c = s["classes"]
            body.append(f'<div class="stroke">{picture(s)}<p><b>{html.escape(s.get("name", ""))} عند {ml.clock(s["t"])}</b> '
                        f'({"الخط كما ظهر مباشرة" if s["source"] == "shown" else "خط معاد بناؤه من التسجيل"})</p>'
                        f'<p class="{"bad" if s["wrong"] else "ok"}">{html.escape(cause_text(s))}</p>'
                        f'<p>أول انحراف: {html.escape(first_text(s))}</p>'
                        f'<p>اتجاه المستهدفة: المسجّل {e(shown["struck_deg"])}، الحالي {e(r["struck_deg"])}</p>'
                        f'<p>{html.escape("، ".join((c["rails"] + " جدار", c["power"], c["spin"], c["cut"])))}</p></div>')
        body.append("</div>")
    return (f'<!DOCTYPE html><html lang="ar" dir="rtl"><head><meta charset="utf-8"><title>{html.escape(title)}</title>'
            f'<style>{STYLE}</style></head><body>{"".join(body)}</body></html>')


def write_totals(folder):
    """All matches diagnosed so far, the held-out one aside."""
    strokes, left = [], Counter()
    matches = []
    for path in sorted(folder.glob(f"{ml.PREFIX}*.json")):
        result = json.loads(path.read_text(encoding="utf-8"))
        if result.get("format") != FORMAT or not counts_in_totals(result["match"]):
            continue
        matches.append(result["name"])
        for s in result["strokes"]:
            strokes.append(dict(s, name=result["name"]))
        left.update(result["left_out"])
    title = f"تشخيص كل المباريات: {len(matches)} مباراة، {len(strokes)} ضربة"
    worst = sorted((s for s in strokes if s["wrong"]), key=severity, reverse=True)[:60]
    text = page(title, strokes, left, pictures=False)
    cards = page("أكبر الأخطاء", worst, {}, pictures=True).split('<h2>الضربات، الأكبر خطأ أولًا</h2>')[1]
    (folder / "الكل.html").write_text(text.replace("</body></html>", "<h2>أكبر 60 خطأ</h2>" + cards), encoding="utf-8")
    summary = {"matches": matches, "shown": numbers(strokes, "shown"), "now": numbers(strokes, "now"),
               "causes": dict(Counter(s["cause"]["kind"] for s in strokes if s["wrong"])), "classes": breakdown(strokes)}
    (folder / "الكل.json").write_text(json.dumps(summary, ensure_ascii=False, indent=1), encoding="utf-8")
    return summary


def stamp(engine):
    s = engine.exe.stat() if engine.works else None
    return f"{FORMAT}:{int(s.st_mtime)}:{s.st_size}" if s else FORMAT


def run(out, engine, only=None, everything=False):
    """Diagnose the matches not diagnosed yet (all of them with `everything`); returns the folders' names."""
    out = Path(out)
    folder = out / FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    made = []
    for n, entry in sorted(ml.discover(out).items()):
        target = folder / f"{entry['info']['name']}.json"
        if only and n not in only:
            continue
        if target.exists() and not everything and not only:
            old = json.loads(target.read_text(encoding="utf-8"))
            if old.get("hash") == entry["hash"] and old.get("format") == FORMAT:
                continue
        result = diagnose(entry, engine)
        result.update(hash=entry["hash"], engine=stamp(engine))
        target.write_text(json.dumps(result, ensure_ascii=False), encoding="utf-8")
        strokes = [dict(s, name=result["name"]) for s in result["strokes"]]
        (folder / f"{result['name']}.html").write_text(
            page(f"تشخيص {result['name']}: {len(strokes)} ضربة", strokes, result["left_out"]), encoding="utf-8")
        made.append(result)
    return made, write_totals(folder)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default="MatchLogs")
    parser.add_argument("--engine", default=str(Path("x64") / "Release" / "PlatoVision.exe"))
    parser.add_argument("--matches", type=int, nargs="*")
    parser.add_argument("--all", action="store_true", help="also the matches already diagnosed")
    args = parser.parse_args(argv)
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    engine = Engine(args.engine)
    if not engine.works:
        print(f"Warning: {args.engine} is missing; causes are named from the geometry alone.", file=sys.stderr)
    made, totals = run(args.out, engine, set(args.matches) if args.matches else None, args.all)
    folder = (Path(args.out) / FOLDER).resolve()
    for r in made:
        print(f"{r['name']}: {numbers_text(numbers(r['strokes'], 'shown'))}")
        for kind, n in Counter(s["cause"]["kind"] for s in r["strokes"] if s["wrong"]).most_common():
            print(f"   {CAUSES[kind]}: {n}")
        print(f"   {folder / (r['name'] + '.html')}")
    print(f"الكل — المسجّل: {numbers_text(totals['shown'])}")
    print(f"الكل — الحالي: {numbers_text(totals['now'])}")
    print(folder / "الكل.html")
    return 0


if __name__ == "__main__":
    sys.exit(main())
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-16\astra\final_strokes.csv

```
stroke,charge,side,vertical,before_deg,after_deg,before_cue_px,after_cue_px,before_share,after_share,before_end_ok,after_end_ok,steady3
0001@29.60,0.505,-0.58,-0.01,4.36,1.47,10.1,6.0,0.45,1.00,True,True,1.0
0001@53.57,0.736,0.60,-0.01,11.32,0.86,6.2,2.0,1.00,1.00,True,True,1.0
0001@135.34,0.590,0.01,-0.01,2.60,0.40,3.5,2.1,0.96,0.96,False,False,1.0
0001@184.12,0.873,0.01,-0.01,2.72,1.50,5.8,0.2,1.00,1.00,True,True,0.8461538461538461
0001@196.84,0.612,0.01,-0.01,2.64,1.73,1.5,1.2,0.52,0.56,True,True,0.9230769230769231
0001@218.14,0.564,0.01,-0.01,0.44,0.24,2.5,0.4,1.00,1.00,True,True,1.0
0001@231.22,0.981,0.60,-0.01,90.00,0.02,22.2,0.9,0.00,0.57,None,True,0.9230769230769231
0001@252.72,0.570,0.01,-0.00,1.49,0.80,7.3,3.9,0.86,0.86,True,True,1.0
0001@266.67,0.485,0.01,-0.01,2.76,5.46,11.3,7.7,1.00,0.87,True,False,0.6923076923076923
0002@25.26,0.642,0.01,-0.01,1.11,1.72,6.7,1.3,1.00,1.00,True,True,1.0
0002@41.94,0.710,0.60,-0.01,4.60,7.27,6.1,4.8,0.60,0.32,False,False,0.46153846153846156
0002@103.99,0.687,0.01,-0.01,0.07,0.24,3.5,1.0,0.90,0.91,True,True,1.0
0002@165.73,0.560,0.01,-0.01,1.00,0.84,8.7,1.8,0.29,0.31,True,True,1.0
0002@212.27,0.511,-0.58,-0.01,3.51,1.07,3.7,2.0,0.73,1.00,True,True,0.8461538461538461
0003@48.00,0.508,0.01,-0.01,5.77,8.02,10.1,9.3,0.90,0.82,True,True,0.7692307692307693
0003@66.35,0.723,-0.58,-0.00,2.79,2.61,15.1,8.3,0.40,1.00,True,True,0.6923076923076923
0003@134.66,0.443,0.01,-0.01,5.28,4.70,5.2,1.3,0.17,0.18,None,None,1.0
0003@252.52,0.772,0.01,-0.01,0.53,0.04,0.1,0.2,1.00,1.00,True,True,1.0
0003@470.46,0.981,0.01,-0.01,21.77,24.30,10.4,14.9,0.03,0.03,False,False,1.0
0003@553.08,0.981,0.01,-0.01,14.66,11.43,4.5,4.5,0.02,0.04,True,True,1.0
0004@92.78,0.661,0.01,-0.01,0.86,1.70,7.8,1.0,0.59,1.00,True,True,0.8461538461538461
0004@179.07,0.664,0.01,-0.01,1.35,1.20,4.8,0.9,0.39,0.39,False,False,1.0
0004@238.30,0.984,0.01,-0.01,5.12,0.41,6.3,1.6,0.17,0.11,True,True,0.8461538461538461
0004@364.48,0.629,0.01,-0.01,12.84,20.51,12.2,12.8,0.09,0.06,True,True,1.0
0004@419.29,0.547,0.01,-0.01,2.17,2.68,11.6,8.3,1.00,1.00,True,True,1.0
0004@438.49,0.919,0.60,-0.01,5.62,2.95,9.3,3.5,0.35,0.49,False,True,0.6923076923076923
0004@556.79,0.879,0.01,-0.01,7.89,5.88,22.6,12.7,0.15,0.19,True,True,0.8461538461538461
0004@654.21,0.981,-0.58,-0.01,12.76,16.39,14.6,9.1,0.26,0.37,True,False,0.6923076923076923
0005@23.02,0.883,0.01,-0.01,2.14,2.62,2.1,2.6,0.62,0.30,None,None,1.0
0005@94.63,0.808,0.01,-0.01,5.22,6.55,8.6,5.1,0.67,0.52,True,True,1.0
0005@184.52,0.958,0.60,-0.01,1.97,0.61,4.5,1.3,0.23,0.23,True,True,0.8461538461538461
0005@372.49,0.700,0.01,-0.01,7.97,0.61,5.5,1.5,0.39,1.00,False,True,1.0
0005@455.21,0.831,-0.59,-0.01,2.52,21.04,6.2,10.4,0.54,0.06,True,True,0.6923076923076923
0005@706.72,0.785,0.60,-0.01,0.60,24.61,9.7,13.6,0.84,0.05,True,False,0.9230769230769231
0006@16.32,0.739,0.01,-0.01,13.13,2.34,7.2,3.5,0.09,0.79,True,True,0.5384615384615384
0006@240.74,0.772,0.01,-0.01,2.51,0.14,5.9,2.9,0.40,1.00,True,True,1.0
0007@31.70,0.469,0.01,-0.01,0.76,0.51,8.4,1.4,0.88,0.87,True,False,1.0
0007@115.90,0.515,0.01,-0.01,3.24,2.19,2.2,1.1,1.00,1.00,True,True,1.0
0007@180.34,0.879,0.01,-0.01,90.00,90.00,352.0,352.0,0.00,0.00,None,None,
0007@213.29,0.492,0.01,-0.01,0.52,3.61,6.1,0.6,1.00,0.76,True,True,1.0
0007@402.82,0.866,0.01,-0.01,2.70,2.46,3.7,2.0,1.00,1.00,True,True,0.7692307692307693
0007@417.41,0.710,-0.58,-0.01,9.80,8.19,1.9,0.9,0.20,0.30,False,True,1.0
0008@34.43,0.863,-0.58,-0.00,0.34,0.06,5.4,1.3,0.64,0.64,True,True,1.0
0008@87.60,0.961,0.60,-0.01,0.36,1.38,12.5,2.8,0.87,1.00,True,True,1.0
0008@182.91,0.762,-0.58,-0.00,4.99,1.20,11.2,1.6,0.17,0.17,True,True,0.6923076923076923
0008@318.41,0.981,0.60,-0.01,1.02,3.64,8.4,7.3,0.62,0.61,True,True,0.6923076923076923
0008@388.11,0.736,0.60,-0.01,2.37,1.70,6.2,1.7,0.56,1.00,True,True,1.0
0008@573.77,0.440,0.01,-0.01,10.14,9.94,6.1,6.0,0.08,0.11,True,True,1.0
0008@606.85,0.547,0.01,-0.01,9.57,9.47,4.2,4.2,0.12,0.12,True,True,1.0
0008@661.60,0.505,0.01,-0.01,0.80,0.90,1.3,0.4,1.00,1.00,True,True,1.0
0008@884.08,0.981,-0.58,-0.01,5.46,18.05,9.3,11.7,0.36,0.09,True,False,1.0
0008@1328.45,0.981,0.01,-0.01,0.73,3.42,18.2,14.3,1.00,0.70,False,False,0.7692307692307693
0008@1397.60,0.981,0.01,-0.01,2.52,4.11,3.0,2.0,0.58,1.00,True,True,0.6923076923076923
0008@1437.45,0.981,0.01,-0.01,10.43,9.74,12.1,7.6,0.15,0.16,False,False,1.0
0008@1495.89,0.981,0.01,-0.01,9.18,5.08,2.1,0.6,1.00,1.00,False,True,1.0
0008@1563.01,0.981,-0.58,-0.00,10.46,1.32,8.0,1.3,0.15,1.00,True,True,1.0
0008@1703.76,0.981,0.01,-0.01,0.79,0.07,6.6,0.3,1.00,1.00,True,True,0.7692307692307693
0008@1755.75,0.981,-0.58,-0.01,2.49,1.17,2.4,1.3,0.36,0.64,True,True,0.6153846153846154
0009@23.34,0.720,0.01,-0.01,1.02,13.76,5.7,0.5,0.44,0.11,True,True,0.7692307692307693
0009@69.85,0.502,0.01,-0.01,3.48,2.12,10.4,0.2,0.81,0.87,True,True,0.6923076923076923
0009@115.32,0.557,0.01,-0.00,3.66,2.74,3.2,2.3,1.00,1.00,True,True,1.0
0009@127.20,0.632,0.01,-0.01,1.50,2.49,9.9,2.5,1.00,1.00,False,False,1.0
0009@140.80,0.756,0.01,-0.01,0.74,0.14,0.7,0.2,0.55,0.53,True,False,1.0
0009@181.30,0.534,0.01,-0.01,1.54,2.14,0.8,0.1,1.00,0.97,True,False,0.5384615384615384
0009@238.08,0.544,0.01,-0.00,4.76,5.12,4.4,3.7,0.49,0.49,False,False,1.0
0011@31.00,0.440,0.01,-0.01,1.23,0.13,11.5,7.5,1.00,1.00,True,True,1.0
0011@192.26,0.590,0.01,-0.01,6.40,11.01,21.1,18.2,0.24,0.13,True,False,0.7692307692307693
0011@303.14,0.723,0.01,-0.01,2.79,1.33,9.8,7.5,1.00,1.00,True,True,0.7692307692307693
0011@413.57,0.564,0.01,-0.01,0.87,0.96,6.4,0.8,1.00,1.00,True,True,1.0
0011@432.44,0.508,0.01,-0.01,7.28,4.85,7.9,5.1,1.00,1.00,True,True,0.8461538461538461
0011@567.69,0.808,0.01,-0.01,0.18,0.07,6.3,0.9,0.93,1.00,True,True,0.8461538461538461
0011@622.61,0.981,0.01,-0.01,2.38,3.45,9.9,1.3,0.51,0.49,True,True,1.0
0012@7.39,0.603,0.01,-0.01,2.88,2.54,1.7,2.6,1.00,0.93,False,False,1.0
0012@21.96,0.981,0.01,-0.01,8.08,1.08,15.3,12.9,0.19,0.28,True,True,1.0
0012@111.23,0.840,0.01,-0.01,1.53,1.97,9.5,2.1,1.00,1.00,True,True,1.0
0012@124.93,0.577,0.01,-0.01,1.70,0.99,3.4,0.9,1.00,1.00,True,True,1.0
0012@134.71,0.814,0.01,-0.01,2.64,0.39,0.9,1.6,1.00,1.00,True,True,0.6153846153846154
0012@145.78,0.795,0.01,-0.01,0.63,0.22,5.0,1.4,0.67,0.60,False,True,1.0
0012@230.84,0.733,0.01,-0.01,3.51,4.72,1.3,0.7,0.75,0.58,True,True,1.0
0012@245.12,0.759,0.60,-0.01,4.75,0.32,2.4,1.1,0.58,0.83,False,True,0.7692307692307693
0012@261.97,0.739,0.01,-0.01,3.19,2.60,7.7,1.0,0.37,0.45,False,False,1.0
0012@1007.16,0.981,0.60,-0.01,7.98,0.44,7.0,1.7,0.11,1.00,True,True,1.0
0013@72.11,0.537,0.01,-0.01,0.13,1.04,5.6,2.1,0.49,0.49,False,True,0.9230769230769231
0013@129.71,0.560,0.01,-0.01,0.78,0.29,1.4,0.9,1.00,1.00,True,True,1.0
0013@190.22,0.808,0.01,-0.00,4.29,5.72,6.5,10.6,0.70,0.50,True,True,0.6923076923076923
0013@205.98,0.560,0.01,-0.01,6.78,0.54,7.4,0.3,0.80,1.00,True,True,1.0
0013@258.89,0.723,0.60,-0.01,10.44,1.98,4.4,1.4,0.14,0.74,False,True,1.0
0013@427.82,0.981,0.60,-0.01,14.19,1.85,10.6,3.3,0.10,0.70,True,True,1.0
0013@786.58,0.981,0.60,-0.01,3.80,2.26,1.7,1.2,0.28,0.22,None,None,1.0
0013@829.83,0.981,0.60,-0.01,18.17,6.10,10.5,1.9,0.09,0.38,True,True,1.0
0013@882.87,0.981,0.60,-0.01,14.14,7.24,9.5,10.7,0.09,0.20,True,True,1.0
0013@930.57,0.981,0.60,-0.01,8.28,0.23,7.7,2.3,0.22,1.00,True,True,0.9230769230769231
0013@977.34,0.981,-0.58,-0.00,17.88,2.10,18.3,3.6,0.20,1.00,False,True,1.0
0014@9.77,0.632,0.01,-0.01,0.29,1.67,1.1,1.1,0.43,0.43,None,None,1.0
0014@40.22,0.573,0.01,-0.01,2.24,4.94,10.6,2.9,1.00,0.62,True,True,1.0
0014@51.41,0.459,0.01,-0.01,1.58,3.02,6.1,2.6,1.00,1.00,True,True,0.7692307692307693
0014@65.74,0.420,0.00,0.04,2.07,1.43,5.3,3.6,1.00,1.00,True,True,1.0
0014@84.98,0.648,0.01,-0.01,2.05,0.71,11.4,6.5,1.00,1.00,False,True,1.0
0014@827.32,0.981,0.01,-0.01,5.30,5.36,2.4,2.4,0.24,0.24,True,True,1.0
0014@868.66,0.981,0.01,-0.00,3.59,4.10,1.4,1.2,1.00,1.00,True,True,1.0
0014@876.70,0.590,0.01,-0.01,0.45,0.63,0.9,0.3,1.00,1.00,True,True,1.0
0014@1833.47,0.981,-0.58,-0.00,0.92,5.69,8.1,3.4,0.61,0.53,True,True,1.0
0015@5.16,0.752,0.01,-0.00,4.88,2.66,2.0,0.4,1.00,1.00,True,True,0.6923076923076923
0015@12.71,0.756,0.01,-0.01,4.44,2.56,1.0,0.9,0.92,0.92,False,False,0.6923076923076923
0015@19.99,0.720,0.01,-0.01,2.33,3.56,9.3,0.7,1.00,1.00,True,True,1.0
0015@130.67,0.981,0.01,-0.01,1.87,2.60,16.7,6.2,1.00,0.28,True,False,1.0
0015@235.34,0.886,0.01,-0.01,1.05,0.15,5.3,1.6,1.00,1.00,True,True,0.7692307692307693
0015@599.59,0.981,-0.58,-0.00,9.93,0.98,6.4,1.1,0.12,0.96,True,True,1.0
0015@928.75,0.981,-0.58,-0.00,15.34,4.92,6.6,12.3,0.15,0.71,True,True,1.0
0016@6.44,0.981,0.01,-0.01,1.13,3.05,10.6,4.4,0.74,0.74,True,True,0.8461538461538461
0016@43.33,0.720,0.01,-0.01,3.11,2.01,1.5,1.6,0.47,0.57,True,True,1.0
0016@71.88,0.684,0.01,-0.00,3.59,0.69,10.6,1.2,0.85,1.00,True,True,1.0
0016@83.97,0.622,0.01,-0.01,3.65,3.51,7.5,5.2,0.82,0.83,False,False,1.0
0016@175.50,0.824,0.01,-0.01,0.66,0.93,9.1,10.9,1.00,1.00,True,True,0.8461538461538461
0016@188.36,0.661,0.01,-0.01,0.46,2.61,8.7,5.1,1.00,1.00,True,True,1.0
0016@201.11,0.736,0.01,-0.01,5.30,0.83,10.5,0.6,0.28,0.74,False,True,0.8461538461538461
0016@251.04,0.863,0.01,-0.01,2.79,0.59,10.2,15.9,1.00,1.00,True,True,0.7692307692307693
0016@264.43,0.515,-0.58,-0.01,2.39,2.72,6.8,3.2,0.56,0.56,False,False,1.0
0016@294.12,0.889,0.01,-0.01,1.80,3.99,6.4,1.0,1.00,1.00,True,False,0.8461538461538461
0016@465.16,0.677,0.01,-0.01,0.27,2.60,8.8,6.5,1.00,0.50,True,True,0.6153846153846154
0016@528.51,0.981,0.01,-0.01,0.64,0.81,13.1,1.3,0.26,0.28,True,True,1.0
0017@32.25,0.580,0.01,-0.01,2.79,0.50,11.0,4.8,0.57,0.74,False,False,0.6923076923076923
0018@43.43,0.743,0.01,-0.01,2.46,0.58,0.1,0.1,0.46,1.00,False,True,1.0
0018@155.52,0.821,0.01,-0.01,4.55,0.53,4.3,1.2,1.00,1.00,False,True,0.7692307692307693
0018@172.60,0.616,0.01,-0.01,1.45,0.64,5.4,1.0,1.00,1.00,True,True,0.8461538461538461
0018@189.83,0.433,-0.58,-0.00,8.40,5.28,6.7,7.7,0.76,0.76,True,True,0.7692307692307693
0018@207.50,0.726,0.02,-0.01,30.68,26.90,10.4,7.1,0.03,0.07,True,True,0.5384615384615384
0019@201.43,0.479,0.01,-0.00,90.00,90.00,9.3,4.1,0.00,0.00,None,None,
0019@216.70,0.537,0.01,-0.01,10.19,7.43,5.6,2.4,0.15,0.24,False,False,1.0
0019@291.83,0.981,-0.58,-0.00,18.26,2.90,6.9,2.2,0.06,0.34,True,True,0.5384615384615384
0019@381.70,0.511,0.60,-0.01,0.00,0.54,7.9,6.8,1.00,1.00,True,True,0.9230769230769231
0019@682.52,0.981,-0.58,-0.00,12.71,3.05,5.9,1.6,0.09,0.46,True,True,1.0
0019@762.42,0.981,-0.58,-0.00,25.02,1.59,38.9,14.6,0.04,0.75,False,True,0.9230769230769231
0020@40.24,0.446,0.01,-0.01,0.56,1.67,4.4,0.7,0.54,0.53,False,True,1.0
0020@138.92,0.746,0.01,-0.01,0.62,2.06,24.8,17.0,0.74,1.00,True,False,1.0
0020@269.71,0.658,0.01,-0.01,0.09,0.35,11.3,4.4,0.87,0.87,True,True,1.0
0020@373.17,0.560,0.01,-0.00,6.87,1.77,3.8,0.5,0.86,0.97,True,True,1.0
0020@387.69,0.981,0.01,-0.01,9.25,2.90,22.8,20.1,0.58,0.21,False,False,0.8461538461538461
0020@483.82,0.717,0.01,-0.01,6.63,2.47,9.3,2.2,0.32,0.79,False,True,1.0
0020@599.88,0.723,0.01,-0.01,3.13,18.27,10.1,14.4,0.19,0.07,False,False,0.6153846153846154
0020@693.48,0.981,0.01,-0.01,6.19,0.59,10.9,1.6,1.00,1.00,False,True,1.0
0021@10.91,0.905,0.01,-0.00,2.32,0.01,1.9,0.3,0.24,0.98,True,True,1.0
0021@347.16,0.798,0.01,-0.01,2.33,2.13,1.6,1.0,0.64,0.59,False,False,1.0
0021@470.39,0.583,0.01,-0.01,0.86,0.94,10.4,7.9,1.00,0.36,True,True,1.0
0021@571.64,0.853,0.01,-0.01,0.32,2.16,6.6,0.7,1.00,1.00,True,True,0.7692307692307693
0021@582.43,0.521,0.01,-0.01,1.75,1.06,6.2,2.4,1.00,1.00,True,True,1.0
0021@595.01,0.537,0.01,-0.01,0.48,0.78,7.0,3.7,1.00,1.00,True,True,1.0
0021@764.22,0.818,0.01,-0.01,3.24,3.35,6.1,4.1,1.00,1.00,True,True,0.7692307692307693
0021@1052.23,0.981,0.60,-0.01,7.91,3.49,6.9,1.2,0.29,0.66,True,True,0.7692307692307693
0022@67.53,0.981,-0.58,-0.00,83.53,85.71,43.1,40.6,0.00,0.00,True,False,1.0
0023@146.67,0.765,0.01,-0.01,2.91,2.70,10.2,2.2,0.33,0.48,True,True,1.0
0023@159.29,0.557,0.01,-0.01,2.89,0.66,5.8,2.2,0.35,0.34,True,False,1.0
0023@221.55,0.645,0.01,-0.01,10.76,0.70,21.2,7.3,0.17,1.00,False,True,0.9230769230769231
0023@339.70,0.668,0.01,-0.01,3.14,4.19,3.3,0.9,1.00,1.00,True,True,0.9230769230769231
0023@349.87,0.505,0.01,-0.00,6.11,10.77,6.1,10.3,0.69,0.74,True,True,0.5384615384615384
0023@427.40,0.583,0.01,-0.01,5.63,2.69,10.3,4.1,0.37,0.53,False,True,1.0
0023@516.99,0.925,0.01,-0.01,0.43,1.60,7.5,5.1,1.00,0.85,True,True,1.0
0023@653.91,0.981,0.60,-0.01,7.66,3.86,19.7,12.9,0.26,0.57,True,True,1.0
0023@958.33,0.834,-0.58,-0.00,10.20,14.50,8.4,9.9,0.23,0.16,True,True,0.7692307692307693
0024@65.91,0.489,-0.58,-0.01,3.39,2.08,7.5,5.2,0.39,0.38,True,True,1.0
0024@157.63,0.772,0.01,-0.01,3.47,3.19,14.6,5.5,0.54,0.62,False,False,1.0
0024@259.55,0.664,0.01,-0.00,3.22,3.10,12.7,9.1,1.00,1.00,True,True,0.9230769230769231
0024@444.38,0.619,0.01,-0.01,4.97,3.93,8.1,2.2,1.00,1.00,True,True,0.6923076923076923
0024@587.01,0.981,0.01,-0.01,11.26,1.52,8.8,2.0,0.33,0.19,True,True,0.8461538461538461
0024@673.70,0.713,0.60,-0.01,2.15,0.55,4.5,0.9,0.89,1.00,True,True,1.0
0025@35.91,0.632,0.01,-0.01,0.18,1.68,5.8,7.5,1.00,1.00,True,True,0.6153846153846154
0025@51.13,0.853,0.01,-0.01,9.78,1.99,9.8,1.6,0.31,0.13,True,True,0.5384615384615384
0025@120.20,0.466,0.01,-0.01,5.50,4.22,8.8,1.5,0.41,0.41,None,None,1.0
0025@273.19,0.981,0.60,-0.01,0.86,7.35,15.8,15.3,1.00,0.43,True,True,0.6923076923076923
0025@287.37,0.981,-0.58,-0.00,1.15,4.35,8.0,1.6,0.75,0.51,True,True,1.0
0026@96.09,0.518,0.01,-0.01,90.00,90.00,65.6,37.9,1.00,0.00,True,None,
0026@360.61,0.785,0.01,-0.01,2.95,0.81,12.8,5.2,0.46,0.66,True,True,0.8461538461538461
0026@460.15,0.720,0.01,-0.00,1.01,1.06,3.7,0.3,0.20,0.20,True,True,1.0
0026@633.73,0.981,0.01,-0.01,28.66,38.32,80.6,74.6,0.08,0.06,False,False,1.0
0026@850.30,0.625,0.01,-0.01,9.70,1.78,6.1,0.8,1.00,1.00,False,True,0.9230769230769231
0026@863.96,0.733,0.01,-0.01,1.93,0.06,6.6,5.2,1.00,1.00,True,True,0.7692307692307693
0029@34.80,0.811,0.01,-0.01,0.98,1.35,5.5,1.7,1.00,1.00,True,True,0.6923076923076923
0029@44.87,0.508,0.01,-0.01,3.11,0.70,3.1,1.8,1.00,1.00,False,True,1.0
0029@56.49,0.537,0.60,-0.01,2.46,0.49,3.2,0.4,0.83,1.00,True,True,1.0
0029@77.66,0.984,0.01,-0.01,90.00,90.00,13.6,11.0,0.00,0.00,None,None,
0029@89.78,0.984,0.60,-0.01,17.12,2.45,4.6,1.7,0.08,0.49,True,True,1.0
0029@110.69,0.981,0.01,-0.01,2.52,2.03,8.2,2.1,0.68,0.66,True,False,0.8461538461538461
0029@122.18,0.541,0.01,-0.01,3.86,5.23,8.4,1.8,0.71,0.32,True,True,1.0
0030@116.92,0.981,0.01,-0.01,4.65,0.04,1.1,0.5,0.31,1.00,True,False,1.0
0030@132.31,0.981,0.01,-0.01,3.35,2.51,23.2,12.6,0.36,0.55,True,True,1.0
0030@192.66,0.981,0.01,-0.01,0.46,1.89,5.4,1.4,0.64,1.00,True,True,0.9230769230769231
0030@289.78,0.651,0.01,-0.01,0.01,0.43,1.1,0.9,1.00,1.00,True,True,1.0
0030@391.28,0.450,0.01,-0.00,1.18,0.10,7.1,3.9,1.00,1.00,True,True,0.7692307692307693
0030@431.52,0.981,0.01,-0.01,90.00,0.34,1009.2,1.2,0.00,1.00,None,True,0.8461538461538461
0030@446.39,0.981,0.60,-0.01,20.46,0.47,11.0,2.2,0.03,0.45,True,True,0.8461538461538461
0030@489.36,0.879,0.60,-0.01,1.10,9.75,5.8,7.0,0.98,0.28,True,True,0.8461538461538461
0030@563.96,0.981,-0.58,-0.01,90.00,0.61,699.8,1.4,0.00,1.00,None,True,1.0
0030@925.03,0.981,0.60,-0.01,12.33,2.37,17.1,0.5,0.07,0.41,True,True,1.0
0031@17.55,0.912,0.01,-0.01,0.47,3.54,11.0,4.4,1.00,0.91,True,False,0.8461538461538461
0031@32.87,0.645,0.01,-0.01,7.27,1.76,8.5,1.3,0.13,0.38,True,True,0.9230769230769231
0031@132.63,0.860,0.01,-0.01,3.93,1.37,8.8,1.1,0.57,0.27,False,True,0.6153846153846154
0031@746.74,0.919,0.60,-0.01,3.32,1.12,12.3,8.0,0.72,1.00,True,True,0.8461538461538461
0031@876.17,0.981,-0.58,-0.01,90.00,90.00,946.7,946.7,0.00,0.00,None,None,
0038@114.52,0.547,0.01,-0.01,72.83,1.07,92.8,0.4,0.00,0.82,True,True,0.9230769230769231
0038@143.86,0.736,0.01,-0.01,4.14,3.94,2.3,3.1,0.39,0.41,True,True,0.6923076923076923
0038@165.78,0.857,0.01,-0.01,0.96,1.41,4.7,2.2,1.00,1.00,True,True,0.8461538461538461
0038@185.57,0.827,0.01,-0.01,1.34,3.86,7.0,10.7,1.00,1.00,True,True,0.46153846153846156
0038@217.12,0.981,0.01,-0.01,2.58,0.26,2.0,0.3,0.37,0.93,False,True,1.0
0038@236.86,0.984,0.01,-0.01,0.09,0.20,1.9,0.6,1.00,1.00,True,True,1.0
0038@304.04,0.905,0.01,-0.01,5.30,0.24,5.1,0.4,0.16,1.00,True,True,0.9230769230769231
0038@340.66,0.981,-0.58,-0.01,3.01,34.96,7.8,19.0,0.45,0.03,False,True,0.8461538461538461
0038@427.26,0.981,0.01,-0.01,22.23,1.43,13.8,0.9,0.06,0.32,False,True,0.8461538461538461
0038@446.50,0.762,0.01,-0.01,7.27,1.50,2.4,0.7,0.11,0.39,False,True,0.9230769230769231
0038@584.38,0.981,0.60,-0.01,10.74,0.69,6.3,1.2,1.00,1.00,False,True,1.0
0040@23.42,0.759,0.01,-0.01,4.47,1.14,5.5,0.7,0.33,0.59,False,True,1.0
0040@56.20,0.759,-0.58,-0.00,6.64,0.40,9.0,2.0,0.19,0.66,True,True,1.0
0040@79.65,0.981,0.01,-0.01,3.18,1.54,9.8,3.0,1.00,0.67,True,True,0.8461538461538461
0040@127.37,0.981,0.60,-0.01,2.84,0.32,5.7,2.3,0.32,1.00,False,True,1.0
0040@144.84,0.805,0.01,-0.01,0.57,0.81,4.8,0.4,1.00,1.00,True,True,0.8461538461538461
0040@158.86,0.870,0.01,-0.01,0.06,6.17,8.7,6.2,1.00,0.39,True,False,0.6153846153846154
0040@171.42,0.528,0.01,-0.01,11.03,14.78,16.1,14.9,0.15,0.13,False,False,0.7692307692307693
0040@235.31,0.772,0.60,-0.01,3.95,0.51,7.1,4.0,1.00,0.74,True,True,1.0
0040@267.00,0.981,0.60,-0.01,8.82,0.31,9.9,1.2,0.31,1.00,False,True,1.0
0040@285.02,0.981,0.60,-0.01,3.43,1.46,5.2,3.7,0.64,1.00,None,None,1.0
0040@342.89,0.981,0.60,-0.01,13.83,25.41,13.4,27.8,0.13,0.00,False,False,1.0
0040@373.17,0.981,-0.58,-0.00,1.04,3.04,4.9,3.0,0.76,0.98,True,True,1.0
0041@177.97,0.889,0.00,-0.02,0.37,0.18,1.9,0.2,1.00,1.00,True,True,1.0
0041@206.61,0.433,0.01,-0.01,0.13,0.40,0.5,0.5,0.98,0.98,True,True,1.0
0041@577.47,0.769,0.01,-0.01,1.69,1.23,3.2,0.5,1.00,1.00,True,True,1.0
0041@594.73,0.746,0.01,-0.60,0.18,0.35,0.2,0.2,1.00,1.00,True,True,1.0
0041@609.50,0.404,0.01,-0.60,1.67,1.86,3.0,1.7,1.00,1.00,True,True,1.0
0041@618.79,0.752,0.01,-0.60,0.39,0.32,0.4,0.4,1.00,1.00,True,True,1.0
0041@626.20,0.681,0.01,-0.01,2.31,2.22,0.4,0.4,0.83,0.83,False,False,1.0
0041@660.64,0.876,0.01,-0.01,3.33,1.33,21.3,17.7,0.71,1.00,False,True,1.0
0041@727.80,0.981,0.01,-0.01,0.06,4.06,31.2,20.2,0.30,0.30,True,True,0.8461538461538461
0041@894.07,0.684,0.01,-0.01,0.42,0.14,0.3,0.3,1.00,1.00,True,True,1.0
0041@913.96,0.981,0.60,-0.01,0.20,0.16,0.4,0.4,0.92,0.92,True,True,1.0
0041@924.28,0.710,0.01,-0.60,4.46,4.32,2.2,1.0,0.80,0.83,True,True,1.0
0041@946.19,0.925,0.60,-0.01,2.29,2.22,0.3,0.3,0.26,0.26,False,False,1.0
0041@1139.40,0.941,0.01,-0.01,1.15,1.36,3.6,1.7,1.00,1.00,True,True,1.0
0041@1149.39,0.528,0.01,-0.01,0.40,0.28,8.4,6.4,1.00,1.00,True,True,1.0
0041@1175.25,0.668,0.01,-0.01,4.61,4.84,2.5,2.4,1.00,1.00,True,True,1.0
0041@1185.45,0.876,0.01,-0.01,1.62,1.64,3.2,1.0,1.00,1.00,True,True,1.0
0041@1202.45,0.570,0.01,0.58,0.34,0.41,1.9,0.6,1.00,1.00,True,True,1.0
0041@1222.07,0.655,0.01,-0.01,3.73,3.71,1.4,0.3,0.25,0.25,False,False,1.0
0041@1227.48,0.479,0.01,-0.01,2.01,2.17,2.0,0.7,1.00,1.00,True,True,1.0
0041@1364.01,0.446,0.01,-0.01,0.46,0.40,2.4,0.7,1.00,1.00,True,True,1.0
0041@1377.50,0.981,0.60,-0.01,0.97,1.49,1.8,0.5,0.96,0.95,False,False,1.0
0041@1389.97,0.762,-0.58,-0.01,0.80,0.70,0.4,0.4,0.68,0.68,True,True,1.0
0041@1408.35,0.632,0.01,-0.01,2.57,2.80,0.5,0.5,0.77,0.73,False,False,1.0
0041@1416.40,0.472,0.01,-0.01,0.35,0.63,2.4,1.4,1.00,1.00,True,True,1.0
0041@1856.76,0.397,0.01,-0.01,10.34,10.23,4.6,4.5,0.20,0.20,False,False,1.0
0041@1874.44,0.981,0.01,-0.01,0.03,0.10,2.3,0.5,1.00,1.00,True,True,1.0
0041@1884.45,0.375,0.01,-0.01,0.09,0.32,2.7,0.9,1.00,1.00,True,True,1.0
0041@1955.29,0.720,0.01,-0.01,0.66,0.92,6.0,5.2,0.28,0.28,False,False,1.0
0041@1973.40,0.981,0.01,-0.01,0.01,0.15,2.1,0.4,1.00,1.00,True,True,1.0
0043@35.81,0.981,0.60,-0.01,5.35,36.73,10.9,21.5,0.33,0.10,False,True,0.9230769230769231
0043@61.93,0.981,0.01,-0.01,4.63,1.44,6.1,1.3,1.00,1.00,True,False,1.0
0043@146.13,0.866,0.01,-0.01,3.13,0.58,10.5,3.8,0.34,1.00,False,True,0.7692307692307693
0043@241.51,0.883,0.01,-0.01,8.27,11.20,9.9,14.2,0.25,0.17,False,False,0.46153846153846156
0043@262.99,0.981,0.01,-0.01,8.94,4.99,16.4,8.1,0.20,0.21,True,True,0.8461538461538461
0043@282.34,0.981,0.01,-0.01,4.34,0.95,8.4,0.7,1.00,1.00,True,True,0.8461538461538461
0043@295.79,0.577,0.01,-0.01,0.63,0.92,11.1,6.2,1.00,1.00,True,True,1.0
0043@312.26,0.590,0.01,-0.01,1.13,0.48,8.4,3.9,0.67,0.66,False,False,1.0
0043@424.40,0.531,0.01,-0.01,3.65,0.91,6.1,5.4,0.49,0.66,False,False,1.0
0043@514.75,0.684,0.01,-0.01,3.72,3.18,23.1,16.8,0.81,0.92,True,True,1.0
0043@547.47,0.616,0.60,-0.01,1.00,0.72,4.1,1.9,1.00,1.00,True,True,0.5384615384615384
0044@51.29,0.482,0.01,-0.01,4.71,12.32,2.4,7.1,0.35,0.13,False,False,0.6153846153846154
0044@73.96,0.981,0.01,-0.01,0.48,0.09,37.8,28.6,0.90,1.00,False,True,1.0
0044@131.34,0.368,-0.58,-0.01,0.18,1.14,4.5,3.0,0.87,0.85,True,False,1.0
0044@173.95,0.720,0.01,-0.01,4.81,1.10,15.6,7.0,0.18,1.00,True,True,0.5384615384615384
0045@34.61,0.814,-0.59,-0.00,1.87,5.29,8.4,1.8,1.00,0.77,True,True,1.0
0045@107.13,0.446,0.01,-0.01,5.39,2.43,35.8,30.1,1.00,1.00,False,False,0.6923076923076923
0045@214.43,0.811,0.60,-0.01,0.34,25.27,9.9,18.4,1.00,0.10,True,False,0.7692307692307693
0045@288.99,0.981,0.60,-0.01,14.36,0.34,18.8,5.7,0.14,0.49,True,True,1.0
0046@55.72,0.397,0.01,-0.01,0.66,0.57,1.9,0.4,0.94,1.00,True,True,1.0
0046@82.05,0.981,0.01,-0.01,0.72,0.50,1.7,0.2,0.73,0.86,True,True,1.0
0046@125.61,0.397,0.01,-0.01,1.25,1.50,4.6,3.5,0.92,0.91,True,True,1.0
0046@180.97,0.248,0.01,-0.01,3.17,3.17,2.5,1.2,0.60,1.00,True,True,1.0
0046@224.91,0.433,0.01,-0.01,3.40,1.36,12.7,9.0,1.00,1.00,True,True,1.0
0046@266.59,0.981,0.01,-0.01,0.92,0.38,0.4,0.4,0.91,0.86,True,True,1.0
0046@284.59,0.336,0.01,-0.00,1.63,1.56,2.3,0.8,0.85,1.00,True,True,1.0
0046@309.62,0.394,0.01,-0.01,13.47,13.51,51.6,49.8,0.02,0.11,True,True,1.0
0046@325.44,0.984,0.01,-0.01,1.77,4.51,27.1,20.6,1.00,0.42,True,True,0.6923076923076923
0047@23.52,0.407,0.01,-0.01,0.63,0.53,1.9,1.0,0.94,1.00,True,True,1.0
0047@62.34,0.981,0.01,-0.01,0.18,0.01,2.7,1.0,1.00,1.00,None,None,1.0
0047@86.46,0.397,0.01,-0.01,1.24,1.00,2.7,0.8,0.98,1.00,True,True,1.0
0047@125.86,0.401,0.01,-0.01,0.82,0.65,2.1,0.2,0.92,1.00,True,True,1.0
0047@146.30,0.505,0.01,-0.01,1.41,1.24,6.3,5.0,0.86,0.99,True,True,1.0
0047@169.74,0.981,0.01,-0.01,1.66,1.87,0.2,0.2,1.00,1.00,None,None,1.0
0047@246.26,0.981,0.01,-0.01,3.58,2.77,0.1,0.1,1.00,1.00,None,None,1.0
0047@266.62,0.440,0.01,-0.01,6.85,4.00,28.6,24.3,0.77,1.00,True,True,1.0
0047@375.02,0.805,0.01,-0.01,10.70,4.54,13.1,6.3,0.16,0.44,True,True,0.5384615384615384
```

