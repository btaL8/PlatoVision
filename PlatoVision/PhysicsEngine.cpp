#include "PhysicsEngine.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    constexpr float EPS = 0.001f;
    constexpr float RADIANS_TO_DEGREES = 57.2957795f;

    float calibrationWeight(float angle, float minAngle, float maxAngle)
    {
        constexpr float fadeDegrees = 2.0f;
        return std::clamp(
            std::min(angle - minAngle, maxAngle - angle) / fadeDegrees,
            0.0f, 1.0f);
    }

    float cross(
        const cv::Point2f& a,
        const cv::Point2f& b)
    {
        return a.x * b.y - a.y * b.x;
    }

    cv::Point2f normalize(const cv::Point2f& v)
    {
        float length = static_cast<float>(cv::norm(v));

        if (!std::isfinite(length) || length <= EPS)
            return {};

        return v * (1.0f / length);
    }

    bool rayCircle(
        const cv::Point2f& origin,
        const cv::Point2f& direction,
        const cv::Point2f& center,
        float radius,
        float& distance)
    {
        if (radius <= EPS || !std::isfinite(radius))
            return false;

        cv::Point2f offset = origin - center;

        float b = offset.dot(direction);
        float c = offset.dot(offset) - radius * radius;

        if (c <= EPS)
        {
            if (b >= 0.0f)
                return false;

            distance = 0.0f;
            return true;
        }

        float discriminant = b * b - c;

        if (discriminant < 0.0f)
            return false;

        float t = -b - std::sqrt(discriminant);

        if (t < 0.0f)
            return false;

        distance = t;
        return true;
    }

    bool raySegment(
        const cv::Point2f& origin,
        const cv::Point2f& direction,
        const CushionSegment& segment,
        float& distance)
    {
        cv::Point2f edge =
            segment.end - segment.start;

        float denominator = cross(direction, edge);

        if (std::abs(denominator) <= EPS)
            return false;

        if (direction.dot(segment.normal) >= 0.0f)
            return false;

        cv::Point2f offset =
            segment.start - origin;

        float t = cross(offset, edge) / denominator;
        float u = cross(offset, direction) / denominator;

        if (t < 0.0f || u < 0.0f || u > 1.0f)
            return false;

        distance = t;
        return true;
    }

    cv::Point2f reflect(
        const cv::Point2f& direction,
        const cv::Point2f& normal)
    {
        cv::Point2f n = normalize(normal);

        return normalize(
            direction - n * (2.0f * direction.dot(n))
        );
    }

    PhysicsCollision findCollision(
        const TableModel& table,
        const std::vector<DetectedBall>& balls,
        const cv::Point2f& origin,
        const cv::Point2f& direction,
        float movingRadius,
        int ignoreA,
        int ignoreB)
    {
        PhysicsCollision best;

        best.distance =
            std::numeric_limits<float>::max();

        auto update = [&](CollisionType type,
            float distance,
            cv::Point2f normal,
            int index)
            {
                if (distance >= best.distance)
                    return;

                best.type = type;
                best.distance = distance;
                best.position = origin + direction * distance;
                best.normal = normal;
                best.objectIndex = index;
                best.valid = true;
            };

        // Ball collisions
        for (int i = 0; i < static_cast<int>(balls.size()); ++i)
        {
            if (i == ignoreA || i == ignoreB)
                continue;

            const auto& ball = balls[i];

            if (ball.radius <= EPS)
                continue;

            float distance;

            if (rayCircle(
                origin,
                direction,
                ball.center,
                movingRadius + ball.radius,
                distance))
            {
                cv::Point2f position =
                    origin + direction * distance;

                update(
                    CollisionType::Ball,
                    distance,
                    normalize(position - ball.center),
                    i
                );
            }
        }

        // Cushion collisions
        for (int i = 0;
            i < static_cast<int>(table.cushions.size());
            ++i)
        {
            const auto& cushion = table.cushions[i];

            float distance;

            if (raySegment(
                origin,
                direction,
                cushion,
                distance))
            {
                update(
                    CollisionType::Cushion,
                    distance,
                    cushion.normal,
                    i
                );
            }
        }

        // Pocket collisions
        for (int i = 0;
            i < static_cast<int>(table.pockets.size());
            ++i)
        {
            const auto& pocket = table.pockets[i];

            float distance;

            if (rayCircle(
                origin,
                direction,
                pocket.center,
                pocket.radius,
                distance))
            {
                update(
                    CollisionType::Pocket,
                    distance,
                    {},
                    i
                );
            }
        }

        return best;
    }
}

