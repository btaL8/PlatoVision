#include "PowerAdvisor.h"
#include "LiveLearning.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr double degreesPerRadian = 180.0 / 3.14159265358979323846;
    // Room, path and cue rails of a confident entry (PowerAdvisor.h).
    constexpr float confidentDegrees = 1.0f;
    constexpr float confidentRadii = 24.5f;
    constexpr int confidentCueRails = 2;
    // The dial reads 0 or about 0.58 on recorded owner strokes.
    constexpr float spinReading = 0.15f;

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
    return entry.entered && entry.marginDegrees >= confidentDegrees &&
        entry.pathLength <= confidentRadii * ballRadius && !entry.bank && entry.cueRails <= confidentCueRails &&
        !entry.spin;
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
    const auto predictAt = [&](std::optional<float> power)
    {
        return engine_.predict(table, balls, aim, power, PredictionScope::CueAndObject, profile.get(), sideSpin, learned,
            verticalSpin);
    };
    const bool spin = std::abs(sideSpin) > spinReading || std::abs(verticalSpin) > spinReading;
    const auto entryOf = [&](const PhysicsResult& prediction, int pocket = -1)
    {
        auto entry = pocketEntry(prediction, table, pocket);
        entry.spin = spin;
        return entry;
    };
    const bool sameShot = inputs_ && *inputs_ == inputs;
    if (sameShot && current_ && *current_ == current)
        return advice_;
    if (!sameShot)
    {
        advice_ = {};
        inputs_ = inputs;
        const int count = static_cast<int>(std::lround(1.0f / step));
        advice_.samples.reserve(count);
        for (int i = 1; i <= count; ++i)
        {
            const float power = (std::min)(1.0f, i * step);
            const auto prediction = predictAt(power);
            advice_.valid = advice_.valid || (prediction.valid && !prediction.objectPath.empty());
            advice_.samples.push_back({power, entryOf(prediction)});
        }
    }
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
    // charges go into, the roomier on a tie.
    const auto now = predictAt(current);
    const auto held = entryOf(now);
    int pocket = held.entered ? held.pocket : -1;
    if (pocket < 0)
    {
        std::vector<int> counts(table.pockets.size(), 0);
        std::vector<float> room(table.pockets.size(), -1e9f);
        for (const auto& sample : advice_.samples)
            if (sample.entry.entered)
            {
                ++counts[sample.entry.pocket];
                room[sample.entry.pocket] = (std::max)(room[sample.entry.pocket], sample.entry.marginDegrees);
            }
        for (int i = 0; i < static_cast<int>(counts.size()); ++i)
            if (counts[i] > 0 && (pocket < 0 || counts[i] > counts[pocket] ||
                (counts[i] == counts[pocket] && room[i] > room[pocket])))
                pocket = i;
    }
    if (pocket < 0)
    {
        advice_.adjustAim = true;
        advice_.current = held;
        return advice_;
    }
    advice_.pocket = pocket;
    advice_.current = held.entered ? held : entryOf(now, pocket);

    const auto& samples = advice_.samples;
    const auto into = [&](std::size_t i)
    { return samples[i].entry.entered && samples[i].entry.pocket == pocket; };
    std::optional<std::size_t> best;
    for (std::size_t i = 0; i < samples.size(); ++i)
        if (into(i) && (!best || samples[i].entry.marginDegrees > samples[*best].entry.marginDegrees))
            best = i;
    if (!best)
    {
        advice_.adjustAim = true;
        return advice_;
    }
    // Among charges within 0.05 degrees of the most room, the middle one.
    const float top = samples[*best].entry.marginDegrees;
    std::vector<std::size_t> roomiest;
    for (std::size_t i = 0; i < samples.size(); ++i)
        if (into(i) && samples[i].entry.marginDegrees >= top - 0.05f)
            roomiest.push_back(i);
    // Keep the middle of the run that holds the first roomiest charge.
    std::size_t first = roomiest.front(), last = first;
    while (last + 1 < samples.size() && std::find(roomiest.begin(), roomiest.end(), last + 1) != roomiest.end())
        ++last;
    const std::size_t chosen = (first + last) / 2;
    advice_.best = samples[chosen].power;
    advice_.lowConfidence = !confidentEntry(samples[chosen].entry, table.ballRadius);
    std::size_t lo = chosen, hi = chosen;
    if (samples[chosen].entry.marginDegrees >= confidentDegrees)
    {
        while (lo > 0 && into(lo - 1) && samples[lo - 1].entry.marginDegrees >= confidentDegrees)
            --lo;
        while (hi + 1 < samples.size() && into(hi + 1) && samples[hi + 1].entry.marginDegrees >= confidentDegrees)
            ++hi;
    }
    advice_.low = samples[lo].power;
    advice_.high = samples[hi].power;
    return advice_;
}
