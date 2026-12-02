#pragma once

// Counts the recorded rebound shots by tip position and charge, so the
// player can see during training which shot conditions still need shots.
// A rebound model can be validated only where shots were recorded; see
// tools/RecordingPlan.md and tools/tests/data_coverage.py, which use the
// same cells.

#include <opencv2/core.hpp>

#include <array>
#include <filesystem>
#include <optional>
#include <set>
#include <string>
#include <vector>

struct CoverageCell
{
    int side = 2;     // 0 full left, 1 half left, 2 center, 3 half right, 4 full right.
    int vertical = 1; // 0 draw, 1 middle, 2 follow.
    int power = 2;    // 0 below 50%, 1 50-80%, 2 80% and above.

    auto operator<=>(const CoverageCell&) const = default;
};

class ShotCoverage
{
public:
    static constexpr int targetShots = 8;
    static constexpr int targetSessions = 2;
    static constexpr int sides = 5, verticals = 3, powers = 3;

    // The cell of a shot with a dial tip (ball radii, right and up positive)
    // and a charge from 0 to 1; no cell without both.
    static std::optional<CoverageCell> cellFor(std::optional<cv::Point2f> tip, std::optional<float> power);
    static std::string describe(const CoverageCell& cell);

    // Adds every saved shot under sessions/ that has a cushion contact.
    void load(const std::filesystem::path& sessionsDirectory);
    void add(const CoverageCell& cell, const std::string& session);

    int shots(const CoverageCell& cell) const;
    int sessions(const CoverageCell& cell) const;
    bool covered(const CoverageCell& cell) const;
    int coveredCells() const;

    // The first cell of the recording plan that is not covered yet.
    std::optional<CoverageCell> nextNeeded() const;
    // "half left, follow, 50-80%: 3/8 shots, 1/2 sessions".
    std::string progress(const CoverageCell& cell) const;
    std::string table() const;

    // The recording plan order: the most useful missing conditions first.
    static const std::vector<CoverageCell>& plan();

private:
    static int index(const CoverageCell& cell);
    std::array<int, sides * verticals * powers> shots_{};
    std::array<std::set<std::string>, sides * verticals * powers> sessions_{};
};
