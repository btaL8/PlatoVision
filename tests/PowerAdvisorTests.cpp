#include "Test.h"
#include "TestTable.h"
#include "LiveLearning.h"
#include "LivePhysicsCalibrator.h"
#include "PowerAdvisor.h"
#include "TableGeometry.h"

#include <filesystem>
#include <fstream>
#include <memory>

namespace
{
    using testing::referencePockets;
    using testing::referenceRect;

    constexpr float radius = 19.5f;

    TableModel referenceTable()
    {
        return TableGeometry{}.build(referenceRect(), referencePockets(), radius);
    }

    DetectedBall ball(cv::Point2f center, bool cue = false)
    {
        DetectedBall b;
        b.center = center;
        b.radius = radius;
        b.confidence = 1.0f;
        b.isCueBall = cue;
        return b;
    }

    DetectedAim aimAlong(cv::Point2f start, cv::Point2f direction)
    {
        DetectedAim aim;
        aim.start = start;
        aim.direction = direction * (1.0f / static_cast<float>(cv::norm(direction)));
        aim.end = start + aim.direction * 200.0f;
        aim.confidence = 1.0f;
        aim.valid = true;
        return aim;
    }

    cv::Point2f unit(cv::Point2f v)
    {
        return v * (1.0f / static_cast<float>(cv::norm(v)));
    }

    // The top-right pocket: index 1 of the reference layout.
    constexpr int topRight = 1;

    // A straight pot into the top-right pocket: the cue ball `behind` pixels
    // behind a struck ball `ahead` pixels from the pocket's center.
    struct StraightPot
    {
        std::vector<DetectedBall> balls;
        DetectedAim aim;
    };

    StraightPot straightPot(float ahead, float behind)
    {
        const auto pocket = referencePockets()[topRight].center;
        // Along the corner's diagonal: steeper lines meet the long rail's jaw.
        const cv::Point2f way = unit({-1.0f, 1.0f});
        const cv::Point2f object = pocket + way * ahead;
        const cv::Point2f cue = object + way * (2.0f * radius + behind);
        return {{ball(cue, true), ball(object)}, aimAlong(cue, -way)};
    }
}

TEST(pocket_entry_measures_the_margin_left_inside_the_pocket)
{
    // A struck ball whose last leg passes 25 px from the pocket's center
    // keeps the pocket's radius less 25 px from the jaws' limit.
    const auto table = referenceTable();
    const auto& pocket = table.pockets[topRight];
    const cv::Point2f way = unit({0.62f, -1.0f});
    const cv::Point2f across(-way.y, way.x);
    const cv::Point2f start = pocket.center - way * 300.0f + across * 25.0f;
    PhysicsResult prediction;
    prediction.valid = true;
    prediction.cuePath.push_back({start - way * 200.0f, start - way * 2.0f * radius, CollisionType::Ball, {}});
    prediction.objectPath.push_back({start, start + way * 280.0f, CollisionType::Pocket, {}});
    const auto entry = pocketEntry(prediction, table);
    CHECK(entry.pocket == topRight);
    CHECK(entry.entered);
    CHECK_NEAR(std::abs(entry.offset), 25.0f, 0.5f);
    CHECK_NEAR(entry.marginPixels, pocket.radius - 25.0f, 0.5f);
    CHECK_NEAR(entry.marginDegrees, std::atan2(pocket.radius - 25.0f, 280.0f) * 180.0 / CV_PI, 0.3);
    CHECK(cv::norm(entry.mouth - (pocket.center + across * entry.offset)) < 0.5);
    CHECK(!entry.bank);
    CHECK(entry.cueRails == 0);
}

