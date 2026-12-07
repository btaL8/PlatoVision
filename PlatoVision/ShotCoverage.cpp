#include "ShotCoverage.h"

#include "SpinIndicator.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <fstream>
#include <sstream>

namespace
{
    const char* sideNames[] = {"full left", "half left", "center", "half right", "full right"};
    const char* verticalNames[] = {"draw", "middle", "follow"};
    const char* powerNames[] = {"<50%", "50-80%", ">=80%"};

    std::vector<double> numbers(const std::string& line)
    {
        std::vector<double> values;
        std::stringstream stream(line);
        std::string field;
        std::getline(stream, field, ',');
        while (std::getline(stream, field, ','))
        {
            try { values.push_back(std::stod(field)); }
            catch (...) { values.push_back(-1.0e9); }
        }
        return values;
    }

    // Mirrors tools/tests/shot_data.py: the dial tip, or a dial reading still
    // under the fresh window, or a centered tip in files from before spin was
    // recorded. Keypad labels give a region, not a tip, and are not counted.
    struct StoredShot
    {
        std::optional<cv::Point2f> tip;
        std::optional<float> power;
        int contacts = 0;
    };

    std::optional<StoredShot> readShot(const std::filesystem::path& path)
    {
        std::ifstream in(path);
        std::string line;
        if (!std::getline(in, line) || line.rfind("plato-live-v1", 0) != 0)
            return std::nullopt;
        StoredShot shot;
        bool spinRow = false, mine = false;
        std::optional<cv::Point2f> stale;
        double age = -1.0;
        while (std::getline(in, line))
        {
            const auto kind = line.substr(0, line.find(','));
            const auto v = numbers(line);
            // Only shots saved on the owner's confirmed turn are fitted.
            if (kind == "turn")
                mine = line.rfind("turn,mine,", 0) == 0;
            else if (kind == "shot" && v.size() >= 13 && v[11] >= 0.0 && v[11] <= 1.0)
                shot.power = static_cast<float>(v[11]);
            else if (kind == "contact")
                ++shot.contacts;
            else if (kind == "spin")
                spinRow = true;
            else if (kind == "spin_tip" && v.size() >= 2)
                shot.tip = cv::Point2f(float(v[0]), float(v[1]));
            else if (kind == "spin_age" && !v.empty())
            {
                age = v[0];
                if (v.size() >= 3)
                    stale = cv::Point2f(float(v[1]), float(v[2]));
            }
        }
        if (!mine)
            return std::nullopt;
        if (!shot.tip && stale && age >= 0.0 && age <= dialFreshSeconds)
            shot.tip = stale;
        if (!shot.tip && !spinRow)
            shot.tip = cv::Point2f(0.0f, 0.0f);
        return shot;
    }
}

std::optional<CoverageCell> ShotCoverage::cellFor(std::optional<cv::Point2f> tip, std::optional<float> power)
{
    if (!tip || !power || !std::isfinite(tip->x) || !std::isfinite(tip->y) ||
        !std::isfinite(*power) || *power < 0.0f || *power > 1.0f)
        return std::nullopt;
    CoverageCell cell;
    const float x = tip->x, y = tip->y;
    cell.side = x < -0.45f ? 0 : x < -0.15f ? 1 : x < 0.15f ? 2 : x < 0.45f ? 3 : 4;
    cell.vertical = y < -0.15f ? 0 : y < 0.15f ? 1 : 2;
    cell.power = *power < 0.5f ? 0 : *power < 0.8f ? 1 : 2;
    return cell;
}

std::string ShotCoverage::describe(const CoverageCell& cell)
{
    return std::string(sideNames[cell.side]) + ", " + verticalNames[cell.vertical] + ", " +
        powerNames[cell.power];
}

int ShotCoverage::index(const CoverageCell& cell)
{
    return (cell.vertical * sides + cell.side) * powers + cell.power;
}

