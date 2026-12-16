#include "PhysicsEngine.h"
#include "GameSimulation.h"
#include "LiveLearning.h"
#include "LivePhysicsCalibrator.h"
#include "ReboundCalibration.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace
{
    constexpr float EPS = 0.001f;
    // What the bar reads at full pull: 224 of 545 read strokes. The path
    // drawn before the bar is pulled is this stroke's.
    constexpr float USUAL_CHARGE = 0.9805f;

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

        // Work in ray coordinates. At long range subtracting two squared
        // distances in float can turn a grazing miss into a target hit.
        const cv::Point2d offset = cv::Point2d(center) - cv::Point2d(origin);
        const cv::Point2d ray(direction);
        const double lengthSquared = ray.dot(ray);
        const double along = offset.dot(ray);
        if (!(along > 0.0) || !(lengthSquared > 0.0))
            return false;

        const double radiusSquared = double(radius) * radius;
        if (offset.dot(offset) - radiusSquared <= EPS)
        {
            distance = 0.0f;
            return true;
        }

        const double across = offset.cross(ray);
        const double discriminant = radiusSquared * lengthSquared - across * across;
        if (!(discriminant >= 0.0))
            return false;

        distance = static_cast<float>((along - std::sqrt(discriminant)) / lengthSquared);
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

        if (t < -EPS || u < 0.0f || u > 1.0f)
            return false;

        distance = (std::max)(0.0f, t);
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

    // Ball detection can put a resting center a few pixels behind its contact
    // plane. Only project onto an actual cushion, leaving pocket mouths open.
    cv::Point2f resolveRailOverlap(const TableModel& table, cv::Point2f center, float radius)
    {
        if (center.x >= table.bounds.x && center.x <= table.bounds.x + table.bounds.width &&
            center.y >= table.bounds.y && center.y <= table.bounds.y + table.bounds.height)
            return center;

        for (const auto& rail : table.cushions)
        {
            const auto edge = rail.end - rail.start;
            const auto offset = center - rail.start;
            const float depth = -offset.dot(rail.normal);
            const float along = offset.dot(edge);
            if (depth > 0.0f && depth <= radius && along >= 0.0f && along <= edge.dot(edge))
                center += rail.normal * depth;
        }
        return center;
    }

    // Two balls touch when their centers are one drawn diameter apart. The
    // circle fits that give each ball its radius read it up to 15% small or
    // large from frame to frame (TableGeometry::drawnBallRadius); thin cuts in
    // the recordings touched with the cue's line 37.5 and 39.6 px from the
    // struck ball's center on a felt where the drawn diameter is 40.8.
    float contactDistance(const TableModel& table, float movingRadius, float ballRadius)
    {
        return table.ballRadius > EPS ? 2.0f * table.ballRadius : movingRadius + ballRadius;
    }

    // The game turns two touching balls a moment late: the cue center has
    // run on into the overlap by its speed times this delay (at most through
    // the overlap), and the line of centers halfway along that run is the
    // struck ball's direction. Fitted to 34 tracked first contacts in six
    // recordings, each recording held out in turn (0.013-0.015 s in every
    // fold): mean error of the struck ball's direction 5.28 -> 3.18 deg,
    // median 4.06 -> 2.68 (tools/tests/ball_contact_notice.py,
    // tools/LivePhysicsCalibration.md, December 4, 2026). Almost all of
    // those contacts came off a rail first; this holds for those only.
    constexpr float noticeDelay = 0.015f;               // seconds
    // Without a charge reading the cue ball is taken to arrive at the median
    // speed of those contacts (held out 3.96 / 3.07 deg).
    constexpr float typicalArrivalSpeed = 0.70f;        // table heights per second
    // A cue ball that reaches the ball straight from the stroke, with no
    // rail first, is taken to turn a fixed distance past the touch at any
    // speed (the line of centers that far along the cue's path): 2.3 px
    // where touching balls are 40.8 px apart. This is an empirical
    // approximation, fitted on MatchLogs 0001-0038, where only 0014 has
    // straight contacts that can be read (0008's are near-full hits), so
    // the number is loosely pinned. On 0041 (35 strokes with a tracked
    // struck ball, 33 of them straight) the struck ball's first leg went
    // from 4.62 to 1.14 deg (median; 22 better, 3 worse), and on 0039,
    // never fitted on, from 5.39 to 3.49 (31 better, 11 worse). Of the
    // strokes drawn within 1 deg, 22 were gained and 6 lost: 0039@2982.13,
    // a fast straight contact, turned about 16.5 px past the touch, so the
    // fixed run does not hold for every straight contact. Contacts off a
    // rail are unchanged (December 15, 2026;
    // docs/collab/meetings/2026-12-15-rails-contact.md).
    constexpr float straightNoticeShift = 2.3f / 40.8f; // of the contact distance

    // The game's own motion (GameSimulation) as drawn legs.
    PhysicsResult simulated(const TableModel& table, const std::vector<DetectedBall>& balls, int cueIndex,
        cv::Point2f direction, float charge, float sideSpin, float verticalSpin, int maxCushions, bool cueAfter)
    {
        const auto stroke = GameSimulation::play(
            table, balls, cueIndex, direction, charge, sideSpin, verticalSpin, maxCushions, cueAfter);
        PhysicsResult result;
        const auto draw = [](const GameSimulation::BallPath& path, std::vector<TrajectorySegment>& legs)
        {
            cv::Point2f from = path.start;
            for (const auto& event : path.events)
            {
                if (cv::norm(event.position - from) <= EPS && event.type != CollisionType::Cushion &&
                    event.type != CollisionType::Ball)
                    continue;
                legs.push_back({from, event.position, event.type, event.normal});
                from = event.position;
            }
        };
        draw(stroke.cue, result.cuePath);
        draw(stroke.object, result.objectPath);
        for (const auto& event : stroke.cue.events)
            if (event.type != CollisionType::Bend)
            {
                result.firstCollision = {event.type, event.position, event.normal,
                    static_cast<float>(cv::norm(event.position - stroke.cue.start)), event.objectIndex,
                    event.type != CollisionType::None && event.type != CollisionType::Rest};
                break;
            }
        for (const auto& event : stroke.cue.events)
            if (event.type == CollisionType::Ball)
            {
                result.ghostBall = event.position;
                result.ghostBallValid = true;
                break;
            }
        result.valid = !result.cuePath.empty();
        return result;
    }

    // `shift`: how far past the touch, along the cue's path, the line of
    // centers that sets the struck ball's direction is taken (at most half
    // the overlap).
    cv::Point2f noticedContactNormal(
        const PhysicsCollision& touch, cv::Point2f direction, float distance, float shift)
    {
        const cv::Point2f center = touch.position - touch.normal * distance;
        const float overlap = -2.0f * distance * touch.normal.dot(direction);
        if (!(overlap > 0.0f) || !(shift > 0.0f))
            return touch.normal;
        const auto normal = normalize(touch.position + direction * (std::min)(shift, 0.5f * overlap) - center);
        return normal == cv::Point2f{} ? touch.normal : normal;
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

            const auto center = resolveRailOverlap(table, ball.center, ball.radius);
            float distance;

            if (rayCircle(
                origin,
                direction,
                center,
                contactDistance(table, movingRadius, ball.radius),
                distance))
            {
                cv::Point2f position =
                    origin + direction * distance;

                update(
                    CollisionType::Ball,
                    distance,
                    normalize(position - center),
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

    PhysicsCollision findTableExit(
        const cv::Rect2f& bounds, const cv::Point2f& origin, const cv::Point2f& direction)
    {
        const float right = bounds.x + bounds.width;
        const float bottom = bounds.y + bounds.height;
        if (origin.x < bounds.x || origin.x > right ||
            origin.y < bounds.y || origin.y > bottom)
            return {};

        const auto distanceAlongAxis = [](float position, float delta, float lower, float upper)
        {
            if (delta > EPS)
                return (upper - position) / delta;
            if (delta < -EPS)
                return (lower - position) / delta;
            return std::numeric_limits<float>::infinity();
        };
        const float distance = (std::min)(
            distanceAlongAxis(origin.x, direction.x, bounds.x, right),
            distanceAlongAxis(origin.y, direction.y, bounds.y, bottom));
        if (!std::isfinite(distance) || distance <= EPS)
            return {};

        PhysicsCollision end;
        end.position = origin + direction * distance;
        end.distance = distance;
        end.valid = true;
        return end;
    }
}

PhysicsResult PhysicsEngine::predict(
    const TableModel& table,
    const std::vector<DetectedBall>& balls,
    const DetectedAim& aim,
    std::optional<float> shotPower,
    PredictionScope scope,
    const LivePhysicsProfile* profile,
    float sideSpin,
    const ReboundLearning* learned,
    float verticalSpin)
{
    PhysicsResult result;

    if (!table.valid || !aim.valid || balls.empty())
        return result;

    const bool cueAfter = scope != PredictionScope::Object;
    if (scope == PredictionScope::Object)
        scope = PredictionScope::CueAndObject;

    // Four rebounds; the leg after the fourth is drawn to its next event.
    constexpr int MAX_CUSHION_CONTACTS = 4;
    const bool livePreview = scope == PredictionScope::CueBall ||
        scope == PredictionScope::CueAndObject;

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

    if (!std::isfinite(cueBall.radius) || cueBall.radius <= EPS ||
        !std::isfinite(cueBall.center.x) || !std::isfinite(cueBall.center.y))
        return result;

    cv::Point2f direction = normalize(aim.direction);

    if (cv::norm(direction) <= EPS)
        return result;

    if (scope == PredictionScope::CueAndObject)
        if (const float charge = shotPower.value_or(USUAL_CHARGE); GameSimulation::covers(table, charge))
            return simulated(table, balls, cueIndex, direction, charge, sideSpin, verticalSpin, MAX_CUSHION_CONTACTS,
                cueAfter);

    const cv::Rect2f& powerReferenceBounds = table.powerReferenceBounds.height > 0.0f
        ? table.powerReferenceBounds
        : table.bounds;
    auto cueTravel = scope == PredictionScope::CueAndObject
        ? ReboundCalibration::shotTravelDistance(powerReferenceBounds, shotPower)
        : std::nullopt;

    auto tracePath = [&](
        cv::Point2f origin,
        cv::Point2f dir,
        float radius,
        int ignoreA,
        int ignoreB,
        std::vector<TrajectorySegment>& path,
        PhysicsCollision* firstHit,
        int& cushionContacts,
        std::optional<float>& remainingTravel,
        cv::Point2f* incomingAtBall = nullptr)
        -> PhysicsCollision
        {
            dir = normalize(dir);

            if (cv::norm(dir) <= EPS)
                return {};

            origin = resolveRailOverlap(table, origin, radius);
            cv::Point2f segmentStart = origin;
            ReboundCalibration::ReboundState reboundState;
            cv::Point2f previousNormal{};
            std::optional<float> remainingTravelY;

            for (int bounce = 0; ; ++bounce)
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
                if (!hit.valid && livePreview)
                {
                    // The ray can leave through the space between a cushion
                    // gap and a pocket's capture circle. Show the approach to
                    // the mouth without treating the exit as a rebound.
                    hit = findTableExit(table.bounds, origin, dir);
                }

                if (remainingTravel || remainingTravelY)
                {
                    const float travelY = std::abs(dir.y);
                    const float distanceToStop = remainingTravelY
                        ? *remainingTravelY / travelY : *remainingTravel;
                    const float collisionDistance = hit.valid
                        ? static_cast<float>(cv::norm(hit.position - segmentStart))
                        : std::numeric_limits<float>::infinity();
                    if (distanceToStop < collisionDistance)
                    {
                        if (distanceToStop > EPS)
                            path.push_back({segmentStart, segmentStart + dir * distanceToStop,
                                scope == PredictionScope::CueAndObject
                                    ? CollisionType::Rest : CollisionType::None});
                        return {};
                    }
                    if (remainingTravelY)
                        *remainingTravelY -= collisionDistance * travelY;
                    else
                        *remainingTravel -= collisionDistance;
                }

                if (!hit.valid)
                    return {};
                // The cue ball's rails before a ball: the faster it comes into
                // a rail, the deeper its center turns past the line (the line
                // is where a ball at the median speed turned).
                if (hit.type == CollisionType::Cushion && ignoreA == cueIndex && firstHit != nullptr && remainingTravel)
                {
                    const float into = -(dir.x * hit.normal.x + dir.y * hit.normal.y);
                    if (into > 0.05f)
                    {
                        const float depth = ReboundCalibration::contactDepth(
                            ReboundCalibration::arrivalSpeed(*remainingTravel, powerReferenceBounds) * into,
                            powerReferenceBounds);
                        // Never back past where this leg started.
                        const float along = std::max(depth / into,
                            EPS - static_cast<float>(cv::norm(hit.position - segmentStart)));
                        hit.position += dir * along;
                        *remainingTravel = std::max(0.0f, *remainingTravel - along);
                    }
                }
                // Draw the outgoing leg of the last rebound even without a power
                // reading. End at the next physical event without reflecting again.
                if (cushionContacts == MAX_CUSHION_CONTACTS && hit.type == CollisionType::Cushion)
                {
                    hit.type = CollisionType::None;
                    hit.normal = {};
                }

                if (bounce == 0 && firstHit != nullptr && hit.type != CollisionType::None)
                    *firstHit = hit;

                if (cv::norm(hit.position - segmentStart) > EPS)
                {
                    path.push_back({
                        segmentStart,
                        hit.position,
                        hit.type,
                        hit.normal
                        });
                }

                if (hit.type != CollisionType::Cushion)
                {
                    if (hit.type == CollisionType::Ball)
                    {
                        if (incomingAtBall != nullptr)
                            *incomingAtBall = dir;
                        if (remainingTravelY && scope == PredictionScope::CueAndObject)
                            remainingTravel = *remainingTravelY / std::abs(dir.y);
                    }
                    return hit;
                }

                ++cushionContacts;
                if (cushionContacts == MAX_CUSHION_CONTACTS && !livePreview)
                    return hit;

                if (bounce == 0 && firstHit != nullptr)
                {
                    remainingTravelY = ReboundCalibration::remainingVerticalTravel(
                        segmentStart, dir, hit.normal, powerReferenceBounds, shotPower);
                    if (remainingTravelY)
                        remainingTravel.reset();
                }

                if (remainingTravelY && (hit.normal.x != 0.0f || std::abs(hit.normal.y) != 1.0f))
                {
                    if (scope == PredictionScope::CueAndObject)
                        remainingTravel = *remainingTravelY / std::abs(dir.y);
                    remainingTravelY.reset();
                }

                if (remainingTravel)
                    *remainingTravel *= ReboundCalibration::cushionTravelRetention();

                // Allow the cue to return to the struck ball after a rebound.
                // The target trace ignores the cue's initial position because
                // the cue is moving after the collision.
                if (livePreview && ignoreA == cueIndex)
                    ignoreB = -1;

                const cv::Point2f incoming = dir;
                const auto reflected = reflect(dir, hit.normal);
                // The cue ball's rails before it meets a ball: cushion
                // friction with the spin carried from rail to rail (measured
                // only up to the first ball). A live profile rule, where one
                // is approved, still replaces the spin-free rebound.
                std::optional<cv::Point2f> profiled;
                if (profile && firstHit != nullptr)
                    profiled = profile->rebound(reflected, hit.normal, cushionContacts, previousNormal, shotPower);
                if (ignoreA == cueIndex && firstHit != nullptr && !profiled)
                {
                    auto cue = ReboundCalibration::cueRebound(incoming, hit.normal, sideSpin, reboundState);
                    // Follow or draw turns the first rail (both directions, so
                    // the learned side-spin cells see only the side spin).
                    if (cushionContacts == 1)
                    {
                        cue.direction = ReboundCalibration::followAtFirstRail(
                            cue.direction, incoming, hit.normal, sideSpin, verticalSpin, shotPower);
                        cue.withoutSpin = ReboundCalibration::followAtFirstRail(
                            cue.withoutSpin, incoming, hit.normal, sideSpin, verticalSpin, shotPower);
                    }
                    // The rail keeps only part of the speed, and so of the distance left.
                    if (remainingTravel)
                        *remainingTravel = ReboundCalibration::travelAfterCushion(
                            *remainingTravel, cue.speedShare, powerReferenceBounds);
                    dir = learned
                        ? learned->apply(cue.withoutSpin, cue.direction, hit.normal, incoming, cushionContacts - 1)
                        : cue.direction;
                }
                else if (ignoreA != cueIndex)
                {
                    // The struck ball leaves without side spin, and a rail
                    // rubs it as it rubs a cue ball struck at the center: of
                    // 163 rail rebounds of struck balls tracked in owner
                    // strokes of MatchLogs قيم-0001..0038 this friction law
                    // (fitted on cue balls only) left a median 0.28 degrees
                    // against 3.55 for the mirror drawn before, and put the
                    // end of the leg after the rail a median 1.8 px from
                    // where the ball went (12.5 before). The spin the rubbing
                    // gives it goes on to its next rail.
                    dir = ReboundCalibration::cueRebound(incoming, hit.normal, 0.0f, reboundState).direction;
                }
                else
                    dir = ReboundCalibration::adjustDirection(reflected, hit.normal, bounce,
                        firstHit != nullptr ? &firstHit->normal : nullptr,
                        shotPower, reboundState, ignoreA == cueIndex ? sideSpin : 0.0f,
                        ignoreA == cueIndex);

                if (profiled)
                    dir = *profiled;
                if (ignoreA == cueIndex && (firstHit == nullptr || profiled))
                {
                    const cv::Point2f beforeSpin = dir;
                    dir = ReboundCalibration::applySideSpin(dir, hit.normal, sideSpin, cushionContacts - 1);
                    if (learned && firstHit != nullptr)
                        dir = learned->apply(beforeSpin, dir, hit.normal, incoming, cushionContacts - 1);
                }
                previousNormal = hit.normal;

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
        cueTravel,
        &incomingDirection
    );

    if (!result.firstCollision.valid || scope == PredictionScope::CueCushions)
    {
        result.valid = !result.cuePath.empty() &&
            (result.firstCollision.valid || livePreview);
        return result;
    }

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

        // cueTravel now holds the distance the cue ball had left at the touch.
        const float distance = contactDistance(table, cueBall.radius, target.radius);
        const float shift = cueCushionContacts == 0 ? straightNoticeShift * distance
            : 0.5f * noticeDelay * (cueTravel
                ? ReboundCalibration::arrivalSpeed(*cueTravel, powerReferenceBounds)
                : typicalArrivalSpeed * ReboundCalibration::tableHeight(powerReferenceBounds));
        const cv::Point2f objectDirection = -noticedContactNormal(collision, incomingDirection, distance, shift);

        float transfer = incomingDirection.dot(
            objectDirection
        );

        if (transfer > EPS)
        {
            const auto remaining = incomingDirection - objectDirection * transfer;

            if (scope == PredictionScope::Full || scope == PredictionScope::CueAndObject)
            {
                int objectCushionContacts = 0;
                // The struck ball leaves with cos(cut) of the arriving speed;
                // the cloth slowing turns that into its distance.
                auto targetTravel = cueTravel;
                if (targetTravel)
                    *targetTravel = ReboundCalibration::travelAfterImpact(
                        *targetTravel, transfer, powerReferenceBounds);
                tracePath(
                    target.center,
                    objectDirection,
                    target.radius,
                    targetIndex,
                    cueIndex,
                    result.objectPath,
                    nullptr,
                    objectCushionContacts,
                    targetTravel
                );
            }

            // The cue ball leaves along the tangent and its rails after the
            // contact are mirrors plus the side-spin turn. Both were checked
            // on tracked shots from the measured contact geometry: a forward
            // (follow) curve did worse on held-out recordings than the
            // straight tangent (tools/tests/post_contact_path.py, 32
            // contacts), and the first-rebound or continued rail laws were no
            // better than this on 14 post-contact rebounds (mean error 3.75 and
            // 3.97 against 3.84 degrees, tools/tests/post_contact_rebounds.cpp).
            // Large misses after a contact come from the incoming line: a
            // degree off at a ball is magnified by the contact.
            if (cv::norm(remaining) > EPS)
            {
                if (cueTravel)
                    *cueTravel = ReboundCalibration::travelAfterImpact(
                        *cueTravel, static_cast<float>(cv::norm(remaining)), powerReferenceBounds);
                tracePath(
                    collision.position,
                    normalize(remaining),
                    cueBall.radius,
                    cueIndex,
                    targetIndex,
                    result.cuePath,
                    nullptr,
                    cueCushionContacts,
                    cueTravel
                );
            }
        }
    }

    result.valid = !result.cuePath.empty() || !result.objectPath.empty();

    return result;
}