TEST(pocket_entry_of_a_path_that_misses_reports_how_far_outside_it_passes)
{
    const auto table = referenceTable();
    const auto& pocket = table.pockets[topRight];
    const cv::Point2f way = unit({0.62f, -1.0f});
    const cv::Point2f across(-way.y, way.x);
    const cv::Point2f start = pocket.center - way * 300.0f + across * 60.0f;
    PhysicsResult prediction;
    prediction.valid = true;
    prediction.objectPath.push_back({start, start + way * 340.0f, CollisionType::Cushion, {}});
    const auto entry = pocketEntry(prediction, table, topRight);
    CHECK(entry.pocket == topRight);
    CHECK(!entry.entered);
    CHECK_NEAR(std::abs(entry.offset), 60.0f, 0.5f);
    CHECK(entry.marginPixels < 0.0f);
}

TEST(an_entry_is_confident_only_where_the_recorded_strokes_mostly_went_in)
{
    // Owner strokes of MatchLogs قيم-0001..0037 drawn into a pocket went in
    // 61 of 83 times with at least 1 degree to spare, a struck-ball path of
    // at most 500 px (24.5 radii of 20.4 px), no rail before the pocket and
    // at most two cue rails before the contact; 11 of 51 otherwise.
    PocketEntry entry;
    entry.pocket = 1;
    entry.entered = true;
    entry.marginDegrees = 2.0f;
    entry.pathLength = 20.0f * radius;
    CHECK(confidentEntry(entry, radius));
    auto thin = entry;
    thin.marginDegrees = 0.8f;
    CHECK(!confidentEntry(thin, radius));
    auto far = entry;
    far.pathLength = 25.0f * radius;
    CHECK(!confidentEntry(far, radius));
    auto bank = entry;
    bank.bank = true;
    CHECK(!confidentEntry(bank, radius));
    auto kick = entry;
    kick.cueRails = 3;
    CHECK(!confidentEntry(kick, radius));
    auto missed = entry;
    missed.entered = false;
    CHECK(!confidentEntry(missed, radius));
    // Lines drawn into a pocket with side spin on the dial went in 5 of 22
    // times in MatchLogs قيم-0001..0025, without spin 54 of 91.
    auto spun = entry;
    spun.spin = true;
    CHECK(!confidentEntry(spun, radius));
}

TEST(power_advice_with_spin_on_the_dial_is_low_confidence)
{
    // On a table whose game lines are unknown: the older laws drew spin badly.
    auto table = referenceTable();
    table.gameLines = {};
    const auto shot = straightPot(260.0f, 150.0f);
    PowerAdvisor advisor;
    const auto& advice = advisor.advise(table, shot.balls, shot.aim, 0.5f, nullptr, 0.58f);
    CHECK(advice.valid);
    CHECK(advice.current.spin);
    CHECK(advice.adjustAim || advice.lowConfidence);
    const auto& plain = advisor.advise(table, shot.balls, shot.aim, 0.5f);
    CHECK(!plain.current.spin);
    CHECK(!plain.lowConfidence);
}

TEST(power_advice_marks_a_straight_pot_with_its_best_charge_and_a_range)
{
    const auto table = referenceTable();
    const auto shot = straightPot(260.0f, 150.0f);
    PowerAdvisor advisor;
    const auto& advice = advisor.advise(table, shot.balls, shot.aim, 0.5f);
    CHECK(advice.valid);
    CHECK(advice.pocket == topRight);
    CHECK(!advice.adjustAim);
    CHECK(advice.best.has_value());
    CHECK(advice.low <= *advice.best && *advice.best <= advice.high);
    CHECK(advice.high - advice.low >= 0.2f);
    CHECK(!advice.lowConfidence);
    CHECK(advice.current.pocket == topRight && advice.current.entered);
}

TEST(power_advice_leaves_out_charges_that_stop_the_struck_ball_short)
{
    // 830 px from the pocket: a light charge leaves the struck ball short.
    const auto table = referenceTable();
    const auto shot = straightPot(830.0f, 30.0f);
    PowerAdvisor advisor;
    const auto& advice = advisor.advise(table, shot.balls, shot.aim, std::nullopt);
    CHECK(advice.valid);
    CHECK(!advice.samples.empty());
    CHECK(!advice.samples.front().entry.entered);
    CHECK(advice.samples.back().entry.entered);
    CHECK(advice.best.has_value());
    CHECK(advice.low > advice.samples.front().power);
}

