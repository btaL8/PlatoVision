#include "LivePhysicsCalibrator.h"

#include "TrajectoryValidator.h"
#include "SpinIndicator.h"
#include "ShotCoverage.h"
#include "MotionLog.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <deque>
#include <exception>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <locale>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <utility>
#include <variant>

namespace
{
    constexpr auto schema = "plato-live-v1";
    constexpr float degrees = 57.2957795f;
    // The stroke hides the guide line, the charge bar and the spin dial
    // 0.3-0.4 s before the cue ball moves. On the 2026-12-03 recording the
    // last still aim came 308-386 ms before the first motion, so the old
    // limits (charge 0.20 s, armed aim 0.38 s) kept 14 shots with one charge
    // reading. Replayed with these, the same recording keeps 18 shots, 16
    // with a charge. The added shots all carry a dial and a charge reading,
    // which only the player's own turn shows. Three of the four matched a
    // tracked first motion, within 0.6 degrees of the stored aim. Fourteen of
    // the 16 charge readings equal track_export's, which the travel law was
    // fitted on; for the other two, track_export started its shot 0.5-0.9 s
    // later and read no charge.
    constexpr double powerFreshSeconds = dialFreshSeconds;
    // An aim confirmed at rest arms a shot for this long; the shot is
    // detected once the ball has moved, after the stroke.
    constexpr double armSeconds = 0.60;
    // Beyond this age an aim keeps the shot only with a charge or a dial
    // reading, which only the player's own turn shows. Re-imported, the
    // 2026-12-02 20-30-08 recording gained 20 shots with an aim 0.32-0.45 s
    // old. Ten had a charge and a dial, and the eight of them that were
    // tracked matched the first motion within 1.5 degrees. The other ten had
    // neither, no rail contact, and the four tracked moved 90-180 degrees away
    // from the stored aim.
    constexpr double unconfirmedArmSeconds = 0.38;

    bool inRange(float value, float minimum, float maximum)
    {
        return std::isfinite(value) && value >= minimum && value <= maximum;
    }

    double angleFromNormal(cv::Point2f velocity, cv::Point2f normal)
    {
        const cv::Point2f tangent(std::abs(normal.y), std::abs(normal.x));
        return std::atan2(velocity.dot(tangent), std::abs(velocity.dot(normal))) * degrees;
    }

    double distanceToSegment(cv::Point2f point, cv::Point2f a, cv::Point2f b)
    {
        const auto segment = b - a;
        const float squared = segment.dot(segment);
        const float part = squared > 0.0f
            ? std::clamp((point - a).dot(segment) / squared, 0.0f, 1.0f) : 0.0f;
        return cv::norm(point - (a + segment * part));
    }

    bool safeInterval(const TableModel& table, std::span<const DetectedBall> obstacles,
        cv::Point2f a, cv::Point2f b)
    {
        for (const auto& ball : obstacles)
            if (!ball.isCueBall && distanceToSegment(ball.center, a, b) <
                    ball.radius + 1.15 * table.ballRadius)
                return false;
        for (const auto& pocket : table.pockets)
            if (distanceToSegment(pocket.center, a, b) < pocket.radius + 0.5 * table.ballRadius)
                return false;
        return true;
    }

    // Name what makes safeInterval fail, for the shot log.
    std::string obstacleOnPath(const TableModel& table, std::span<const DetectedBall> obstacles,
        cv::Point2f a, cv::Point2f b)
    {
        for (const auto& ball : obstacles)
            if (!ball.isCueBall && distanceToSegment(ball.center, a, b) <
                    ball.radius + 1.15 * table.ballRadius)
                return "an object ball";
        for (const auto& pocket : table.pockets)
        {
            const double distance = distanceToSegment(pocket.center, a, b);
            if (distance >= pocket.radius + 0.5 * table.ballRadius)
                continue;
            const auto& bounds = table.bounds;
            const float rows = (pocket.center.y - bounds.y) / (std::max)(bounds.height, 1.0f);
            const char* row = rows < 0.25f ? "top" : rows > 0.75f ? "bottom" : "middle";
            const char* side = pocket.center.x < bounds.x + 0.5f * bounds.width ? "left" : "right";
            std::ostringstream name;
            name.imbue(std::locale::classic());
            name << "the " << row << '-' << side << " pocket (" << std::fixed << std::setprecision(1)
                 << distance / table.ballRadius << " ball radii from the path; limit "
                 << (pocket.radius + 0.5 * table.ballRadius) / table.ballRadius << ")";
            return name.str();
        }
        return "an obstacle";
    }

    struct Launch
    {
        cv::Rect rect;
        TableModel table;
        DetectedBall cue;
        cv::Point2f stationaryCenter;
        DetectedAim aim;
        std::optional<float> power;
        double powerTime = 0.0;
        std::vector<DetectedBall> obstacles;
        double timestamp = 0.0;
        double aimTime = 0.0;
        double lastStationary = 0.0;
        double firstMoving = 0.0;
    };

    struct Shot
    {
        Launch launch;
        double lastMoved = 0.0;
        std::vector<MotionSample> samples;
        std::vector<ObservedCushionContact> contacts;
        bool observedRest = false;
        int spinKey = 0;
        std::optional<SpinReading> spinReading;
        // Without a reading: seconds from the last confirmed dial reading to the
        // first moving frame, or no value when the dial was not read since the
        // layout was set. Saved for diagnosis only.
        std::optional<double> dialAge;
        // The last confirmed dial setting behind dialAge, so a longer
        // freshness window can be tested on recorded shots.
        std::optional<cv::Point2f> staleTip;
        // Samples after the last certified contact. They are saved only so the
        // contact can be measured again offline and never enter a fit.
        std::vector<MotionSample> tail;
        std::optional<double> tailUntil;
        // Whose turn the player bar showed in the second before the cue ball
        // moved. Only the owner's shots are saved.
        TurnHistory::Verdict turn;
    };

    // Contacts recorded per shot. The fitting worker uses the first three.
    constexpr std::size_t maxRecordedContacts = 4;

    // Longer than the widest outgoing window MotionTracker needs (0.19 s).
    constexpr double contactTail = 0.25;

    // Keep the samples just after a contact before they are cut from the track.
    void keepTail(Shot& shot, double contactTime)
    {
        std::vector<MotionSample> tail;
        for (const auto* list : {&shot.samples, &shot.tail})
            for (const auto& point : *list)
                if (point.timestamp > contactTime && point.timestamp <= contactTime + contactTail)
                    tail.push_back(point);
        std::sort(tail.begin(), tail.end(), [](const MotionSample& a, const MotionSample& b)
            { return a.timestamp < b.timestamp; });
        tail.erase(std::unique(tail.begin(), tail.end(), [](const MotionSample& a, const MotionSample& b)
            { return a.timestamp == b.timestamp; }), tail.end());
        shot.tail = std::move(tail);
    }

