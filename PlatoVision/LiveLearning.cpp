#include "LiveLearning.h"

#include "ReboundCalibration.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace
{
    constexpr double degreesPerRadian = 180.0 / 3.14159265358979323846;

    // Learning. A cell's correction is the median of its last law errors,
    // shrunk toward zero while it has few: n / (n + shrinkContacts) of it.
    constexpr std::size_t keptErrors = 40;
    constexpr std::size_t minContacts = 3;
    constexpr double shrinkContacts = 4.0;
    constexpr double maxOffsetDegrees = 6.0;
    // A correction is judged on the last contacts it met before learning
    // from them; with this many, it must do at least as well as the law.
    constexpr std::size_t judgedContacts = 12;
    constexpr std::size_t minJudged = 5;
    // A larger law error is a mismeasured contact, not the law.
    constexpr double outlierDegrees = 12.0;
    // Side spin that moved the law's angle less than this did nothing.
    constexpr double spinDegrees = 0.3;

    // Shots. A moving cue ball that stays still this long has stopped.
    constexpr double stopSeconds = 0.25;
    // The last aim counts as the shot's if it was this recent.
    constexpr double aimFreshSeconds = 1.0;
    // The charge bar empties at release: the last reading this recent counts.
    constexpr double powerFreshSeconds = 2.0;
    // A shot starts once the ball is this many radii from where it started and
    // its last few positions move every frame along a nearly straight line:
    // aim jitter, the stick passing the ball and the detector hopping between
    // nearby objects move the measured center less, or zigzag.
    constexpr double announceRadii = 3.0;
    constexpr std::size_t straightFrames = 4;
    constexpr double straightness = 0.8;
    constexpr double minStepRadii = 0.3;
    // Faster than any shot (table heights a second): a measured position that
    // far from the last is another object the detector took for the cue ball.
    constexpr double maxSpeed = 6.0;
    // A heading change this large, held for two frames and not a rail's
    // mirror, is a ball contact.
    constexpr double ballTurnDegrees = 12.0;
    constexpr double ballTurnMinSpeed = 0.3;
    // A turn this close to a rail's mirror, this near the rail the ball was
    // heading for, is that rail's rebound arriving before the tracker fits it.
    constexpr double railMirrorDegrees = 25.0;
    constexpr double railMirrorReach = 0.25;
    // The first reported contact is the first rail when the ball arrived
    // within this angle of the line from its start.
    constexpr double firstRailDegrees = 5.0;

    cv::Point2f unit(cv::Point2f v)
    {
        const float length = static_cast<float>(cv::norm(v));
        return length > 1e-6f ? v * (1.0f / length) : cv::Point2f{};
    }

    double turnDegrees(cv::Point2f a, cv::Point2f b)
    {
        return std::acos(std::clamp(double(a.dot(b)), -1.0, 1.0)) * degreesPerRadian;
    }

    const char* railName(cv::Point2f n)
    {
        if (std::abs(n.x) >= std::abs(n.y))
            return n.x > 0.0f ? "left" : "right";
        return n.y > 0.0f ? "top" : "bottom";
    }

    // Whether turning from heading `before` to `after` at `position` is the
    // mirror off the rail `before` was heading for, with that rail near.
    bool railMirror(cv::Point2f before, cv::Point2f after, cv::Point2f position, const cv::Rect2f& lines, double reach)
    {
        const float toX = before.x > 0.0f ? lines.x + lines.width - position.x : position.x - lines.x;
        const float toY = before.y > 0.0f ? lines.y + lines.height - position.y : position.y - lines.y;
        return (toX < reach && turnDegrees(after, {-before.x, before.y}) < railMirrorDegrees)
            || (toY < reach && turnDegrees(after, {before.x, -before.y}) < railMirrorDegrees);
    }

    double median(std::vector<float> values)
    {
        const auto middle = values.begin() + values.size() / 2;
        std::nth_element(values.begin(), middle, values.end());
        if (values.size() % 2)
            return *middle;
        return 0.5 * (*middle + *std::max_element(values.begin(), middle));
    }
}

