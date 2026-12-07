#include "MotionLog.h"

#include <algorithm>
#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

std::string localTimeNow()
{
    const auto now = std::chrono::system_clock::to_time_t(std::chrono::system_clock::now());
    std::tm local{};
#ifdef _WIN32
    localtime_s(&local, &now);
#else
    localtime_r(&now, &local);
#endif
    std::ostringstream text;
    text << std::put_time(&local, "%Y-%m-%dT%H:%M:%S");
    return text.str();
}

bool appendMatchMark(const std::filesystem::path& session, const MatchMark& mark)
{
    std::error_code error;
    std::filesystem::create_directories(session, error);
    const auto path = session / "matches.csv";
    const bool fresh = !std::filesystem::exists(path, error);
    std::ofstream out(path, std::ios::app);
    if (!out)
        return false;
    out.imbue(std::locale::classic());
    if (fresh)
        out << "capture_time_s,local_time,event,detail\n";
    std::string detail = mark.detail;
    std::replace(detail.begin(), detail.end(), ',', ';');
    out << std::fixed << std::setprecision(3) << mark.time << ',' << mark.localTime << ','
        << mark.event << ',' << detail << '\n';
    out.flush();
    return static_cast<bool>(out);
}

int wallIndex(cv::Point2f normal)
{
    if (normal.x == 1.0f && normal.y == 0.0f) return 0;
    if (normal.x == -1.0f && normal.y == 0.0f) return 1;
    if (normal.x == 0.0f && normal.y == 1.0f) return 2;
    if (normal.x == 0.0f && normal.y == -1.0f) return 3;
    return -1;
}

namespace
{
    template <typename T>
    void optionalField(std::ostream& out, const std::optional<T>& value)
    {
        out << ',';
        if (value)
            out << *value;
    }
}

void writeMotionHeader(std::ostream& out)
{
    out << "plato-motions-v1\n";
}

void writeMotion(std::ostream& out, const MotionRecord& m)
{
    std::string outcome = m.outcome;
    std::replace(outcome.begin(), outcome.end(), ',', ';');
    std::replace(outcome.begin(), outcome.end(), '\n', ' ');
    out << std::fixed << std::setprecision(4) << "motion," << m.id << ',' << m.start << ',' << m.end
        << ',' << std::setprecision(2) << m.radius << std::setprecision(4);
    optionalField(out, m.aimDegrees);
    optionalField(out, m.aimAge);
    optionalField(out, m.power);
    optionalField(out, m.spinX);
    optionalField(out, m.spinY);
    out << ',' << m.spinSource;
    optionalField(out, m.dialAge);
    optionalField(out, m.predictedAge);
    out << ',' << outcome << '\n';
    for (const auto& p : m.predicted)
        out << "predicted," << m.id << ',' << p.path << ',' << p.order << ',' << p.kind << ',' << p.wall
            << ',' << std::setprecision(2) << p.point.x << ',' << p.point.y << std::setprecision(4) << '\n';
    for (const auto& s : m.path)
        out << "point," << m.id << ',' << s.timestamp << ',' << std::setprecision(2) << s.position.x << ','
            << s.position.y << std::setprecision(4) << '\n';
    for (const auto& w : m.walls)
        out << "wall," << m.id << ',' << w.order << ',' << w.wall << ',' << w.time << ','
            << std::setprecision(2) << w.point.x << ',' << w.point.y << std::setprecision(4) << '\n';
    if (m.turn)
        out << "turn," << m.id << ',' << turnName(m.turn->owner) << ',' << m.turn->mine << ','
            << m.turn->other << ',' << m.turn->unclear << '\n';
    out << std::defaultfloat;
}