    bool sameLayout(const cv::Rect& a, const cv::Rect& b)
    {
        return std::abs(a.x - b.x) <= 2 && std::abs(a.y - b.y) <= 2 &&
            std::abs(a.width - b.width) <= 2 && std::abs(a.height - b.height) <= 2;
    }

    std::string sessionId()
    {
        const auto time = std::chrono::system_clock::now().time_since_epoch();
        return std::to_string(std::chrono::duration_cast<std::chrono::microseconds>(time).count()) +
            "-" + std::to_string(std::random_device{}());
    }

    bool writeShot(const std::filesystem::path& path, const Shot& shot)
    {
        const auto& launch = shot.launch;
        const auto& rect = launch.rect;
        const auto& bounds = launch.table.bounds;
        const auto& cue = launch.cue;
        const auto start = launch.stationaryCenter;
        const auto firstEndpoint = shot.contacts.empty() ? shot.samples.back().position :
            shot.contacts.front().sample.impactPosition;
        const auto axis = firstEndpoint - start;
        const auto expected = launch.aim.direction;
        const auto temp = std::filesystem::path(path).concat(".tmp");
        std::ofstream out(temp);
        out.imbue(std::locale::classic());
        out << std::setprecision(12) << schema << '\n';
        out << "shot," << rect.x << ',' << rect.y << ',' << rect.width << ',' << rect.height
            << ',' << cue.radius << ',' << cue.center.x << ',' << cue.center.y
            << ',' << start.x << ',' << start.y << ',' << expected.x << ',' << expected.y
            << ',' << launch.power.value_or(-1.0f) << ',' << launch.timestamp
            << ',' << TrajectoryValidator::signedDirectionError(expected, axis) << '\n';
        out << "capture," << launch.aimTime << ',' << (launch.power ? launch.powerTime : -1.0)
            << ',' << launch.lastStationary << ',' << launch.firstMoving << ',' << shot.observedRest << '\n';
        out << "turn," << turnName(shot.turn.owner) << ',' << shot.turn.mine << ',' << shot.turn.other
            << ',' << shot.turn.unclear << '\n';
        out << "spin," << shot.spinKey << '\n';
        if (shot.spinReading)
            out << "spin_tip," << shot.spinReading->tip.x << ',' << shot.spinReading->tip.y
                << ',' << shot.spinReading->timestamp << '\n';
        else
        {
            out << "spin_age," << shot.dialAge.value_or(-1.0);
            if (shot.staleTip)
                out << ',' << shot.staleTip->x << ',' << shot.staleTip->y;
            out << '\n';
        }
        out << "bounds," << bounds.x << ',' << bounds.y << ',' << bounds.width << ','
            << bounds.height << '\n';
        for (const auto& pocket : launch.table.pockets)
            out << "pocket," << pocket.center.x << ',' << pocket.center.y << ','
                << pocket.radius << '\n';
        for (const auto& contact : shot.contacts)
        {
            const auto& q = contact.sample;
            out << "contact," << contact.timestamp << ',' << wallIndex(q.cushionNormal)
                << ',' << q.impactPosition.x << ',' << q.impactPosition.y << ','
                << q.incomingVelocity.x << ',' << q.incomingVelocity.y
                << ',' << q.outgoingVelocity.x << ',' << q.outgoingVelocity.y
                << ',' << angleFromNormal(q.incomingVelocity, q.cushionNormal)
                << ',' << angleFromNormal(q.outgoingVelocity, q.cushionNormal) << ','
                << contact.cushionSegment << '\n';
        }
        for (const auto& sample : shot.samples)
            out << "point," << sample.timestamp << ',' << sample.position.x << ',' << sample.position.y << '\n';
        for (const auto& sample : shot.tail)
            out << "tail_point," << sample.timestamp << ',' << sample.position.x << ',' << sample.position.y << '\n';
        out.close();
        if (!out)
            return false;
        std::error_code error;
        std::filesystem::rename(temp, path, error);
        return !error;
    }

    // Validate observed contact order and exclude tracks which turn between rails.
    // Returns why the first rejected contact, or the contact-free track, was
    // dropped. Empty when everything recorded is kept.
    std::string validatePrefix(Shot& shot)
    {
        const auto radius = shot.launch.table.ballRadius;
        auto start = shot.launch.stationaryCenter;
        double startTime = shot.launch.timestamp;
        std::size_t clean = 0;
        std::ostringstream reason;
        reason.imbue(std::locale::classic());
        reason << std::fixed << std::setprecision(1);
        for (const auto& contact : shot.contacts)
        {
            const auto end = contact.sample.impactPosition;
            const auto ray = end - start;
            const auto leg = "contact " + std::to_string(clean + 1) + ": ";
            if (cv::norm(ray) < 4.0 * radius)
            {
                reason << leg << "the leg is shorter than four ball radii";
                break;
            }
            if (!safeInterval(shot.launch.table, shot.launch.obstacles, start, end))
            {
                reason << leg << "the leg passes near "
                       << obstacleOnPath(shot.launch.table, shot.launch.obstacles, start, end);
                break;
            }
            const double turn = TrajectoryValidator::signedDirectionError(ray, contact.sample.incomingVelocity);
            if (std::abs(turn) > 3.0)
            {
                reason << leg << "the incoming direction differs from the leg by " << std::abs(turn)
                       << " degrees (limit 3)";
                break;
            }

            int support = 0;
            double bend = 0.0;
            for (const auto& sample : shot.samples)
            {
                if (sample.timestamp <= startTime + 0.025 ||
                    sample.timestamp >= contact.timestamp - 0.025)
                    continue;
                ++support;
                bend = (std::max)(bend, distanceToSegment(sample.position, start, end));
            }
            if (bend > 0.35 * radius)
            {
                reason << leg << "the track bends " << bend / radius
                       << " ball radii off the straight leg (limit 0.35)";
                break;
            }
            if (support < 3)
            {
                reason << leg << "only " << support << " samples on the leg (at least 3)";
                break;
            }

            ++clean;
            start = end;
            startTime = contact.timestamp;
        }
        if (clean < shot.contacts.size())
        {
            if (clean > 0)
                keepTail(shot, startTime);
            else
                shot.tail.clear();
            shot.contacts.resize(clean);
            shot.observedRest = false;
            // Keep just the certified prefix if the later path is ambiguous.
            std::erase_if(shot.samples, [&](const MotionSample& point)
                { return point.timestamp > startTime; });
        }

        if (shot.contacts.empty())
        {
            if (shot.samples.size() < 3)
                return reason.str();
            const auto end = shot.samples.back().position;
            const auto prefix = reason.str().empty() ? std::string("no cushion contact") : reason.str();
            reason.str({});
            if (cv::norm(end - start) < 4.0 * radius)
                reason << prefix << "; the track is shorter than four ball radii";
            else if (!safeInterval(shot.launch.table, shot.launch.obstacles, start, end))
                reason << prefix << "; the track passes near "
                       << obstacleOnPath(shot.launch.table, shot.launch.obstacles, start, end);
            else if (std::any_of(shot.samples.begin(), shot.samples.end(), [&](const MotionSample& point)
                    { return distanceToSegment(point.position, start, end) > 0.35 * radius; }))
                reason << prefix << "; the track is not straight";
            if (!reason.str().empty())
                shot.samples.clear();
            else if (prefix != "no cushion contact")
                reason << prefix;
        }

        if (shot.observedRest && !shot.samples.empty())
        {
            const auto end = shot.samples.back().position;
            const auto ray = end - start;
            const auto length = cv::norm(ray);
            const auto axis = length > 0 ? ray * static_cast<float>(1.0 / length) : cv::Point2f{};
            float furthest = 0.0f;
            for (const auto& point : shot.samples)
            {
                if (point.timestamp <= startTime)
                    continue;
                const auto progress = (point.position - start).dot(axis);
                if (progress < furthest - 0.35f * radius ||
                    distanceToSegment(point.position, start, end) > 0.35 * radius)
                {
                    shot.observedRest = false;
                    break;
                }
                furthest = (std::max)(furthest, progress);
            }
        }
        return reason.str();
    }
}