// Outgoing angle from the rail normal, positive when the ball keeps going the
// way it came along the rail, negative when it turns back.
double ReboundLearning::signedOut(cv::Point2f out, cv::Point2f normal, cv::Point2f in)
{
    const cv::Point2f t(normal.y, -normal.x);
    const double along = out.dot(t) * (in.dot(t) >= 0.0f ? 1.0 : -1.0);
    return std::atan2(along, std::max(1e-6, double(out.dot(normal)))) * degreesPerRadian;
}

double ReboundLearning::incomingAngle(cv::Point2f in, cv::Point2f normal)
{
    const cv::Point2f t(normal.y, -normal.x);
    return std::atan2(std::abs(in.dot(t)), std::abs(in.dot(normal))) * degreesPerRadian;
}

ReboundLearning::Spin ReboundLearning::spinOf(cv::Point2f beforeSpin, cv::Point2f afterSpin,
    cv::Point2f normal, cv::Point2f incoming)
{
    const double moved = signedOut(afterSpin, normal, incoming) - signedOut(beforeSpin, normal, incoming);
    return moved > spinDegrees ? Spin::Runs : moved < -spinDegrees ? Spin::Checks : Spin::None;
}

double ReboundLearning::Cell::candidate() const
{
    const std::size_t n = errors.size();
    if (n < minContacts)
        return 0.0;
    const double shrunk = median({errors.begin(), errors.end()}) * n / (n + shrinkContacts);
    return std::clamp(shrunk, -maxOffsetDegrees, maxOffsetDegrees);
}

bool ReboundLearning::Cell::trusted() const
{
    if (errors.size() < minContacts)
        return false;
    if (judged.size() < minJudged)
        return true;
    double law = 0.0, learned = 0.0;
    for (const auto& j : judged)
        law += j[0], learned += j[1];
    return learned <= law;
}

ReboundLearning::Key ReboundLearning::fineKey(const Contact& c)
{
    const int band = c.angleIn < 15.0 ? 0 : c.angleIn < 35.0 ? 1 : c.angleIn < 50.0 ? 2 : 3;
    const int side = std::abs(c.normal.x) >= std::abs(c.normal.y) ? 0 : 1;
    return {std::min(c.index, 2), side, band, static_cast<int>(c.spin)};
}

ReboundLearning::Key ReboundLearning::coarseKey(const Contact& c)
{
    return {std::min(c.index, 2), 9, 9, static_cast<int>(c.spin)};
}

const ReboundLearning::Cell* ReboundLearning::find(const Key& key) const
{
    const auto it = cells_.find(key);
    return it == cells_.end() ? nullptr : &it->second;
}

double ReboundLearning::offset(const Contact& contact) const
{
    for (const auto& key : {fineKey(contact), coarseKey(contact)})
        if (const auto* cell = find(key); cell && cell->trusted())
            return cell->candidate();
    return 0.0;
}

cv::Point2f ReboundLearning::apply(cv::Point2f beforeSpin, cv::Point2f afterSpin, cv::Point2f normal,
    cv::Point2f incoming, int index) const
{
    if (cells_.empty())
        return afterSpin;
    const Contact contact{index, normal, incomingAngle(incoming, normal),
        spinOf(beforeSpin, afterSpin, normal, incoming)};
    const double degrees = offset(contact);
    if (degrees == 0.0)
        return afterSpin;
    const double angle = std::clamp(signedOut(afterSpin, normal, incoming) + degrees, -85.0, 85.0) / degreesPerRadian;
    const cv::Point2f t(normal.y, -normal.x);
    const float along = incoming.dot(t) >= 0.0f ? 1.0f : -1.0f;
    return normal * static_cast<float>(std::cos(angle)) + t * (along * static_cast<float>(std::sin(angle)));
}