TEST(power_advice_asks_to_adjust_the_aim_when_no_charge_pots)
{
    // Straight into the side rail, far from any pocket: every charge sends
    // the struck ball back and forth across the table.
    const auto table = referenceTable();
    const cv::Point2f object(500.0f, 1000.0f), cue(700.0f, 1000.0f);
    PowerAdvisor advisor;
    const auto& advice = advisor.advise(table, {ball(cue, true), ball(object)}, aimAlong(cue, {-1.0f, 0.0f}), 0.6f);
    CHECK(advice.valid);
    CHECK(advice.adjustAim);
    CHECK(!advice.best.has_value());
}

namespace
{
    // How often the struck ball goes into `pocket` when the aim and the
    // charge come out a little off, worked out apart from the advisor.
    double sharePotted(const TableModel& table, const StraightPot& shot, float charge, int pocket, float chargeSlip)
    {
        int in = 0, all = 0;
        for (const float degrees : {-0.07f, -0.035f, 0.0f, 0.035f, 0.07f})
            for (const float slip : {-1.0f, -0.5f, 0.0f, 0.5f, 1.0f})
            {
                const double a = degrees * CV_PI / 180.0;
                const auto d = shot.aim.direction;
                const cv::Point2f way(static_cast<float>(d.x * std::cos(a) - d.y * std::sin(a)),
                    static_cast<float>(d.x * std::sin(a) + d.y * std::cos(a)));
                const float p = charge >= PowerAdvisor::fullCharge ? charge
                    : (std::min)(charge + slip * chargeSlip, PowerAdvisor::fullCharge);
                const auto r = PhysicsEngine{}.predict(table, shot.balls, aimAlong(shot.aim.start, way), p,
                    PredictionScope::CueAndObject);
                const auto entry = pocketEntry(r, table, pocket);
                in += entry.entered;
                ++all;
            }
        return static_cast<double>(in) / all;
    }

    // Off the left rail into a ball that stands before the top-right pocket.
    StraightPot bankPot(float y)
    {
        const cv::Point2f cue(520.0f, y), object(700.0f, 900.0f);
        return {{ball(cue, true), ball(object)}, aimAlong(cue, {-1.0f, -0.42f})};
    }
}

TEST(power_advice_tells_a_safe_entry_from_one_that_hangs_on_the_last_tenth_of_a_degree)
{
    const auto table = referenceTable();
    PowerAdvisor advisor;
    const auto safe = straightPot(260.0f, 150.0f);
    CHECK(advisor.advise(table, safe.balls, safe.aim, 0.5f).current.chance >= 0.95f);
    // The same pot aimed off until the struck ball just grazes the jaw.
    auto graze = safe;
    float least = 1.0f, most = 0.0f;
    bool between = false;
    for (float degrees = 0.0f; degrees < 4.0f; degrees += 0.05f)
    {
        const double a = degrees * CV_PI / 180.0;
        const auto d = safe.aim.direction;
        graze.aim = aimAlong(safe.aim.start, {static_cast<float>(d.x * std::cos(a) - d.y * std::sin(a)),
            static_cast<float>(d.x * std::sin(a) + d.y * std::cos(a))});
        const auto& advice = advisor.advise(table, graze.balls, graze.aim, 0.5f);
        if (!advice.valid || advice.pocket != topRight)
            continue;
        least = (std::min)(least, advice.current.chance);
        most = (std::max)(most, advice.current.chance);
        if (advice.current.chance > 0.2f && advice.current.chance < 0.6f)
        {
            between = true;
            CHECK(!confidentEntry(advice.current, radius));
        }
    }
    CHECK(between && least < 0.2f && most > 0.95f);
}