std::shared_ptr<const LivePhysicsProfile> LivePhysicsProfile::load(const std::filesystem::path& path)
{
    std::ifstream file(path);
    file.imbue(std::locale::classic());
    std::string tag;
    auto profile = std::make_shared<LivePhysicsProfile>();
    if (!(file >> tag >> profile->aspect_ >> profile->radiusFraction_) || (tag != schema && tag != "plato-profile-v2" && tag != "plato-profile-v3") ||
        !inRange(profile->aspect_, 1.75f, 2.15f) ||
        !inRange(profile->radiusFraction_, 0.01f, 0.06f))
        return {};

    const bool supportsPowerCurve = tag == "plato-profile-v3";
    profile->legacyBounds_ = tag == schema;
    for (auto& offset : profile->offsets_)
        if (!(file >> offset) || !inRange(offset, -0.01f, 0.01f))
            return {};

    while (file >> tag)
    {
        Rule r{};
        r.variesWithPower = supportsPowerCurve && tag == "power_bounce";
        if ((!r.variesWithPower && tag != "bounce") || profile->rules_.size() >= 72 ||
            !(file >> r.ordinal >> r.previous >> r.wall >> r.restitution >> r.tangential >>
                r.minAngle >> r.maxAngle >> r.minPower >> r.maxPower) ||
            r.ordinal < 1 || r.ordinal > 3 || r.wall < 0 || r.wall >= 4 ||
            (r.ordinal == 1 ? r.previous != -1 : r.previous < 0 || r.previous >= 4) ||
            !inRange(r.restitution, 0.05f, 1.0f) || !inRange(r.tangential, 0.05f, 1.0f) ||
            !inRange(r.minAngle, 0.0f, 89.0f) || !inRange(r.maxAngle, r.minAngle, 89.0f) ||
            ((r.minPower != -1.0f || r.maxPower != -1.0f) &&
                (!inRange(r.minPower, 0.0f, 1.0f) || !inRange(r.maxPower, r.minPower, 1.0f))))
            return {};
        if (r.variesWithPower && (r.minPower < 0 || r.maxPower <= r.minPower ||
            !(file >> r.highRestitution >> r.highTangential) ||
            !inRange(r.highRestitution, 0.05f, 1.0f) || !inRange(r.highTangential, 0.05f, 1.0f)))
            return {};
        profile->rules_.push_back(r);
    }
    return file.eof() && (!profile->rules_.empty() ||
        std::any_of(profile->offsets_.begin(), profile->offsets_.end(), [](float v) { return v != 0; }))
        ? profile : nullptr;
}

bool LivePhysicsProfile::matches(const cv::Rect& table, float radius) const
{
    if (table.empty())
        return false;
    const auto w = static_cast<float>(table.width);
    return std::abs(static_cast<float>(table.height) / w - aspect_) <= 0.02f * aspect_ &&
        std::abs(radius / w - radiusFraction_) <= 0.15f * radiusFraction_;
}

cv::Rect2f LivePhysicsProfile::adjustBounds(const cv::Rect2f& bounds, const cv::Rect& table) const
{
    const float w = static_cast<float>(table.width), h = static_cast<float>(table.height);
    return {bounds.x + offsets_[0] * w, bounds.y + offsets_[2] * h,
        bounds.width + (offsets_[1] - offsets_[0]) * w,
        bounds.height + (offsets_[3] - offsets_[2]) * h};
}

std::optional<cv::Point2f> LivePhysicsProfile::rebound(const cv::Point2f& reflected,
    const cv::Point2f& normal, int ordinal, const cv::Point2f& previousNormal,
    std::optional<float> power) const
{
    const auto wall = wallIndex(normal), previous = wallIndex(previousNormal);
    const auto angle = static_cast<float>(std::abs(angleFromNormal(reflected, normal)));
    for (const auto& r : rules_)
    {
        if (ordinal != r.ordinal || wall != r.wall || previous != r.previous ||
            !inRange(angle, r.minAngle, r.maxAngle) ||
            (power ? !inRange(*power, r.minPower, r.maxPower) : r.minPower != -1.0f))
            continue;

        const auto alongNormal = normal * reflected.dot(normal);
        const auto tangent = reflected - alongNormal;
        float restitution = r.restitution, tangential = r.tangential;
        if (r.variesWithPower)
        {
            const float t = (*power - r.minPower) / (r.maxPower - r.minPower);
            restitution = std::lerp(restitution, r.highRestitution, t);
            tangential = std::lerp(tangential, r.highTangential, t);
        }
        const auto adjusted = alongNormal * restitution + tangent * tangential;
        const auto length = cv::norm(adjusted);
        if (length > 0.0)
            return adjusted * static_cast<float>(1.0 / length);
    }
    return std::nullopt;
}