bool MotionLog::observe(double timestamp, cv::Point2f position, const TimedCueMotion& motion, float radius,
    bool shotActive)
{
    // While the cue ball is lost the detector can report another ball, for
    // one frame or many (2026-12-04_14-51-48: object ball 10, 18.9 radii
    // from the resting cue ball, also after gaps of 0.25 s). A sample that
    // far is held. It counts once it was reachable in time and the next
    // sample moves on from it, as a fast ball between sparse frames does: a
    // ball that stays where it is never does, and a next sample nearer the
    // last accepted point than the held one shows a detour (97.9 s).
    const MotionSample now{position, timestamp};
    const auto reach = [&](const MotionSample& from, const MotionSample& to)
    {
        return maxSpeedRadii * radius * (to.timestamp - from.timestamp) + 2.0 * radius;
    };
    const bool jump = previous_ && cv::norm(position - previous_->position) > jumpRadii * radius;
    bool confirmed = false;
    if (candidate_ && previous_)
    {
        const double hop = cv::norm(position - candidate_->position);
        confirmed = hop > 0.2 * radius && hop <= reach(*candidate_, now) &&
            cv::norm(candidate_->position - previous_->position) <= reach(*previous_, *candidate_) &&
            cv::norm(position - previous_->position) >= hop;
    }
    if (jump && !confirmed)
    {
        candidate_ = now;
        noteContact(motion.contact);
        settle(timestamp, false, shotActive);
        return false;
    }
    bool started = false;
    if (confirmed)
        started = advance(*candidate_, true, radius, shotActive, std::nullopt);
    candidate_.reset();
    // For a few frames after a jump to another ball the tracker's fit still
    // holds the jump and calls the still cue ball moving, so only a step of
    // the accepted position starts a motion. The tracker's velocity keeps a
    // slow ball's motion open.
    const bool moved = previous_ && cv::norm(position - previous_->position) > 0.16 * radius;
    const bool moving = moved || (open_ && motion.velocity.has_value());
    return advance(now, moving, radius, shotActive, motion.contact) || started;
}

bool MotionLog::advance(const MotionSample& sample, bool moving, float radius, bool shotActive,
    const std::optional<ObservedCushionContact>& contact)
{
    previous_ = sample;
    if (!open_)
    {
        if (!moving)
            return false;
        open_ = MotionRecord{};
        open_->id = nextId_++;
        open_->start = sample.timestamp;
        open_->end = sample.timestamp;
        open_->radius = radius;
        open_->path.push_back(sample);
        lastMoving_ = sample.timestamp;
        stillSince_.reset();
        return true;
    }
    auto& record = *open_;
    if (record.path.size() < maxPoints && cv::norm(sample.position - record.path.back().position) > 0.04 * radius)
        record.path.push_back(sample);
    noteContact(contact);
    settle(sample.timestamp, moving, shotActive);
    return false;
}

void MotionLog::noteContact(const std::optional<ObservedCushionContact>& contact)
{
    if (!open_ || !contact)
        return;
    auto& walls = open_->walls;
    const int wall = wallIndex(contact->sample.cushionNormal);
    if (wall >= 0 && (walls.empty() || contact->timestamp > walls.back().time))
        walls.push_back({static_cast<int>(walls.size()) + 1, wall, contact->timestamp,
            contact->sample.impactPosition});
}

void MotionLog::settle(double timestamp, bool moving, bool shotActive)
{
    if (!open_)
        return;
    if (moving)
    {
        lastMoving_ = timestamp;
        stillSince_.reset();
        return;
    }
    if (!stillSince_)
        stillSince_ = timestamp;
    if (timestamp - *stillSince_ >= stillSeconds && !shotActive)
        close();
}

// The last accepted position stays: after a gap the first sample can be
// another ball, and a cue ball that really moved meanwhile is found again by
// the jump rule once it moves on.
void MotionLog::interrupt()
{
    close();
    candidate_.reset();
    stillSince_.reset();
}

void MotionLog::close()
{
    if (!open_)
        return;
    open_->end = lastMoving_;
    finished_.push_back(std::move(*open_));
    open_.reset();
}

std::optional<MotionRecord> MotionLog::takeFinished()
{
    if (finished_.empty())
        return std::nullopt;
    auto record = std::move(finished_.front());
    finished_.pop_front();
    return record;
}