TEST(power_advice_tells_a_line_that_holds_from_one_the_next_step_turns)
{
    const auto table = referenceTable();
    PowerAdvisor advisor;
    // Near and straight: every slip of the readings keeps the line.
    const auto near = straightPot(260.0f, 150.0f);
    CHECK(advisor.advise(table, near.balls, near.aim, 0.5f).steady >= 0.95f);
    // After a rail the share is what playing the slipped readings gives, also
    // where no charge puts the ball into a pocket.
    float least = 1.0f;
    bool withoutPocket = false;
    for (float y = 1000.0f; y <= 1500.0f; y += 2.5f)
    {
        const auto shot = bankPot(y);
        PowerAdvisor fresh;
        const auto& advice = fresh.advise(table, shot.balls, shot.aim, 0.6f);
        if (!advice.valid)
            continue;
        CHECK(advice.steady >= 0.0f && advice.steady <= 1.0f);
        least = (std::min)(least, advice.steady);
        withoutPocket = withoutPocket || advice.adjustAim;
    }
    CHECK(least < PowerAdvisor::holds);
    CHECK(withoutPocket);
}

// قيم-0048, stroke 15: full pull, two rails. A launch 0.3 % apart sends the
// struck ball another way; the line drawn was 7 degrees off.
// قيم-0015, 599.59 s: full pull, side spin, three rails, and nothing moves it.
TEST(power_advice_marks_a_full_pull_that_hangs_on_one_step)
{
    const auto table = recordedTable();
    PowerAdvisor advisor;
    const cv::Point2f sensitive(578.82f, 876.68f), safe(234.28f, 791.89f);
    CHECK(advisor.advise(table, {ball(sensitive, true), ball({843.3f, 1117.78f}), ball({429.8f, 1186.8f}),
        ball({602.06f, 1001.55f}), ball({627.06f, 751.1f}), ball({374.02f, 1616.49f}), ball({675.3f, 703.57f}),
        ball({230.67f, 974.43f}), ball({787.01f, 1370.42f})}, aimAlong(sensitive, {-0.823915f, -0.566714f}),
        PowerAdvisor::fullCharge, nullptr, 0.0091f, nullptr, -0.0063f).steady < PowerAdvisor::holds);
    CHECK(advisor.advise(table, {ball(safe, true), ball({515.89f, 907.38f})},
        aimAlong(safe, {0.998381f, -0.056875f}), PowerAdvisor::fullCharge, nullptr, -0.5803f, nullptr, -0.0047f).steady
        >= PowerAdvisor::holdsAgain);
}

TEST(power_advice_after_a_rail_holds_when_the_aim_and_the_charge_slip)
{
    const auto table = referenceTable();
    int confident = 0;
    for (float y = 1000.0f; y <= 1500.0f; y += 2.5f)
    {
        const auto shot = bankPot(y);
        PowerAdvisor advisor;
        const auto& advice = advisor.advise(table, shot.balls, shot.aim, 0.6f);
        if (!advice.valid || !advice.best || advice.lowConfidence)
            continue;
        ++confident;
        CHECK(sharePotted(table, shot, *advice.best, advice.pocket, 0.02f) >= 0.5);
    }
    CHECK(confident >= 3);
}

TEST(power_advice_compares_only_charges_the_bar_can_give)
{
    const auto table = referenceTable();
    const auto shot = straightPot(260.0f, 150.0f);
    PowerAdvisor advisor;
    const auto& advice = advisor.advise(table, shot.balls, shot.aim, 0.5f);
    CHECK_NEAR(advice.samples.back().power, 0.9805, 0.0001);
    for (std::size_t i = 1; i < advice.samples.size(); ++i)
        CHECK(advice.samples[i].power > advice.samples[i - 1].power);
}