struct LivePhysicsCalibrator::State
{
    State(std::filesystem::path dir, std::string from)
        : directory(std::move(dir)), session(directory / "sessions" / sessionId()), source(std::move(from)),
          worker([this](std::stop_token stop) { run(stop); })
    {
    }

    ~State()
    {
        {
            std::lock_guard lock(mutex);
            worker.request_stop();
        }
        ready.notify_all();
        worker.join();
    }

    void reportCoverage(ShotCoverage& coverage, const Shot& shot) const
    {
        const auto cell = ShotCoverage::cellFor(
            shot.spinReading ? std::optional(shot.spinReading->tip) : std::nullopt, shot.launch.power);
        if (shot.contacts.empty())
            std::cout << "Coverage: not counted (no cushion contact)";
        else if (!cell)
            std::cout << "Coverage: not counted ("
                << (shot.spinReading ? "no charge reading" : "no dial reading") << ')';
        else
        {
            coverage.add(*cell, session.filename().string());
            std::cout << "Coverage: " << coverage.progress(*cell);
        }
        if (const auto next = coverage.nextNeeded())
            std::cout << " | Next: " << coverage.progress(*next);
        else
            std::cout << " | All planned conditions are covered";
        std::cout << '\n';
    }

    void run(std::stop_token stop)
    {
        try
        {
            std::filesystem::create_directories(session);
            // Shots already recorded, by tip position and charge, so each
            // saved shot can say which condition it adds to.
            ShotCoverage coverage;
            coverage.load(directory / "sessions");
            std::cout << coverage.table();
            const auto approved = directory / "approved.profile";
            std::filesystem::file_time_type lastProfileTime{};
            auto nextReload = std::chrono::steady_clock::now();
            std::uint64_t count = 0;
            // What happened to each recently popped shot, by launch time, so
            // the motion it came from can name it.
            std::deque<std::pair<double, std::string>> shotOutcomes;
            const auto remember = [&](double launch, std::string outcome)
            {
                shotOutcomes.emplace_back(launch, std::move(outcome));
                if (shotOutcomes.size() > 16)
                    shotOutcomes.pop_front();
            };
            for (;;)
            {
                std::optional<Queued> queued;
                {
                    std::unique_lock lock(mutex);
                    ready.wait_until(lock, nextReload, [&] { return stop.stop_requested() || !pending.empty(); });
                    if (!pending.empty())
                    {
                        queued = std::move(pending.front());
                        pending.pop_front();
                        ready.notify_all();
                    }
                    else if (stop.stop_requested())
                        break;
                }
                std::optional<Shot> item;
                if (queued)
                {
                    if (const auto* mark = std::get_if<MatchMark>(&*queued))
                    {
                        if (!appendMatchMark(session, *mark))
                            std::cerr << "Live calibration could not write matches.csv\n";
                    }
                    else if (auto* record = std::get_if<MotionRecord>(&*queued))
                        writeMotionRecord(*record, shotOutcomes);
                    else
                        item = std::move(std::get<Shot>(*queued));
                }
                if (item)
                {
                    const auto observed = item->contacts.size();
                    const auto reason = validatePrefix(*item);
                    const double launched = item->launch.timestamp;
                    if (!item->contacts.empty() || item->samples.size() >= 3)
                    {
                        const auto path = session / (std::to_string(++count) + ".csv");
                        if (!writeShot(path, *item))
                        {
                            std::cerr << "Live calibration could not save shot " << count << '\n';
                            remember(launched, "not saved; the shot file could not be written");
                        }
                        else
                        {
                            remember(launched, "saved " + std::to_string(count));
                            const char* source = item->spinReading ? "indicator" :
                                (item->spinKey ? "manual" : "unknown");
                            std::cout << "Saved shot " << count << " | Spin: " << source
                                << " | Key: " << item->spinKey << '\n';
                            reportCoverage(coverage, *item);
                            if (!reason.empty())
                                logEvent(launched, "shot " + std::to_string(count) + " kept " +
                                    std::to_string(item->contacts.size()) + " of " +
                                    std::to_string(observed) + " contacts; " + reason);
                        }
                    }
                    else
                    {
                        const auto text = "not saved; " +
                            (reason.empty() ? std::string("fewer than three track samples") : reason);
                        logEvent(launched, text);
                        remember(launched, text);
                    }
                }
                if (std::chrono::steady_clock::now() >= nextReload)
                {
                    std::error_code error;
                    const auto when = std::filesystem::last_write_time(approved, error);
                    if (!error && when != lastProfileTime)
                    {
                        if (auto loaded = LivePhysicsProfile::load(approved))
                        {
                            activeProfile.store(std::move(loaded));
                            lastProfileTime = when;
                        }
                    }
                    else if (error == std::errc::no_such_file_or_directory)
                    {
                        activeProfile.store(nullptr);
                        lastProfileTime = {};
                    }
                    nextReload = std::chrono::steady_clock::now() + std::chrono::seconds(2);
                }
            }
        }
        catch (const std::exception& e)
        {
            {
                std::lock_guard lock(mutex);
                workerFailed = true;
            }
            ready.notify_all();
            std::cerr << "Live calibration worker: " << e.what() << '\n';
        }
    }

    // Worker thread: append one motion to motions.csv. A recorded motion is
    // named after the shot whose launch falls inside it, unless finish()
    // already said why its shot was dropped.
    void writeMotionRecord(MotionRecord& record, const std::deque<std::pair<double, std::string>>& outcomes)
    {
        if (record.recorded && record.outcome.empty())
        {
            record.outcome = "recorded; outcome not found";
            for (auto it = outcomes.rbegin(); it != outcomes.rend(); ++it)
                if (it->first >= record.start - 1.0 && it->first <= record.end)
                {
                    record.outcome = it->second;
                    break;
                }
        }
        if (!motionLog.is_open())
        {
            std::error_code error;
            std::filesystem::create_directories(session, error);
            const bool fresh = !std::filesystem::exists(session / "motions.csv", error);
            motionLog.open(session / "motions.csv", std::ios::app);
            motionLog.imbue(std::locale::classic());
            if (fresh)
                writeMotionHeader(motionLog);
        }
        writeMotion(motionLog, record);
        motionLog.flush();
        if (!motionLog)
            std::cerr << "Live calibration could not write motions.csv\n";
    }