double ReboundLearning::learn(const Contact& contact, double error)
{
    ++revision_;
    const double met = offset(contact);
    for (const auto& key : {fineKey(contact), coarseKey(contact)})
    {
        auto& cell = cells_[key];
        // Judge what this cell would have drawn before it learns the contact.
        if (cell.errors.size() >= minContacts)
        {
            cell.judged.push_back({static_cast<float>(std::abs(error)),
                static_cast<float>(std::abs(error - cell.candidate()))});
            if (cell.judged.size() > judgedContacts)
                cell.judged.pop_front();
        }
        cell.errors.push_back(static_cast<float>(error));
        if (cell.errors.size() > keptErrors)
            cell.errors.pop_front();
    }
    return met;
}

int ReboundLearning::activeCells() const
{
    int active = 0;
    for (const auto& [key, cell] : cells_)
        active += key[1] != 9 && cell.trusted() && cell.candidate() != 0.0;
    return active;
}

struct LiveShotLearner::State
{
    ReboundLearning rebounds;
    LiveLearningView view;
    double lawSum = 0.0, learnedSum = 0.0;

    struct Aim
    {
        cv::Rect table;
        double time = 0.0;
        std::optional<float> power;
        float spin = 0.0f, vertical = 0.0f;
    };
    std::optional<Aim> aim;
    std::optional<float> lastPower;
    double lastPowerTime = -1e9;
    // Player bar readings: only the owner's shots are learned from.
    TurnHistory turns;

    struct Shot
    {
        bool started = false;
        double start = 0.0;
        cv::Rect table;
        cv::Rect2f lines;
        float radius = 0.0f;
        std::optional<float> power;
        float spin = 0.0f, vertical = 0.0f;
        cv::Point2f origin, last;
        double lastTime = 0.0;
        std::vector<cv::Point2f> recent;
        // A position too far from `last`: kept until the next frame says
        // whether the ball really went there.
        std::optional<cv::Point2f> candidate;
        double candidateTime = 0.0;
        double travelled = 0.0;
        double lastMoving = 0.0;
        std::optional<cv::Point2f> heading;
        // A turn seen once, confirmed as a ball if the next frame holds it.
        std::optional<cv::Point2f> turn;
        bool afterBall = false;
        // Whether the first contact the tracker reported was the ball's first
        // rail; when it was not, no contact of the shot has its true number.
        bool firstRailSeen = true;
        int contacts = 0;
        std::optional<double> lastContact;
        ReboundCalibration::ReboundState rebound;
        cv::Point2f firstNormal;
        // Whose turn the second before the ball moved showed.
        TurnOwner owner = TurnOwner::Unknown;
    };
    std::optional<Shot> shot;

    void endShot()
    {
        shot.reset();
        view.moving = false;
        view.speed = 0.0;
    }

    void contact(Shot& s, const ObservedCushionContact& observed, double h)
    {
        const auto& sample = observed.sample;
        s.lastContact = observed.timestamp;
        const int k = s.contacts++;
        const cv::Point2f n = sample.cushionNormal;
        const auto in = unit(sample.incomingVelocity), out = unit(sample.outgoingVelocity);
        if (k == 0)
        {
            s.firstNormal = n;
            // A ball that came straight from where it started arrives along
            // the line from there. One that did not met a rail (or a ball)
            // the tracker missed, often at full charge.
            s.firstRailSeen = turnDegrees(unit(sample.impactPosition - s.origin), in) <= firstRailDegrees;
        }
        // The engine's rebound for this contact: cushion friction before the
        // cue ball meets a ball, a mirror and the side-spin turn after it.
        cv::Point2f beforeSpin, law;
        if (!s.afterBall)
        {
            const auto cue = ReboundCalibration::cueRebound(in, n, s.spin, s.rebound);
            beforeSpin = cue.withoutSpin;
            law = cue.direction;
            if (k == 0)
            {
                beforeSpin = ReboundCalibration::followAtFirstRail(beforeSpin, in, n, s.spin, s.vertical, s.power);
                law = ReboundCalibration::followAtFirstRail(law, in, n, s.spin, s.vertical, s.power);
            }
        }
        else
        {
            const cv::Point2f mirror = in - n * (2.0f * in.dot(n));
            beforeSpin = ReboundCalibration::adjustDirection(mirror, n, k, &s.firstNormal, s.power, s.rebound, s.spin);
            law = ReboundCalibration::applySideSpin(beforeSpin, n, s.spin, k);
        }
        const double measured = ReboundLearning::signedOut(out, n, in);
        const double lawOut = ReboundLearning::signedOut(law, n, in);
        const double speedIn = cv::norm(sample.incomingVelocity) / h;
        // The heading after a rail is the rebound's, not a turn by a ball.
        s.heading = out;
        s.turn.reset();

        const ReboundLearning::Contact c{k, n, ReboundLearning::incomingAngle(in, n),
            ReboundLearning::spinOf(beforeSpin, law, n, in)};
        double met = rebounds.offset(c);
        const double error = measured - lawOut;
        if (s.owner == TurnOwner::Mine && !s.afterBall && s.firstRailSeen && std::abs(error) <= outlierDegrees)
        {
            met = rebounds.learn(c, error);
            lawSum += std::abs(error);
            learnedSum += std::abs(error - met);
            ++view.learnedContacts;
            view.lawError = lawSum / view.learnedContacts;
            view.learnedError = learnedSum / view.learnedContacts;
            view.activeCells = rebounds.activeCells();
        }
        view.lastContact = LiveLearningView::ContactRow{k, railName(n), c.angleIn, measured, lawOut, lawOut + met,
            speedIn > 1e-6 ? cv::norm(sample.outgoingVelocity) / h / speedIn : 0.0, s.afterBall, !s.firstRailSeen};
        view.contactsThisShot = s.contacts;
    }
};

