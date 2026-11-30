// Build against the PlatoVision analysis sources and OpenCV (C++20).
#include "PhysicsEngine.h"
#include "TrajectoryValidator.h"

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
}

int main()
{
    const cv::Rect felt(90, 70, 300, 586);
    const auto table = practiceTable(felt);
    check(table.valid && table.cushions.size() == 6, "expected all six cushions");
    for (const auto& rail : table.cushions)
        testRail(felt, table, rail);
    std::cout << "Passed six-cushion spin, contact and clipped-guide checks.\n";
}