    // Analysis thread: what was known when a motion started. An aim or a
    // guide older than an armed aim may be (0.60 s) belongs to an earlier
    // moment of the game, not to this motion.
    void startMotion(MotionRecord& record) const
    {
        const double t = record.start;
        if (lastAim && t - lastAim->time <= armSeconds)
        {
            const double angle = std::atan2(lastAim->direction.y, lastAim->direction.x) * 180.0 / CV_PI;
            record.aimDegrees = angle < 0.0 ? angle + 360.0 : angle;
            record.aimAge = t - lastAim->time;
        }
        if (lastPower && t - lastPower->time <= powerFreshSeconds)
            record.power = lastPower->value;
        if (stableTip && t - stableTip->timestamp <= dialFreshSeconds)
        {
            record.spinX = stableTip->tip.x;
            record.spinY = stableTip->tip.y;
            record.spinSource = "dial";
        }
        else if (lastConfirmedDial)
            record.dialAge = t - *lastConfirmedDial;
        if (lastPredictionTime && t - *lastPredictionTime <= armSeconds)
        {
            record.predicted = lastPrediction;
            record.predictedAge = t - *lastPredictionTime;
        }
        record.turn = turns.verdict(t);
    }

    // Analysis thread: a shot started during the open motion replaces the
    // motion's own readings with the shot's.
    void linkShotToMotion()
    {
        auto* record = motions.current();
        if (!shot || !record || record->recorded)
            return;
        const auto& launch = shot->launch;
        record->recorded = true;
        record->turn = shot->turn;
        record->power = launch.power;
        const double angle = std::atan2(launch.aim.direction.y, launch.aim.direction.x) * 180.0 / CV_PI;
        record->aimDegrees = angle < 0.0 ? angle + 360.0 : angle;
        record->aimAge = launch.firstMoving - launch.aimTime;
        record->spinX.reset();
        record->spinY.reset();
        record->spinSource.clear();
        record->dialAge.reset();
        if (shot->spinReading)
        {
            record->spinX = shot->spinReading->tip.x;
            record->spinY = shot->spinReading->tip.y;
            record->spinSource = "dial";
        }
        else if (shot->spinKey)
        {
            record->spinX = keypadSideSpin(shot->spinKey);
            record->spinSource = "key";
        }
        else
            record->dialAge = shot->dialAge;
    }

    // Analysis thread: hand finished motions to the writer without waiting.
    void flushMotions()
    {
        while (auto record = motions.takeFinished())
        {
            if (!record->recorded && record->outcome.empty())
                record->outcome = lastNotRecorded && lastNotRecorded->first >= record->start - 0.5 &&
                        lastNotRecorded->first <= record->end + 0.05
                    ? lastNotRecorded->second
                    : "not recorded; no aim was confirmed at rest before the motion";
            std::lock_guard lock(mutex);
            if (workerFailed)
                continue;
            pending.push_back(std::move(*record));
            ready.notify_one();
        }
    }

    // A motion that will not become a shot: say why, in events.csv and in
    // the motion's row.
    void notRecorded(double time, std::string text)
    {
        logEvent(time, text);
        lastNotRecorded = std::pair(time, std::move(text));
    }

    // Explain shots that are lost or shortened, in the console and in
    // events.csv in the session directory. Called from both threads.
    void logEvent(double captureTime, const std::string& text)
    {
        std::lock_guard lock(logMutex);
        std::cout << "Shot log at capture t=" << std::fixed << std::setprecision(3) << captureTime
            << " s: " << text << '\n' << std::defaultfloat;
        if (!eventLog.is_open())
        {
            std::error_code error;
            std::filesystem::create_directories(session, error);
            const bool fresh = !std::filesystem::exists(session / "events.csv");
            eventLog.open(session / "events.csv", std::ios::app);
            eventLog.imbue(std::locale::classic());
            if (fresh)
                eventLog << "capture_time_s,event\n";
        }
        std::string field = text;
        std::replace(field.begin(), field.end(), ',', ';');
        eventLog << std::fixed << std::setprecision(3) << captureTime << ',' << field << '\n';
        eventLog.flush();
    }

    // `ended` says why the track stopped early, if it did.
    void finish(const std::string& ended = {})
    {
        if (!shot)
            return;
        if (shot->contacts.empty() && shot->samples.size() < 3)
        {
            // The worker never sees this shot; its motion says why.
            if (auto* record = motions.current(); record && record->recorded)
                record->outcome = "not saved; fewer than three track samples" +
                    (ended.empty() ? std::string() : "; " + ended);
        }
        else
        {
            // Preserve finished shots even when the writer is briefly busy.
            std::unique_lock lock(mutex);
            ready.wait(lock, [&] { return workerFailed || pending.size() < 8; });
            if (!workerFailed)
            {
                pending.push_back(std::move(*shot));
                ready.notify_one();
            }
        }
        shot.reset();
    }

    // Match marks never wait for the writer, so the analysis thread cannot
    // stall on them.
    void pushMark(std::string event, std::string detail, double time)
    {
        MatchMark mark{time, localTimeNow(), std::move(event), std::move(detail)};
        std::lock_guard lock(mutex);
        if (workerFailed)
            return;
        pending.push_back(std::move(mark));
        ready.notify_one();
    }

    void resetLaunchMotion()
    {
        launchSamples.clear();
        lastAtLaunch.reset();
    }

    std::filesystem::path directory, session;
    std::string source;
    bool matchStarted = false;
    double lastObserved = 0.0;
    std::atomic<bool> boundaryRequested{false};
    std::string endReason = "unknown"; // Guarded by mutex.
    std::optional<Launch> armed;
    struct ChargeSample { double time; float power; };
    std::deque<ChargeSample> missedCharges;
    std::optional<MotionSample> last;
    std::vector<MotionSample> launchSamples;
    std::optional<double> lastAtLaunch;
    std::optional<double> stationarySince;
    std::optional<Shot> shot;
    bool waitingForRest = false;
    std::mutex mutex;
    std::condition_variable ready;
    using Queued = std::variant<Shot, MatchMark, MotionRecord>;
    std::deque<Queued> pending;
    bool workerFailed = false;
    struct SpinRegion
    {
        cv::Rect2d bounds;
        double frameAspect;
    };
    std::atomic<std::shared_ptr<const SpinRegion>> selectedRegion;
    std::shared_ptr<const SpinRegion> lastRegion;
    SpinIndicatorHistory previewTip;
    std::optional<SpinReading> stableTip;
    std::optional<double> lastConfirmedDial;
    std::optional<cv::Point2f> lastConfirmedTip;
    std::mutex logMutex;
    std::ofstream eventLog;
    std::ofstream motionLog; // Worker thread only.
    MotionLog motions;
    struct TimedAim { cv::Point2f direction; double time; };
    struct TimedPower { float value; double time; };
    std::optional<TimedAim> lastAim;
    std::optional<TimedPower> lastPower;
    std::optional<std::pair<double, std::string>> lastNotRecorded;
    // The guide drawn for the last aim armed at rest, frozen into the next
    // motion (analysis thread).
    std::vector<PredictedEvent> lastPrediction;
    std::optional<double> lastPredictionTime;
    // The cue rested long enough to aim since it last moved.
    bool restedBeforeMove = false;
    std::atomic<int> nextSpinKey{0};
    // Player bar readings (analysis thread).
    TurnHistory turns;
    std::atomic<std::shared_ptr<const LivePhysicsProfile>> activeProfile;
    std::jthread worker;
};