void ShotCoverage::load(const std::filesystem::path& sessionsDirectory)
{
    std::error_code error;
    for (const auto& session : std::filesystem::directory_iterator(sessionsDirectory, error))
    {
        if (!session.is_directory())
            continue;
        for (const auto& file : std::filesystem::directory_iterator(session.path(), error))
        {
            const auto stem = file.path().stem().string();
            if (file.path().extension() != ".csv" || stem.empty() ||
                !std::all_of(stem.begin(), stem.end(), [](unsigned char c) { return std::isdigit(c); }))
                continue;
            const auto shot = readShot(file.path());
            if (!shot || shot->contacts == 0)
                continue;
            if (const auto cell = cellFor(shot->tip, shot->power))
                add(*cell, session.path().filename().string());
        }
    }
}

void ShotCoverage::add(const CoverageCell& cell, const std::string& session)
{
    ++shots_[index(cell)];
    sessions_[index(cell)].insert(session);
}

int ShotCoverage::shots(const CoverageCell& cell) const
{
    return shots_[index(cell)];
}

int ShotCoverage::sessions(const CoverageCell& cell) const
{
    return static_cast<int>(sessions_[index(cell)].size());
}

bool ShotCoverage::covered(const CoverageCell& cell) const
{
    return shots(cell) >= targetShots && sessions(cell) >= targetSessions;
}

int ShotCoverage::coveredCells() const
{
    int count = 0;
    for (const auto& cell : plan())
        count += covered(cell);
    return count;
}

const std::vector<CoverageCell>& ShotCoverage::plan()
{
    // Most useful first (tools/RecordingPlan.md): the charge range for
    // centered shots, then spin strength, follow and draw, and spin at lower
    // charge. The rest follow in table order.
    static const std::vector<CoverageCell> order = []
    {
        std::vector<CoverageCell> cells = {
            {2, 1, 1}, {2, 1, 0},             // Center at 50-80% and below 50%.
            {1, 1, 2}, {3, 1, 2},             // Half left and right, full charge.
            {2, 2, 2}, {2, 0, 2},             // Follow and draw, full charge.
            {0, 1, 1}, {4, 1, 1},             // Full side spin at 50-80%.
            {1, 1, 1}, {3, 1, 1},             // Half side spin at 50-80%.
            {2, 2, 1}, {2, 0, 1},             // Follow and draw at 50-80%.
            {0, 2, 2}, {4, 2, 2}, {0, 0, 2}, {4, 0, 2}, // Side with follow or draw.
        };
        for (int vertical = 0; vertical < verticals; ++vertical)
            for (int side = 0; side < sides; ++side)
                for (int power = powers - 1; power >= 0; --power)
                {
                    const CoverageCell cell{side, vertical, power};
                    if (std::find(cells.begin(), cells.end(), cell) == cells.end())
                        cells.push_back(cell);
                }
        return cells;
    }();
    return order;
}

std::optional<CoverageCell> ShotCoverage::nextNeeded() const
{
    for (const auto& cell : plan())
        if (!covered(cell))
            return cell;
    return std::nullopt;
}

std::string ShotCoverage::progress(const CoverageCell& cell) const
{
    std::ostringstream out;
    out << describe(cell) << ": " << shots(cell) << '/' << targetShots << " shots, "
        << sessions(cell) << '/' << targetSessions << " sessions";
    if (covered(cell))
        out << " (covered)";
    return out.str();
}

std::string ShotCoverage::table() const
{
    std::ostringstream out;
    out << "Shot coverage (shots/sessions; " << targetShots << '/' << targetSessions << " covers a cell)\n";
    out << "  tip                      <50%   50-80%    >=80%\n";
    for (int vertical = 0; vertical < verticals; ++vertical)
        for (int side = 0; side < sides; ++side)
        {
            std::string label = std::string(sideNames[side]) + ", " + verticalNames[vertical];
            label.resize(22, ' ');
            out << "  " << label;
            for (int power = 0; power < powers; ++power)
            {
                const CoverageCell cell{side, vertical, power};
                std::string value = std::to_string(shots(cell)) + '/' + std::to_string(sessions(cell));
                out << std::string(value.size() < 9 ? 9 - value.size() : 1, ' ') << value;
            }
            out << '\n';
        }
    out << "  " << coveredCells() << " of " << plan().size() << " cells covered";
    if (const auto next = nextNeeded())
        out << "; next: " << describe(*next);
    out << '\n';
    return out.str();
}