TEST(power_advice_stays_while_the_aim_only_trembles)
{
    const auto table = referenceTable();
    const auto shot = bankPot(1200.0f);
    PowerAdvisor advisor;
    const auto first = advisor.advise(table, shot.balls, shot.aim, 0.6f);
    for (const float degrees : {0.01f, -0.015f, 0.02f, -0.02f, 0.005f})
    {
        const double a = degrees * CV_PI / 180.0;
        const auto d = shot.aim.direction;
        const auto& now = advisor.advise(table, shot.balls, aimAlong(shot.aim.start,
            {static_cast<float>(d.x * std::cos(a) - d.y * std::sin(a)), static_cast<float>(d.x * std::sin(a) + d.y * std::cos(a))}), 0.6f);
        CHECK(now.samples.size() == first.samples.size());
        for (std::size_t i = 0; i < now.samples.size(); ++i)
            CHECK(now.samples[i].chance == first.samples[i].chance);
    }
}

TEST(power_advice_follows_a_new_aim)
{
    const auto table = referenceTable();
    const auto pot = straightPot(260.0f, 150.0f);
    PowerAdvisor advisor;
    CHECK(!advisor.advise(table, pot.balls, pot.aim, 0.5f).adjustAim);
    const auto away = aimAlong(pot.aim.start, {-1.0f, 0.15f});
    const auto& changed = advisor.advise(table, pot.balls, away, 0.5f);
    CHECK(!changed.valid || changed.pocket != topRight || changed.adjustAim);
}

namespace
{
    // The charges compared by one advisor that was asked before and by one
    // that was not: the same entry for every charge.
    bool sameAdvice(const PowerAdvice& kept, const PowerAdvice& direct)
    {
        if (kept.valid != direct.valid || kept.samples.size() != direct.samples.size() ||
            kept.pocket != direct.pocket || kept.current.offset != direct.current.offset)
            return false;
        for (std::size_t i = 0; i < kept.samples.size(); ++i)
            if (kept.samples[i].entry.offset != direct.samples[i].entry.offset ||
                kept.samples[i].entry.pocket != direct.samples[i].entry.pocket)
                return false;
        return true;
    }

    bool anyEntryMoved(const std::vector<PowerSample>& a, const std::vector<PowerSample>& b)
    {
        for (std::size_t i = 0; i < (std::min)(a.size(), b.size()); ++i)
            if (a[i].entry.offset != b[i].entry.offset)
                return true;
        return false;
    }
}

TEST(power_advice_follows_the_pockets_of_the_table)
{
    // The same balls, aim and charge, and the same rails, with the top-right
    // pocket found 30 px along the top rail: the advice is worked out for
    // the pockets now found, not kept from the earlier ones.
    const auto table = referenceTable();
    auto pockets = referencePockets();
    pockets[topRight].center.x -= 30.0f;
    const auto moved = TableGeometry{}.build(referenceRect(), pockets, radius);
    CHECK(moved.bounds == table.bounds);
    const auto shot = straightPot(260.0f, 150.0f);
    PowerAdvisor advisor, fresh;
    const auto before = advisor.advise(table, shot.balls, shot.aim, 0.5f).samples;
    const auto& kept = advisor.advise(moved, shot.balls, shot.aim, 0.5f);
    const auto& direct = fresh.advise(moved, shot.balls, shot.aim, 0.5f);
    CHECK(anyEntryMoved(before, direct.samples));
    CHECK(sameAdvice(kept, direct));
}

