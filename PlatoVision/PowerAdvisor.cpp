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
    // in degrees, a ball's center in pixels of the reference table (246
    // tracked strokes; one sigma).
    constexpr double aimSlip = 0.045;
    constexpr float ballSlip = 0.35f;
    constexpr float fingerSlip = 0.01f;     // how far off a charge is pulled; not measured
    // The same for the line now drawn, since the aim and the balls are read
    // from their rims. The charge also stands for what the launch differs at
    // the same charge (0.2 %), so it slips at a full pull too.
    constexpr double lineAimSlip = 0.035;
    constexpr float lineChargeSlip = 0.0030f, lineBallSlip = 0.2f;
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
    constexpr double sameLineDegrees = 8.0;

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
        // The charge now held, or the full pull the line is drawn for before
        // the bar is pulled, with every reading a little off.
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
                    cv::Point2f(slip.x, slip.y) * (side * lineBallSlip * table.ballRadius / 20.4f);
                const auto slipped = predictAt(current.value_or(fullCharge) + side * slip.charge * lineChargeSlip,
                    side * slip.aim * lineAimSlip, placed);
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
