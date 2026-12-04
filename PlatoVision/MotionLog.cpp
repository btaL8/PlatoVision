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
    out << std::defaultfloat;
}

bool MotionLog::observe(double timestamp, cv::Point2f position, const TimedCueMotion& motion, float radius,
    bool shotActive)
{
    const bool moved = previous_ && cv::norm(position - previous_->position) > 0.16 * radius;
    const bool moving = motion.moving || moved;
    previous_ = MotionSample{position, timestamp};
    if (!open_)
    {
        if (!moving)
            return false;
        open_ = MotionRecord{};
        open_->id = nextId_++;
        open_->start = timestamp;
        open_->end = timestamp;
        open_->radius = radius;
        open_->path.push_back({position, timestamp});
        lastMoving_ = timestamp;
        stillSince_.reset();
        return true;
    }
    auto& record = *open_;
    if (record.path.size() < maxPoints && cv::norm(position - record.path.back().position) > 0.04 * radius)
        record.path.push_back({position, timestamp});
    if (motion.contact)
    {
        const int wall = wallIndex(motion.contact->sample.cushionNormal);
        if (wall >= 0 && (record.walls.empty() || motion.contact->timestamp > record.walls.back().time))
            record.walls.push_back({static_cast<int>(record.walls.size()) + 1, wall, motion.contact->timestamp,
                motion.contact->sample.impactPosition});
    }
    if (moving)
    {
        lastMoving_ = timestamp;
        stillSince_.reset();
        return false;
    }
    if (!stillSince_)
        stillSince_ = timestamp;
    if (timestamp - *stillSince_ >= stillSeconds && !shotActive)
        close();
    return false;
}

void MotionLog::interrupt()
{
    close();
    previous_.reset();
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
