// Build against the PlatoVision analysis sources and OpenCV (C++20).
#include "PhysicsEngine.h"
#include "ReboundCalibration.h"
#include "TrajectoryValidator.h"
#include "TrajectoryPipeline.h"
#include "SpinIndicator.h"

#include <cmath>
#include <iostream>
#include <stdexcept>

namespace
{
    void check(bool condition, const char* message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    TableModel practiceTable(const cv::Rect& felt)
    {
        std::vector<DetectedPocket> pockets;
        for (float y : {0.0f, 0.5f, 1.0f})
            for (float x : {0.0f, 1.0f})
                pockets.push_back({{felt.x + x * felt.width, felt.y + y * felt.height}, 15.0f, 1.0f});
        return TableGeometry{}.build(felt, pockets, 8.0f);
    }

    void testRail(const cv::Rect& felt, const TableModel& table, const CushionSegment& rail)
    {
        const auto contact = 0.5f * (rail.start + rail.end);
        const auto n = rail.normal;
        const cv::Point2f tangent(n.y, -n.x);
        DetectedAim aim{};
        aim.valid = true;
        aim.direction = -n + 0.20f * tangent;
        DetectedBall cue{contact + 4.0f * table.ballRadius * n, table.ballRadius, 1.0f, true};
        auto trace = [&](float spin) {
            return PhysicsEngine{}.predict(table, {cue}, aim, {}, PredictionScope::CueAndObject, nullptr, spin);
        };
        float previousSlope = -10.0f;
        cv::Point2f firstContact;
        for (float spin : {-0.9f, -0.4f, 0.0f, 0.4f, 0.9f})
        {
            const auto prediction = trace(spin);
            check(prediction.cuePath.size() >= 2 && prediction.firstCollision.normal == n, "expected rebound");
            const auto& approach = prediction.cuePath.front();
            if (spin == -0.9f)
                firstContact = approach.end;
            check(cv::norm(approach.end - firstContact) < 0.001, "spin moved initial contact");
            const auto outgoing = prediction.cuePath[1].end - approach.end;
            const float slope = outgoing.dot(tangent) / outgoing.dot(n);
            check(slope > previousSlope, "left/right intensity failed to move the reflected ray");
            previousSlope = slope;
        }

        aim.direction = -n;
        const auto straight = trace(0.0f);
        check(straight.cuePath.size() == 4 &&
            straight.cuePath.back().endType == CollisionType::None,
            "outgoing third rebound disappeared without a power reading");

        for (float overlap : {0.0f, 0.35f * cue.radius})
        {
            cue.center = contact - overlap * n;
            for (auto direction : {n, tangent, -n + 0.2f * tangent})
            {
                aim.direction = direction;
                const auto prediction = trace(0.6f);
                check(prediction.valid && TrajectoryValidator::drawablePrefix(
                    prediction.cuePath, table, cue.radius) > 0, "lost ray at a touching cushion");
                if (direction.dot(n) < 0)
                    check(prediction.firstCollision.normal == n &&
                        (prediction.cuePath.front().end - contact).dot(n) > 0, "missed immediate rebound");
            }
        }

        // A touching object can move when there is no incoming cue leg to draw.
        DetectedBall target{contact, cue.radius, 1.0f, false};
        cue.center = contact + 2.0f * cue.radius * n;
        aim.direction = -n;
        const auto touching = PhysicsEngine{}.predict(table, {cue, target}, aim, {},
            PredictionScope::CueAndObject, nullptr, 0.6f);
        check(touching.valid && !touching.objectPath.empty(), "lost target touching the rail");

        // The detector may put the target a few pixels into the cushion.
        // Its incoming contact, outgoing line and rendered origin must agree.
        cue.center = contact + 7.0f * cue.radius * n + cue.radius * tangent;
        aim.direction = -n;
        const auto reference = PhysicsEngine{}.predict(table, {cue, target}, aim, {},
            PredictionScope::CueAndObject);
        target.center -= 0.35f * target.radius * n;
        const auto overlapping = PhysicsEngine{}.predict(table, {cue, target}, aim, {},
            PredictionScope::CueAndObject);
        check(reference.firstCollision.type == CollisionType::Ball && !reference.objectPath.empty() &&
            overlapping.firstCollision.type == CollisionType::Ball && !overlapping.objectPath.empty() &&
            cv::norm(reference.ghostBall - overlapping.ghostBall) < 0.01 &&
            cv::norm(reference.objectPath.front().end - overlapping.objectPath.front().end) < 0.01,
            "a noisy rail-side target changed the impact or outgoing line");

        // A visible shaft supplies direction when the game's guide is clipped.
        cv::Mat frame(760, 500, CV_8UC3, cv::Scalar(35, 35, 35));
        cv::rectangle(frame, felt, cv::Scalar(28, 125, 38), cv::FILLED);
        cv::circle(frame, contact, 8, cv::Scalar(240, 240, 240), cv::FILLED);
        check(!AimDetector{}.detect(frame, felt, contact, 8).valid, "invented aim without a shaft");
        const auto back = (n - 0.3f * tangent) / static_cast<float>(std::sqrt(1.09));
        cv::line(frame, contact + back * 13, contact + back * 90, cv::Scalar(65, 138, 208), 3, cv::LINE_AA);
        const auto detected = AimDetector{}.detect(frame, felt, contact, 8);
        check(detected.valid && detected.direction.dot(-back) > 0.998, "missed or inverted rail-side shaft");
    }

    void testOppositeSideRails()
    {
        // Independent session 1796007983847125, shots 5, 18 and 9.
        auto checkSecond = [](float normalX, float incomingDegrees, float outgoingDegrees) {
            const cv::Point2f normal(normalX, 0.0f), first = -normal;
            const float radians = incomingDegrees * static_cast<float>(CV_PI / 180.0);
            const cv::Point2f reflected(normalX * std::cos(radians), std::sin(radians));
            ReboundCalibration::ReboundState state;
            ReboundCalibration::adjustDirection(first, first, 0, &first, {}, state);
            const auto outgoing = ReboundCalibration::adjustDirection(reflected, normal, 1, &first, {}, state);
            const double predicted = std::atan2(outgoing.y, std::abs(outgoing.x)) * 180.0 / CV_PI;
            check(std::abs(predicted - outgoingDegrees) < 0.25, "missed measured second-cushion angle");
        };
        checkSecond(-1.0f, 3.985f, 2.153f);
        checkSecond(1.0f, 6.932f, 2.394f);
        checkSecond(1.0f, -6.672f, -2.244f);
    }

    void testLightChargeMarker()
    {
        const cv::Rect table(191, 638, 697, 1360);
        cv::Mat frame(2200, 1080, CV_8UC3, cv::Scalar());
        const auto bounds = ReboundCalibration::contactBounds(table).reference;
        const auto x = cvRound(bounds.x - 76.0f / 298.0f * bounds.width);
        const float y = bounds.y + 302.0f / 602.0f * bounds.height;
        const float scale = bounds.height / 602.0f;
        const int halfWidth = cvCeil(9 * bounds.width / 298.0f);
        cv::rectangle(frame, {x - halfWidth, cvFloor(y)}, {x + halfWidth, cvCeil(y + 308 * scale)},
            {18, 65, 215}, cv::FILLED);
        cv::rectangle(frame, {x - halfWidth, cvFloor(y)}, {x + halfWidth, cvCeil(y + 100 * scale)},
            {18, 215, 185}, cv::FILLED);
        check(!TrajectoryPipeline::readShotPower(frame, table), "empty charge bar reported a pull");
        cv::line(frame, {x, cvRound(y + 17 * scale)}, {x, cvRound(y + 70 * scale)}, {145, 165, 188}, 1);
        const auto power = TrajectoryPipeline::readShotPower(frame, table);
        check(power && std::abs(*power - 17.0f / 307) < 0.01f, "light charge clipped near top of bar");
        frame /= 3;
        check(!TrajectoryPipeline::readShotPower(frame, table), "inactive charge bar reported a pull");
    }

    void testPowerRange()
    {
        const cv::Rect felt(90, 70, 300, 586);
        const auto table = practiceTable(felt);
        DetectedBall cue{{200, 220}, 8, 1, true};
        DetectedBall target{{200, 325}, 8, 1, false};
        DetectedAim aim{};
        aim.valid = true;
        aim.direction = {0, 1};
        auto predict = [&](float power) {
            return PhysicsEngine{}.predict(table, {cue, target}, aim, power, PredictionScope::CueAndObject);
        };
        const auto weak = predict(0.10f), stronger = predict(0.30f);
        check(weak.valid && weak.cuePath.size() == 1 && weak.cuePath.front().endType == CollisionType::Rest &&
            weak.objectPath.empty(), "weak charge drew a target beyond the stopping point");
        check(stronger.firstCollision.type == CollisionType::Ball && !stronger.objectPath.empty(),
            "reachable target lost its line");
        const auto range = [&](float power) {
            return ReboundCalibration::shotTravelDistance(table.powerReferenceBounds, power).value();
        };
        check(range(0.0f) == 0.0f && range(0.20f) < range(0.30f) &&
            std::abs(range(0.39999f) - range(0.40f)) < 0.1f, "weak travel discontinuity");
    }

    void testThinCut()
    {
        TableModel table{};
        table.valid = true;
        table.bounds = {0, 0, 500, 1250};
        DetectedAim aim{};
        aim.valid = true;
        aim.direction = {0, 1};
        DetectedBall cue{{200, 100}, 8, 1, true};
        DetectedBall target{{216.0001f, 1100}, 8, 1, false};
        auto predict = [&] { return PhysicsEngine{}.predict(table, {cue, target}, aim, {},
            PredictionScope::CueAndObject); };
        check(predict().firstCollision.type != CollisionType::Ball, "grazing miss selected the target");
        target.center.x = 215.9999f;
        const auto hit = predict();
        check(hit.firstCollision.type == CollisionType::Ball && !hit.objectPath.empty(),
            "grazing hit lost the object line");
    }

    void testDial()
    {
        SpinIndicatorHistory history;
        check(!history.observe(SpinReading{{0.60f, 0}, 1.0}), "single reading confirmed a launch");
        check(history.observe(SpinReading{{0.62f, 0}, 1.04}), "consistent readings did not confirm");
        check(std::abs(history.latest(1.04).value().tip.x - 0.61f) < 0.001f, "dial jitter passed through");
        history.observe(std::nullopt);
        check(history.latest(1.10).has_value() && !history.latest(1.25), "incorrect dropout window");
        check(!history.observe(SpinReading{{-0.70f, 0}, 1.29}) && history.latest(1.29)->tip.x == -0.70f,
            "new spin direction was delayed or mislabeled");

        const cv::Point2f outgoing{1, 0}, normal{1, 0};
        for (int i = 0; i < 3; ++i)
        {
            const auto left = ReboundCalibration::applySideSpin(outgoing, normal, -0.026f, i);
            const auto right = ReboundCalibration::applySideSpin(outgoing, normal, 0.026f, i);
            check(left.y > 0 && right.y < 0 && std::abs(left.y + right.y) < 0.00001f &&
                std::abs(left.y) < 0.001f, "discontinuous or asymmetric spin near center");
        }
    }
}

int main()
{
    testOppositeSideRails();
    testThinCut();
    testPowerRange();
    testLightChargeMarker();
    testDial();
    const cv::Rect felt(90, 70, 300, 586);
    const auto table = practiceTable(felt);
    check(table.valid && table.cushions.size() == 6, "expected all six cushions");
    for (const auto& rail : table.cushions)
        testRail(felt, table, rail);
    std::cout << "Passed six-cushion spin, contact and clipped-guide checks.\n";
}
