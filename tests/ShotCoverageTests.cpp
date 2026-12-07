#include "Test.h"

#include "ShotCoverage.h"

#include <filesystem>
#include <fstream>

namespace
{
    // A shot file with the rows ShotCoverage reads, saved on the owner's
    // turn unless `turnRow` says otherwise.
    void writeShot(const std::filesystem::path& path, float power, const std::string& spinRows, int contacts,
        const std::string& turnRow = "turn,mine,60,0,0\n")
    {
        std::ofstream out(path);
        out << "plato-live-v1\n";
        out << "shot,191,638,697,1360,18,0,0,0,0,0,-1," << power << ",1.0,0\n";
        out << turnRow;
        out << spinRows;
        for (int i = 0; i < contacts; ++i)
            out << "contact,1.5,0,0,0,-100,0,100,10\n";
    }
}

TEST(shot_coverage_bands_tip_and_charge)
{
    const auto cell = ShotCoverage::cellFor(cv::Point2f(-0.30f, 0.40f), 0.65f);
    CHECK(cell.has_value());
    CHECK(cell->side == 1);
    CHECK(cell->vertical == 2);
    CHECK(cell->power == 1);
    CHECK(ShotCoverage::describe(*cell) == "half left, follow, 50-80%");

    CHECK(ShotCoverage::cellFor(cv::Point2f(0.60f, 0.0f), 0.98f)->side == 4);
    CHECK(ShotCoverage::cellFor(cv::Point2f(0.0f, -0.5f), 0.30f)->vertical == 0);
    CHECK(ShotCoverage::cellFor(cv::Point2f(0.0f, -0.5f), 0.30f)->power == 0);
    // No cell without a tip or a charge reading.
    CHECK(!ShotCoverage::cellFor(std::nullopt, 0.5f));
    CHECK(!ShotCoverage::cellFor(cv::Point2f(0, 0), std::nullopt));
}

TEST(shot_coverage_needs_shots_from_two_sessions)
{
    ShotCoverage coverage;
    const CoverageCell centerMid{2, 1, 1};
    CHECK(coverage.nextNeeded() == centerMid);
    for (int i = 0; i < ShotCoverage::targetShots; ++i)
        coverage.add(centerMid, "a");
    // Eight shots from one session cannot be validated on a held-out session.
    CHECK(!coverage.covered(centerMid));
    coverage.add(centerMid, "b");
    CHECK(coverage.covered(centerMid));
    CHECK(coverage.coveredCells() == 1);
    // The plan moves on to the next missing condition.
    CHECK((coverage.nextNeeded() == CoverageCell{2, 1, 0}));
    CHECK(coverage.progress(centerMid) == "center, middle, 50-80%: 9/8 shots, 2/2 sessions (covered)");
    CHECK(ShotCoverage::plan().size() == 45);
}

TEST(shot_coverage_loads_saved_shots)
{
    const auto root = std::filesystem::temp_directory_path() / "platovision_coverage_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "s1");
    std::filesystem::create_directories(root / "s2");
    // Dial read on the shot.
    writeShot(root / "s1" / "1.csv", 0.6f, "spin,0\nspin_tip,-0.3,0.4,1.0\n", 1);
    // A dial reading still fresh at launch counts; a stale one does not.
    writeShot(root / "s1" / "2.csv", 0.6f, "spin,0\nspin_age,0.3,-0.3,0.4\n", 2);
    writeShot(root / "s1" / "3.csv", 0.6f, "spin,0\nspin_age,0.9,-0.3,0.4\n", 1);
    // No cushion contact, unknown charge and keypad labels are not counted.
    writeShot(root / "s2" / "1.csv", 0.6f, "spin,0\nspin_tip,-0.3,0.4,1.0\n", 0);
    writeShot(root / "s2" / "2.csv", -1.0f, "spin,0\nspin_tip,-0.3,0.4,1.0\n", 1);
    writeShot(root / "s2" / "3.csv", 0.6f, "spin,5\n", 1);
    // Files from before spin was recorded were centered shots.
    writeShot(root / "s2" / "4.csv", 0.9f, "", 1);
    // Not a shot file.
    writeShot(root / "s2" / "events.csv", 0.6f, "spin,0\nspin_tip,-0.3,0.4,1.0\n", 1);

    ShotCoverage coverage;
    coverage.load(root);
    std::filesystem::remove_all(root);
    CHECK((coverage.shots({1, 2, 1}) == 2));
    CHECK((coverage.sessions({1, 2, 1}) == 1));
    CHECK((coverage.shots({2, 1, 2}) == 1));
    int total = 0;
    for (const auto& cell : ShotCoverage::plan())
        total += coverage.shots(cell);
    CHECK(total == 3);
}

TEST(shot_coverage_counts_only_the_owners_confirmed_shots)
{
    const auto root = std::filesystem::temp_directory_path() / "platovision_coverage_turn_test";
    std::filesystem::remove_all(root);
    std::filesystem::create_directories(root / "s1");
    std::filesystem::create_directories(root / "s2");
    const std::string dial = "spin,0\nspin_tip,-0.3,0.4,1.0\n";
    writeShot(root / "s1" / "1.csv", 0.6f, dial, 1);
    // Another player's shot, an unsettled one, and one saved before the
    // turn check are not the owner's confirmed shots.
    writeShot(root / "s1" / "2.csv", 0.6f, dial, 1, "turn,other,0,60,0\n");
    writeShot(root / "s2" / "1.csv", 0.6f, dial, 1, "turn,unsettled,40,0,3\n");
    writeShot(root / "s2" / "2.csv", 0.6f, dial, 1, "");

    ShotCoverage coverage;
    coverage.load(root);
    std::filesystem::remove_all(root);
    CHECK((coverage.shots({1, 2, 1}) == 1));
    CHECK((coverage.sessions({1, 2, 1}) == 1));
}