LivePhysicsCalibrator::LivePhysicsCalibrator(std::filesystem::path dir, std::string source)
    : state_(std::make_unique<State>(std::move(dir), std::move(source)))
{
}

LivePhysicsCalibrator::~LivePhysicsCalibrator()
{
    auto& s = *state_;
    s.finish();
    s.motions.interrupt();
    s.flushMotions();
    if (s.matchStarted)
    {
        std::string reason;
        {
            std::lock_guard lock(s.mutex);
            reason = s.endReason;
        }
        s.pushMark("end", std::move(reason), s.lastObserved);
    }
}

namespace
{
    const char* eventKind(CollisionType type)
    {
        switch (type)
        {
        case CollisionType::Cushion: return "wall";
        case CollisionType::Ball: return "ball";
        case CollisionType::Pocket: return "pocket";
        case CollisionType::Rest: return "rest";
        case CollisionType::Bend: return "bend";
        default: return "end";
        }
    }

    // The path's start as order 0, then one event per segment end. The cue
    // path is kept as drawn: up to four rails and the leg after the fourth
    // (PhysicsEngine); after the first ball it goes on as "after". It used to stop
    // at the third rail, so the third rail's exit and the fourth rail could
    // not be compared with the measured path. The object path keeps its
    // first three events.
    void appendPredicted(std::vector<PredictedEvent>& events, const char* path,
        const std::vector<TrajectorySegment>& segments, bool cue)
    {
        if (segments.empty())
            return;
        events.push_back({path, 0, "start", -1, segments.front().start});
        int order = 0;
        for (const auto& segment : segments)
        {
            const bool wall = segment.endType == CollisionType::Cushion;
            events.push_back({path, ++order, eventKind(segment.endType),
                wall ? wallIndex(segment.contactNormal) : -1, segment.end});
            if (cue && segment.endType == CollisionType::Ball && &segment != &segments.back())
            {
                // The way on after the ball is a path of its own.
                path = "after";
                order = 0;
                cue = false;
                events.push_back({path, 0, "start", -1, segment.end});
            }
        }
    }
}

void LivePhysicsCalibrator::notePrediction(double timestamp, const PhysicsResult& prediction)
{
    auto& s = *state_;
    // observe() armed this frame's aim just before: the guide drawn for it
    // is what the player saw before the stroke. Guides drawn while the ball
    // rolls belong to no aim.
    if (!prediction.valid || prediction.cuePath.empty() || !s.armed ||
        std::abs(s.armed->aimTime - timestamp) > 1e-6)
        return;
    // clear() keeps the capacity, so steady aiming does not allocate.
    s.lastPrediction.clear();
    appendPredicted(s.lastPrediction, "cue", prediction.cuePath, true);
    appendPredicted(s.lastPrediction, "object", prediction.objectPath, false);
    s.lastPredictionTime = timestamp;
}

void LivePhysicsCalibrator::startNewMatch() noexcept
{
    state_->boundaryRequested.store(true, std::memory_order_relaxed);
}

void LivePhysicsCalibrator::setEndReason(std::string reason)
{
    std::lock_guard lock(state_->mutex);
    state_->endReason = std::move(reason);
}

int LivePhysicsCalibrator::selectSpinIndicator(cv::Rect region, cv::Size size, const cv::Mat& preview)
{
    if (size.empty() || region.empty() || region != (region & cv::Rect({}, size)))
        return 0;
    cv::Rect2d normalized(double(region.x) / size.width, double(region.y) / size.height,
        double(region.width) / size.width, double(region.height) / size.height);
    state_->selectedRegion.store(std::make_shared<State::SpinRegion>(
        State::SpinRegion{normalized, double(size.width) / size.height}));
    const auto reading = readSpinIndicator(preview, normalized, 0);
    return reading ? reading->key() : 0;
}

void LivePhysicsCalibrator::labelNextShot(int key) noexcept
{
    if (key >= 0 && key <= 9)
        state_->nextSpinKey.store(key, std::memory_order_relaxed);
}

float LivePhysicsCalibrator::previewSideSpin(double timestamp) const
{
    const int key = state_->nextSpinKey.load(std::memory_order_relaxed);
    const auto tip = state_->previewTip.latest(timestamp);
    if (tip && (!key || tip->key() == key))
        return tip->tip.x;
    return keypadSideSpin(key);
}

float LivePhysicsCalibrator::previewVerticalSpin(double timestamp) const
{
    const int key = state_->nextSpinKey.load(std::memory_order_relaxed);
    const auto tip = state_->previewTip.latest(timestamp);
    return tip && (!key || tip->key() == key) ? tip->tip.y : 0.0f;
}

const std::filesystem::path& LivePhysicsCalibrator::sessionDirectory() const
{
    return state_->session;
}

void LivePhysicsCalibrator::observeSkippedPower(double timestamp, const cv::Rect& table, float power)
{
    auto& s = *state_;
    if (!s.armed || !sameLayout(table, s.armed->rect) || !inRange(power, 0.0f, 1.0f) ||
        timestamp < s.armed->aimTime || timestamp - s.armed->aimTime > 0.38)
        return;
    while (!s.missedCharges.empty() && timestamp - s.missedCharges.front().time > 0.20)
        s.missedCharges.pop_front();
    s.missedCharges.push_back({timestamp, power});
}

void LivePhysicsCalibrator::observeTurn(double timestamp, TurnOwner owner)
{
    state_->turns.observe(timestamp, owner);
}