LiveShotLearner::LiveShotLearner() : state_(std::make_unique<State>()) {}
LiveShotLearner::~LiveShotLearner() = default;

const ReboundLearning& LiveShotLearner::rebounds() const { return state_->rebounds; }
const LiveLearningView& LiveShotLearner::view() const { return state_->view; }

void LiveShotLearner::reset()
{
    auto& s = *state_;
    s.rebounds.reset();
    s.lawSum = s.learnedSum = 0.0;
    s.view = {};
    s.shot.reset();
    s.turns.clear();
}

void LiveShotLearner::observe(const LiveAnalysisStats& stats, std::optional<std::chrono::microseconds> mediaTime)
{
    auto& s = *state_;
    if (!mediaTime)
        return;
    const double now = std::chrono::duration<double>(*mediaTime).count();
    s.turns.observe(now, stats.turn);
    if (stats.tableRect.empty())
    {
        s.endShot();
        s.aim.reset();
        return;
    }
    const double h = stats.tableRect.height;
    if (stats.shotPower)
    {
        s.lastPower = stats.shotPower;
        s.lastPowerTime = now;
    }
    const auto recentPower = [&]
        { return now - s.lastPowerTime <= powerFreshSeconds ? s.lastPower : std::nullopt; };

    if (!s.shot && stats.predictionValid)
    {
        s.aim = State::Aim{stats.tableRect, now, stats.shotPower ? stats.shotPower : recentPower(), stats.previewSideSpin,
            stats.previewVerticalSpin};
        s.view.power = s.aim->power;
        s.view.spin = s.aim->spin;
    }

    const bool moving = stats.motion.moving && stats.measuredCue;
    if (moving)
    {
        const auto position = *stats.measuredCue;
        if (!s.shot)
        {
            State::Shot shot;
            shot.start = now;
            shot.table = stats.tableRect;
            shot.lines = ReboundCalibration::contactBounds(stats.tableRect).measured;
            shot.radius = stats.cueRadius;
            shot.origin = shot.last = position;
            shot.recent = {position};
            shot.lastTime = now;
            shot.owner = s.turns.verdict(now).owner;
            if (s.aim && s.aim->table == stats.tableRect && now - s.aim->time <= aimFreshSeconds)
            {
                shot.power = s.aim->power;
                shot.spin = s.aim->spin;
                shot.vertical = s.aim->vertical;
            }
            if (!shot.power)
                shot.power = recentPower();
            s.shot = std::move(shot);
        }
        auto& shot = *s.shot;
        // The detector now and then takes another object for the cue ball
        // for a few frames. A position no shot could reach since the last one
        // waits; it replaces the last only when the next frame agrees with it
        // and has moved, which a still object never does.
        const auto reach = [&](double seconds) { return maxSpeed * h * std::max(0.0, seconds) + 2.0 * shot.radius; };
        bool accepted = cv::norm(position - shot.last) <= reach(now - shot.lastTime);
        bool jumped = false;
        if (!accepted && shot.candidate)
        {
            const double hop = cv::norm(position - *shot.candidate);
            jumped = accepted = hop <= reach(now - shot.candidateTime) && hop > 0.2 * shot.radius;
        }
        if (!accepted)
        {
            shot.candidate = position;
            shot.candidateTime = now;
        }
        else
        {
            if (!jumped)
                shot.travelled += cv::norm(position - shot.last);
            else
                shot.origin = position, shot.recent.clear();
            shot.recent.push_back(position);
            if (shot.recent.size() > straightFrames)
                shot.recent.erase(shot.recent.begin());
            if (!shot.started && shot.recent.size() == straightFrames)
            {
                // A rolling ball moves every frame; one hop and then stillness
                // is the detector, however straight.
                double path = 0.0, shortest = 1e9;
                for (std::size_t i = 1; i < shot.recent.size(); ++i)
                {
                    const double step = cv::norm(shot.recent[i] - shot.recent[i - 1]);
                    path += step;
                    shortest = std::min(shortest, step);
                }
                const double net = cv::norm(shot.recent.back() - shot.recent.front());
                if (shortest > minStepRadii * shot.radius && net >= straightness * path
                    && cv::norm(position - shot.origin) > announceRadii * shot.radius)
                {
                    shot.started = true;
                    ++s.view.shot;
                    s.view.moving = true;
                    s.view.power = shot.power;
                    s.view.spin = shot.spin;
                    s.view.afterBall = false;
                    s.view.turn = shot.owner;
                    s.view.contactsThisShot = 0;
                    s.view.lastContact.reset();
                }
            }
            shot.candidate.reset();
            shot.last = position;
            shot.lastTime = now;
            shot.lastMoving = now;
            if (shot.started)
                s.view.travelled = shot.travelled / h;

            // The tracker's velocity right after a jump still carries the
            // false position; the heading waits for a clean frame.
            if (stats.motion.velocity && !jumped)
            {
                const auto velocity = *stats.motion.velocity;
                const double speed = cv::norm(velocity) / h;
                if (shot.started)
                    s.view.speed = speed;
                // A turn away from the rails, held for two frames, is another
                // ball: after it the shot's spin no longer describes the cue
                // ball's rebounds, so they are not learned from.
                const auto heading = unit(velocity);
                const auto& b = shot.lines;
                const float clear = std::min({position.x - b.x, b.x + b.width - position.x,
                    position.y - b.y, b.y + b.height - position.y});
                bool turning = false;
                if (shot.heading && !shot.afterBall && speed > ballTurnMinSpeed && clear > 2.5f * shot.radius)
                {
                    if (turnDegrees(heading, *shot.heading) > ballTurnDegrees
                        && !railMirror(*shot.heading, heading, position, b, railMirrorReach * h))
                    {
                        turning = true;
                        if (shot.turn && turnDegrees(heading, *shot.turn) < ballTurnDegrees)
                        {
                            shot.afterBall = true;
                            if (shot.started)
                                s.view.afterBall = true;
                            shot.turn.reset();
                        }
                        else
                            shot.turn = heading;
                    }
                }
                if (!turning)
                    shot.turn.reset();
                if (speed > ballTurnMinSpeed && (!turning || shot.afterBall))
                    shot.heading = heading;
            }
        }
    }

    if (s.shot && stats.motion.contact &&
        (!s.shot->lastContact || stats.motion.contact->timestamp > *s.shot->lastContact))
    {
        // Contacts of a movement that never became a shot are not learned.
        if (s.shot->started)
            s.contact(*s.shot, *stats.motion.contact, h);
        else
            s.shot->lastContact = stats.motion.contact->timestamp;
    }

    if (s.shot && !moving && now - s.shot->lastMoving > stopSeconds)
        s.endShot();
}