PhysicsResult PhysicsEngine::predict(
    const TableModel& table,
    const std::vector<DetectedBall>& balls,
    const DetectedAim& aim,
    std::optional<float> shotPower)
{
    PhysicsResult result;

    if (!table.valid || !aim.valid || balls.empty())
        return result;

    constexpr int MAX_CUSHION_CONTACTS = 3;

    int cueIndex = -1;

    for (int i = 0; i < static_cast<int>(balls.size()); ++i)
    {
        if (balls[i].isCueBall)
        {
            cueIndex = i;
            break;
        }
    }

    if (cueIndex < 0)
        return result;

    const auto& cueBall = balls[cueIndex];

    if (cueBall.radius <= EPS)
        return result;

    cv::Point2f direction = normalize(aim.direction);

    if (cv::norm(direction) <= EPS)
        return result;

    const cv::Rect2f& powerReferenceBounds = table.powerReferenceBounds.height > 0.0f
        ? table.powerReferenceBounds
        : table.bounds;

    auto tracePath = [&](
        cv::Point2f origin,
        cv::Point2f dir,
        float radius,
        int ignoreA,
        int ignoreB,
        std::vector<TrajectorySegment>& path,
        PhysicsCollision* firstHit,
        int& cushionContacts,
        cv::Point2f* incomingAtBall = nullptr)
        -> PhysicsCollision
        {
            dir = normalize(dir);

            if (cv::norm(dir) <= EPS)
                return {};

            cv::Point2f segmentStart = origin;
            float firstCalibratedNormalY = 0.0f;
            bool firstHitLeftCushion = false;
            std::optional<float> remainingTravelY;

            for (int bounce = 0; cushionContacts < MAX_CUSHION_CONTACTS; ++bounce)
            {
                PhysicsCollision hit = findCollision(
                    table,
                    balls,
                    origin,
                    dir,
                    radius,
                    ignoreA,
                    ignoreB
                );

                if (remainingTravelY)
                {
                    const float travelY = std::abs(dir.y);
                    const float distanceToStop = *remainingTravelY / travelY;
                    const float collisionDistance = hit.valid
                        ? static_cast<float>(cv::norm(hit.position - segmentStart))
                        : std::numeric_limits<float>::infinity();
                    if (distanceToStop < collisionDistance)
                    {
                        if (distanceToStop > EPS)
                            path.push_back({ segmentStart, segmentStart + dir * distanceToStop });
                        return {};
                    }
                    *remainingTravelY -= collisionDistance * travelY;
                }

                if (!hit.valid)
                    return {};

                if (bounce == 0 && firstHit != nullptr)
                    *firstHit = hit;

                if (cv::norm(hit.position - segmentStart) > EPS)
                {
                    path.push_back({
                        segmentStart,
                        hit.position
                        });
                }

                if (hit.type != CollisionType::Cushion)
                {
                    if (hit.type == CollisionType::Ball && incomingAtBall != nullptr)
                        *incomingAtBall = dir;
                    return hit;
                }

                if (++cushionContacts == MAX_CUSHION_CONTACTS)
                    return hit;

                // Estimate remaining vertical travel after a direct horizontal-cushion rebound.
                if (bounce == 0 && firstHit != nullptr &&
                    hit.normal.x == 0.0f && std::abs(hit.normal.y) == 1.0f &&
                    shotPower && *shotPower >= 0.40f && *shotPower <= 1.0f &&
                    std::abs(dir.x) <= 0.18f * std::abs(dir.y) &&
                    std::abs(segmentStart.y - (powerReferenceBounds.y + 0.5f * powerReferenceBounds.height))
                    <= 0.05f * powerReferenceBounds.height)
                {
                    constexpr float referenceRailSpan = 607.0f;
                    // Fade out the low-power correction by the middle of the measured range.
                    const float lowPowerCorrection =
                        20.0f * std::clamp((0.50f - *shotPower) / 0.10f, 0.0f, 1.0f);
                    const float referenceTravel =
                        1611.12f * *shotPower - 501.12f + lowPowerCorrection;
                    remainingTravelY = referenceTravel * powerReferenceBounds.height / referenceRailSpan;
                }

                dir = reflect(dir, hit.normal);

                // Calibrate direct rebounds between the horizontal cushions.
                constexpr float firstBounceSlopeScale = 0.68f;
                constexpr float secondBounceSlopeScale = 0.38f;
                constexpr float maxUpperSlope = 0.176327f; // tan(10 degrees)
                constexpr float maxLowerSlope = 0.305731f; // tan(17 degrees)
                constexpr float maxSecondSlope = 0.122785f; // tan(7 degrees)
                const bool horizontalCushion =
                    hit.normal.x == 0.0f && std::abs(hit.normal.y) == 1.0f;
                const float maxFirstSlope =
                    hit.normal.y == 1.0f ? maxUpperSlope : maxLowerSlope;
                if (firstHit != nullptr && horizontalCushion)
                {
                    if (bounce == 0 &&
                        std::abs(dir.x) <= maxFirstSlope * std::abs(dir.y))
                    {
                        dir = normalize({ dir.x * firstBounceSlopeScale, dir.y });
                        firstCalibratedNormalY = hit.normal.y;
                    }
                    else if (bounce == 0 && hit.normal.y == 1.0f)
                    {
                        // Extend the first upper-cushion correction through the measured range.
                        // Fade back to the standard reflection near the upper boundary.
                        constexpr float measuredUpperLimitDegrees = 18.9f;
                        constexpr float fadeDegrees = 2.0f;
                        const float angle = std::atan2(std::abs(dir.x), std::abs(dir.y))
                            * RADIANS_TO_DEGREES;
                        const float weight = std::clamp(
                            (measuredUpperLimitDegrees - angle) / fadeDegrees, 0.0f, 1.0f);
                        if (weight > 0.0f)
                        {
                            const float slopeScale = 1.0f + weight * (firstBounceSlopeScale - 1.0f);
                            dir = normalize({ dir.x * slopeScale, dir.y });
                        }
                    }
                    else if (bounce == 1 &&
                        hit.normal.y == -firstCalibratedNormalY &&
                        std::abs(dir.x) <= maxSecondSlope * std::abs(dir.y))
                    {
                        dir = normalize({ dir.x * secondBounceSlopeScale, dir.y });
                    }
                }

                if (!horizontalCushion)
                {
                    if (bounce == 0 && firstHit != nullptr &&
                        hit.normal.y == 0.0f && std::abs(hit.normal.x) == 1.0f &&
                        std::abs(dir.x) > EPS)
                    {
                        const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                            * RADIANS_TO_DEGREES;
                        const bool leftCushion = hit.normal.x == 1.0f;
                        float slopeScale = 1.0f;

                        // Fit the left-cushion trials recorded near maximum power.
                        if (leftCushion && shotPower && *shotPower >= 0.95f &&
                            *shotPower <= 1.0f && angle >= 16.0f && angle <= 49.0f)
                        {
                            slopeScale = 0.58956f + 0.0066114f * angle;
                        }
                        else if (std::abs(dir.y) <= 0.700208f * std::abs(dir.x)) // tan(35 degrees)
                        {
                            const float shallowBlend =
                                std::clamp((angle - 11.0f) / 5.0f, 0.0f, 1.0f);
                            slopeScale = firstBounceSlopeScale - 0.08f * shallowBlend;
                            if (leftCushion)
                            {
                                const float midAngleBlend =
                                    std::clamp((angle - 16.0f) / 4.0f, 0.0f, 1.0f);
                                const float wideAngleBlend =
                                    std::clamp((angle - 25.0f) / 10.0f, 0.0f, 1.0f);
                                slopeScale += 0.07f * midAngleBlend + 0.10f * wideAngleBlend;
                            }
                            else
                            {
                                const float steepBlend =
                                    std::clamp((angle - 16.0f) / 19.0f, 0.0f, 1.0f);
                                slopeScale -= 0.17f * steepBlend;
                            }
                        }
                        else if (leftCushion &&
                            std::abs(dir.y) >= 0.753554f * std::abs(dir.x) && // tan(37 degrees)
                            std::abs(dir.y) <= 1.110613f * std::abs(dir.x))  // tan(48 degrees)
                        {
                            slopeScale = 0.84f;
                        }

                        if (!leftCushion)
                        {
                            // First right-rail rebound, fitted from recorded cue-ball paths.
                            const float weight = calibrationWeight(angle, 11.239912f, 57.711874f);
                            if (weight > 0.0f)
                            {
                                const float reflectedSlope = std::abs(dir.y / dir.x);
                                const float baselineAngle = std::atan(slopeScale * reflectedSlope)
                                    * RADIANS_TO_DEGREES;
                                float fittedAngle = angle
                                    - 5.322437f * (1.0f - std::exp(-angle / 4.923553f));
                                // Oblique right-rail shots in this interval favor a slope fit.
                                const float obliqueWeight = calibrationWeight(angle, 15.0f, 30.0f);
                                if (obliqueWeight > 0.0f)
                                {
                                    const float obliqueAngle = std::atan(0.674653f * reflectedSlope)
                                        * RADIANS_TO_DEGREES;
                                    fittedAngle += obliqueWeight * (obliqueAngle - fittedAngle);
                                }
                                const float outgoingAngle =
                                    baselineAngle + weight * (fittedAngle - baselineAngle);
                                slopeScale =
                                    std::tan(outgoingAngle / RADIANS_TO_DEGREES) / reflectedSlope;
                            }
                        }

                        if (slopeScale != 1.0f)
                            dir = normalize({ dir.x, dir.y * slopeScale });
                    }

                    if (bounce == 0)
                        firstHitLeftCushion = hit.normal.x == 1.0f && hit.normal.y == 0.0f;

                    if (bounce == 1 && firstHit != nullptr && firstHitLeftCushion &&
                        hit.normal.x == -1.0f && hit.normal.y == 0.0f &&
                        shotPower && *shotPower >= 0.95f && *shotPower <= 1.0f)
                    {
                        const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                            * RADIANS_TO_DEGREES;
                        if (angle >= 7.0f && angle <= 27.0f)
                        {
                            const float slopeScale =
                                0.37438f + 0.025564f * std::max(angle - 16.0f, 0.0f);
                            dir = normalize({ dir.x, dir.y * slopeScale });
                        }
                    }

                    if (bounce == 1 && firstHit != nullptr &&
                        firstHit->normal.x == -1.0f && firstHit->normal.y == 0.0f &&
                        hit.normal.x == 1.0f && hit.normal.y == 0.0f)
                    {
                        // Second rebound from the left rail after a right-rail rebound.
                        const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                            * RADIANS_TO_DEGREES;
                        const float weight = calibrationWeight(angle, 8.299922f, 27.989577f);
                        if (weight > 0.0f)
                        {
                            constexpr float fittedSlopeScale = 0.425689f;
                            const float slopeScale = 1.0f + weight * (fittedSlopeScale - 1.0f);
                            dir = normalize({ dir.x, dir.y * slopeScale });
                        }
                    }

                    remainingTravelY.reset();
                }

                if (cv::norm(dir) <= EPS)
                    return hit;

                segmentStart = hit.position;

                origin = hit.position + dir * EPS * 10.0f;
            }

            return {};
        };

    int cueCushionContacts = 0;
    cv::Point2f incomingDirection = direction;
    PhysicsCollision collision = tracePath(
        cueBall.center,
        direction,
        cueBall.radius,
        cueIndex,
        -1,
        result.cuePath,
        &result.firstCollision,
        cueCushionContacts,
        &incomingDirection
    );

    if (!result.firstCollision.valid)
        return result;

    if (collision.valid &&
        collision.type == CollisionType::Ball)
    {
        int targetIndex = collision.objectIndex;

        if (targetIndex < 0 ||
            targetIndex >= static_cast<int>(balls.size()))
            return result;

        const auto& target = balls[targetIndex];

        result.ghostBall = collision.position;
        result.ghostBallValid = true;

        cv::Point2f objectDirection = normalize(
            target.center - collision.position
        );

        float transfer = incomingDirection.dot(
            objectDirection
        );

        if (transfer > EPS)
        {
            int objectCushionContacts = 0;
            tracePath(
                target.center,
                objectDirection,
                target.radius,
                targetIndex,
                cueIndex,
                result.objectPath,
                nullptr,
                objectCushionContacts
            );

            cv::Point2f remaining =
                incomingDirection -
                objectDirection * transfer;

            if (cv::norm(remaining) > EPS)
            {
                cv::Point2f cueDirection =
                    normalize(remaining);

                tracePath(
                    collision.position,
                    cueDirection,
                    cueBall.radius,
                    cueIndex,
                    targetIndex,
                    result.cuePath,
                    nullptr,
                    cueCushionContacts
                );
            }
        }
    }

    result.valid = !result.cuePath.empty();

    return result;
}