void LivePhysicsCalibrator::interrupt()
{
    auto& s = *state_;
    s.finish();
    s.motions.interrupt();
    s.flushMotions();
    s.missedCharges.clear();
    s.last.reset();
    s.previewTip = {};
    s.stableTip.reset();
    s.lastConfirmedDial.reset();
    s.lastConfirmedTip.reset();
    s.armed.reset();
    s.resetLaunchMotion();
    s.stationarySince.reset();
    s.waitingForRest = false;
    s.restedBeforeMove = false;
}

std::shared_ptr<const LivePhysicsProfile> LivePhysicsCalibrator::profile() const
{
    return state_->activeProfile.load();
}

void LivePhysicsCalibrator::observe(double timestamp, const cv::Rect& rect, const TableModel& table,
    const DetectedBall& cue, cv::Point2f position, std::span<const DetectedBall> balls,
    const DetectedAim& aim, std::optional<float> power, const TimedCueMotion& motion,
    const cv::Mat& frame)
{
    auto& s = *state_;
    if (!std::isfinite(timestamp) || !std::isfinite(position.x) || !std::isfinite(position.y) ||
        !table.valid || cue.radius <= 0.0f)
        return;
    if (s.last && timestamp <= s.last->timestamp)
        return;
    // Only frames with a table reach the calibrator, so a boundary pressed
    // in a menu is stamped when the next game's table appears.
    if (!s.matchStarted)
    {
        s.matchStarted = true;
        s.pushMark("start", s.source, timestamp);
    }
    if (s.boundaryRequested.exchange(false, std::memory_order_relaxed))
        s.pushMark("boundary", "key N", timestamp);
    s.lastObserved = timestamp;
    if (s.last && timestamp - s.last->timestamp > 0.20)
        interrupt();
    if (aim.valid && aim.confidence >= 0.70f)
        s.lastAim = State::TimedAim{aim.direction, timestamp};
    if (power)
        s.lastPower = State::TimedPower{*power, timestamp};
    s.linkShotToMotion();
    if (s.motions.observe(timestamp, position, motion, cue.radius, s.shot.has_value()))
        s.startMotion(*s.motions.current());
    s.linkShotToMotion();
    s.flushMotions();

    const MotionSample now{position, timestamp};
    const auto previous = std::exchange(s.last, now);
    const auto radius = cue.radius;
    const bool changed = previous && cv::norm(now.position - previous->position) > 0.16 * radius;

    if (s.shot)
    {
        auto& shot = *s.shot;
        const bool interrupted = !sameLayout(rect, shot.launch.rect) ||
            (previous && !safeInterval(shot.launch.table, shot.launch.obstacles, previous->position, position));
        if (shot.tailUntil)
        {
            // After the last recorded contact, record a short tail and then finish.
            const auto& recorded = shot.tail.empty() ? shot.samples : shot.tail;
            if (!interrupted && (recorded.empty() ||
                    cv::norm(position - recorded.back().position) > 0.04 * radius))
                shot.tail.push_back(now);
            if (interrupted || timestamp >= *shot.tailUntil)
            {
                s.finish();
                s.waitingForRest = true;
            }
            return;
        }
        if (motion.contact && wallIndex(motion.contact->sample.cushionNormal) >= 0 &&
            motion.contact->timestamp > shot.launch.timestamp &&
            (shot.contacts.empty() || motion.contact->timestamp > shot.contacts.back().timestamp))
        {
            shot.contacts.push_back(*motion.contact);
            if (shot.contacts.size() == maxRecordedContacts)
            {
                shot.tailUntil = motion.contact->timestamp + contactTail;
                return;
            }
        }
        if (interrupted || shot.samples.size() >= 720)
        {
            std::string ended;
            if (!sameLayout(rect, shot.launch.rect))
                ended = "the table layout changed";
            else if (interrupted)
                ended = "the cue reached " + obstacleOnPath(shot.launch.table,
                    shot.launch.obstacles, previous->position, position);
            if (!ended.empty())
                s.logEvent(timestamp, "track ended after " + std::to_string(shot.contacts.size()) +
                    " contacts; " + ended);
            // A ball or pocket interaction terminates the cue-only track.
            if (!shot.contacts.empty())
            {
                const double end = shot.contacts.back().timestamp;
                keepTail(shot, end);
                std::erase_if(shot.samples, [&](const MotionSample& p) { return p.timestamp > end; });
            }
            s.finish(ended);
            s.waitingForRest = true;
            return;
        }

        if (changed || motion.moving)
            shot.lastMoved = timestamp;
        if (shot.samples.empty() || cv::norm(shot.samples.back().position - position) > 0.04 * radius)
            shot.samples.push_back(now);
        if (timestamp - shot.lastMoved >= 0.30)
        {
            shot.observedRest = true;
            s.finish();
            s.stationarySince = timestamp;
        }
        return;
    }

    const auto region = s.selectedRegion.load();
    if (region != s.lastRegion || (s.armed && !sameLayout(rect, s.armed->rect)))
    {
        s.stableTip.reset();
        s.lastConfirmedDial.reset();
        s.lastConfirmedTip.reset();
        s.previewTip = {};
        s.lastRegion = region;
    }
    if (!motion.moving && !changed && !s.waitingForRest &&
        (!s.armed || cv::norm(position - s.armed->stationaryCenter) <= 0.16 * radius))
    {
        std::optional<SpinReading> reading;
        if (!region)
            reading = readTableSpinIndicator(frame, rect, timestamp);
        else if (!frame.empty() && std::abs(double(frame.cols) / frame.rows - region->frameAspect)
                < 0.01 * region->frameAspect)
            reading = readSpinIndicator(frame, region->bounds, timestamp);
        const bool confirmed = s.previewTip.observe(reading);
        // The dial can disappear just before movement. Retain the last
        // confirmed value until its launch freshness window expires.
        if (confirmed)
        {
            s.stableTip = s.previewTip.latest(timestamp);
            s.lastConfirmedDial = timestamp;
            s.lastConfirmedTip = s.stableTip ? std::optional(s.stableTip->tip) : std::nullopt;
        }
        // A partial reading behind the cue shaft can confirm a setting, but
        // a single one cannot cancel a setting read on a clear dial.
        else if (s.stableTip && (timestamp - s.stableTip->timestamp > dialFreshSeconds ||
            (reading && !(reading->partial && !s.stableTip->partial) &&
                (reading->key() != s.stableTip->key() ||
                 cv::norm(reading->tip - s.stableTip->tip) > 0.08))))
            s.stableTip.reset();
    }

    if (s.armed && (timestamp - s.armed->timestamp > armSeconds || !sameLayout(rect, s.armed->rect)))
    {
        s.armed.reset();
        s.resetLaunchMotion();
    }
    if (s.armed)
    {
        const auto travel = cv::norm(position - s.armed->stationaryCenter);
        if (travel <= 0.16 * radius)
        {
            s.lastAtLaunch = timestamp;
            s.launchSamples.clear();
            // The charge marker can remain visible while the guide is occluded.
            if (power && (!aim.valid || std::abs(TrajectoryValidator::signedDirectionError(
                s.armed->aim.direction, aim.direction)) < 0.25))
            {
                s.armed->power = power;
                s.armed->powerTime = timestamp;
            }
        }
        else if (travel > 0.22 * radius && (s.launchSamples.empty() ||
            cv::norm(s.launchSamples.back().position - position) > 0.04 * radius))
            s.launchSamples.push_back(now);
    }
    if (!s.waitingForRest && s.armed && motion.velocity &&
        cv::norm(position - s.armed->stationaryCenter) > 0.45 * radius)
    {
        if (safeInterval(s.armed->table, s.armed->obstacles, s.armed->stationaryCenter, position))
        {
            s.armed->firstMoving = s.launchSamples.empty() ? now.timestamp : s.launchSamples.front().timestamp;
            s.armed->lastStationary = s.lastAtLaunch.value_or(s.armed->aimTime);
            s.armed->timestamp = 0.5 * (s.armed->lastStationary + s.armed->firstMoving);
            // A skipped capture can contain the release setting. Only accept
            // readings between this aim and the last verified stationary cue.
            for (auto it = s.missedCharges.rbegin(); it != s.missedCharges.rend(); ++it)
            {
                if (it->time < s.armed->aimTime || it->time <= s.armed->powerTime)
                    break;
                if (it->time <= s.armed->lastStationary)
                {
                    s.armed->power = it->power;
                    s.armed->powerTime = it->time;
                    break;
                }
            }
            // The bar vanishes with the stroke before the first moving frame,
            // as the spin dial does, so a reading stays current as long as a
            // dial reading. Keep the original reading time.
            if (s.armed->powerTime > s.armed->lastStationary ||
                s.armed->firstMoving - s.armed->powerTime > powerFreshSeconds)
                s.armed->power.reset();
            s.shot = Shot{std::move(*s.armed), timestamp, std::move(s.launchSamples), {}, false,
                s.nextSpinKey.exchange(0, std::memory_order_relaxed), std::nullopt};
            const auto& launch = s.shot->launch;
            if (s.stableTip && (!s.shot->spinKey || s.shot->spinKey == s.stableTip->key()) &&
                s.stableTip->timestamp <= launch.lastStationary &&
                launch.firstMoving - s.stableTip->timestamp <= dialFreshSeconds)
            {
                s.shot->spinReading = s.stableTip;
                s.shot->spinKey = s.stableTip->key();
            }
            else if (s.lastConfirmedDial)
            {
                s.shot->dialAge = launch.firstMoving - *s.lastConfirmedDial;
                s.shot->staleTip = s.lastConfirmedTip;
            }
            s.previewTip = {};
            s.stableTip.reset();
            s.armed.reset();
            s.resetLaunchMotion();
            s.stationarySince.reset();
            s.restedBeforeMove = false;
            if (launch.firstMoving - launch.aimTime > unconfirmedArmSeconds && !launch.power &&
                !s.shot->spinReading && s.shot->spinKey == 0)
            {
                s.notRecorded(timestamp, "not recorded; the aim was confirmed more than 0.38 s before the motion "
                    "and neither the charge bar nor the spin dial was read (expected when it is not your shot)");
                s.shot.reset();
                return;
            }
            // Only the owner's shots are learned from. A badge hidden in the
            // second before the stroke, or a ring that changed in it, leaves
            // the shot unsettled.
            const auto turn = s.turns.verdict(launch.firstMoving);
            s.shot->turn = turn;
            if (turn.owner != TurnOwner::Mine)
            {
                const auto counts = " (player bar in the second before the motion: " + std::to_string(turn.mine) +
                    " mine; " + std::to_string(turn.other) + " other; " + std::to_string(turn.unclear) +
                    " without a ring)";
                s.notRecorded(timestamp, turn.owner == TurnOwner::Other
                    ? "not recorded; not your turn" + counts
                    : "not recorded; the turn is not settled" + counts);
                s.shot.reset();
            }
            return;
        }
        s.notRecorded(timestamp, "not recorded; the launch path passes near " +
            obstacleOnPath(s.armed->table, s.armed->obstacles, s.armed->stationaryCenter, position));
        s.restedBeforeMove = false;
        s.armed.reset();
        s.resetLaunchMotion();
    }

    // A shot starts only from an aim confirmed while the cue was still.
    if (motion.velocity && !s.waitingForRest && !s.armed && s.restedBeforeMove)
    {
        s.notRecorded(timestamp, "not recorded; the cue moved without a guide line confirmed at rest "
            "(expected when it is not your shot)");
        s.restedBeforeMove = false;
    }

    if (changed || motion.moving)
    {
        s.stationarySince.reset();
        return;
    }
    if (!s.stationarySince)
        s.stationarySince = timestamp;
    if (timestamp - *s.stationarySince < 0.08)
        return;
    s.waitingForRest = false;
    s.restedBeforeMove = true;
    if (aim.valid && aim.confidence >= 0.70f)
    {
        double powerTime = timestamp;
        if (!power && s.armed && s.armed->power && timestamp - s.armed->powerTime < 0.12 &&
            std::abs(TrajectoryValidator::signedDirectionError(s.armed->aim.direction,
                aim.direction)) < 0.25)
        {
            power = s.armed->power;
            powerTime = s.armed->powerTime;
        }
        if (s.armed && !s.missedCharges.empty() && sameLayout(rect, s.armed->rect) &&
            cv::norm(position - s.armed->stationaryCenter) <= 0.16 * radius &&
            std::abs(TrajectoryValidator::signedDirectionError(s.armed->aim.direction, aim.direction)) < 0.25)
        {
            const auto& sample = s.missedCharges.back();
            if (sample.time >= s.armed->aimTime && sample.time <= timestamp && timestamp - sample.time <= 0.12 &&
                (!power || sample.time > powerTime))
            {
                power = sample.power;
                powerTime = sample.time;
            }
        }
        s.missedCharges.clear();
        s.armed = Launch{rect, table, cue, position, aim, power, powerTime,
            {balls.begin(), balls.end()}, timestamp, timestamp};
        s.launchSamples.clear();
        s.lastAtLaunch = timestamp;
    }
}