TEST(power_advice_follows_what_the_live_learning_has_learned)
{
    // Straight onto the left rail and back into a struck ball cut about 45
    // degrees towards the top-right pocket. Once the learning turns that
    // rail's rebounds by 0.83 degrees the struck ball goes elsewhere, and the
    // advice for the same aim and charge is worked out again.
    // (On a table whose game lines are unknown: the game's own laws are
    // not bent by what was learned, see the next test.)
    auto table = referenceTable();
    table.gameLines = {};
    const cv::Point2f way = unit({-1.0f, 1.0f});
    const cv::Point2f object = table.pockets[topRight].center + way * 300.0f;
    const cv::Point2f cue(300.0f, object.y + 2.0f * radius * way.y);
    const std::vector<DetectedBall> balls{ball(cue, true), ball(object)};
    const auto aim = aimAlong(cue, {-1.0f, 0.0f});
    ReboundLearning learning;
    PowerAdvisor advisor, fresh;
    const auto before = advisor.advise(table, balls, aim, 0.9f, nullptr, 0.0f, &learning).samples;
    const ReboundLearning::Contact contact{0, {1, 0}, 0.0, ReboundLearning::Spin::None};
    for (int i = 0; i < 20; ++i)
        learning.learn(contact, 1.0);
    const auto& kept = advisor.advise(table, balls, aim, 0.9f, nullptr, 0.0f, &learning);
    const auto& direct = fresh.advise(table, balls, aim, 0.9f, nullptr, 0.0f, &learning);
    CHECK(anyEntryMoved(before, direct.samples));
    CHECK(sameAdvice(kept, direct));
}

TEST(learning_does_not_bend_the_games_own_laws)
{
    // The same stroke on the recorded table: the engine plays the game's own
    // steps, and corrections learned against the older laws are left out.
    const auto table = referenceTable();
    const cv::Point2f cue(300.0f, 1500.0f);
    const std::vector<DetectedBall> balls{ball(cue, true)};
    const auto aim = aimAlong(cue, {-1.0f, 0.3f});
    ReboundLearning learning;
    const ReboundLearning::Contact contact{0, {1, 0}, 16.7, ReboundLearning::Spin::None};
    for (int i = 0; i < 20; ++i)
        learning.learn(contact, 2.0);
    const auto plain = PhysicsEngine{}.predict(table, balls, aim, 0.9f, PredictionScope::CueAndObject);
    const auto taught = PhysicsEngine{}.predict(table, balls, aim, 0.9f, PredictionScope::CueAndObject, nullptr, 0.0f, &learning);
    CHECK(plain.cuePath.size() >= 2 && plain.cuePath.size() == taught.cuePath.size());
    for (std::size_t i = 0; i < plain.cuePath.size(); ++i)
        CHECK(plain.cuePath[i].end == taught.cuePath[i].end);
}

TEST(power_advice_keeps_the_profile_it_was_worked_out_with)
{
    // A profile loaded again may be put where the old one was. While the
    // advice worked out with the old one is kept, so is the old profile, and
    // a new one is never taken for it.
    const auto directory = std::filesystem::temp_directory_path() / "platovision-tests";
    std::filesystem::create_directories(directory);
    const auto path = directory / "advisor.profile";
    const auto rect = referenceRect();
    {
        std::ofstream out(path);
        out << "plato-live-v1 " << static_cast<float>(rect.height) / rect.width << ' ' << radius / rect.width
            << "\n0 0 0 0\nbounce 1 -1 1 1 1 0 89 -1 -1\n";
    }
    auto profile = LivePhysicsProfile::load(path);
    CHECK(profile != nullptr);
    const std::weak_ptr<const LivePhysicsProfile> watched = profile;
    const auto table = referenceTable();
    const auto shot = straightPot(260.0f, 150.0f);
    PowerAdvisor advisor;
    advisor.advise(table, shot.balls, shot.aim, 0.5f, profile);
    profile.reset();
    CHECK(!watched.expired());
}

TEST(power_advice_without_a_struck_ball_is_not_valid)
{
    const auto table = referenceTable();
    const cv::Point2f cue(500.0f, 1300.0f);
    PowerAdvisor advisor;
    const auto& advice = advisor.advise(table, {ball(cue, true)}, aimAlong(cue, {0.0f, -1.0f}), 0.5f);
    CHECK(!advice.valid);
}
