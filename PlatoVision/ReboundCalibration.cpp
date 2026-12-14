#include "ReboundCalibration.h"

#include <algorithm>
#include <cmath>

namespace
{
    constexpr float EPS = 0.001f;
    constexpr float RADIANS_TO_DEGREES = 57.2957795f;
    constexpr float RIGHT_OBLIQUE_SLOPE = 0.674653f;
    constexpr float RIGHT_OBLIQUE_MIN = 15.0f;
    constexpr float RIGHT_OBLIQUE_MAX = 30.0f;

    float calibrationWeight(float angle, float minAngle, float maxAngle)
    {
        constexpr float fadeDegrees = 2.0f;
        return std::clamp(
            std::min(angle - minAngle, maxAngle - angle) / fadeDegrees,
            0.0f, 1.0f);
    }

    // First rebound of a center-spin cue ball on any rail
    // (tools/tests/first_rebound_slope.py, 2026-12-04). Up to 28.66° from the
    // normal it keeps 0.68 of its tangential slope. Beyond that the share
    // rises like a ball sliding along the cushion: 1.055 - 0.205 / tan(angle).
    // Fitted on all four rails; the same values come back with any one
    // session or recording held out.
    constexpr float FIRST_STICK_SCALE = 0.68f;
    constexpr float FIRST_SLIDE_LIMIT = 1.055f;
    constexpr float FIRST_SLIDE_LOSS = 0.205f;
    constexpr float FIRST_SLIDE_DEGREES = 28.66f; // atan(0.205 / (1.055 - 0.68))

    float firstSlideSlopeScale(float tangential, float normalComponent)
    {
        if (tangential <= FIRST_SLIDE_LOSS / (FIRST_SLIDE_LIMIT - FIRST_STICK_SCALE) * normalComponent)
            return FIRST_STICK_SCALE;
        return FIRST_SLIDE_LIMIT - FIRST_SLIDE_LOSS * normalComponent / tangential;
    }

    // Second rebound on a rail at right angles to the first (a side rail then
    // an end rail, or an end rail then a side rail), center spin. In قيم-0027
    // (right then top, 30.0-55.4 degrees) and قيم-0028 (right then top, top or
    // bottom then right, right then bottom, 48.0-71.6 degrees) the second rail
    // kept the first-rail share of the slope from 38 degrees on, at both
    // charges, and right then top kept 0.803 below 38. Taper to a mirror just
    // outside the measured angles. The left rail and the angles below 38 on
    // any rail but the top are not measured yet.
    constexpr float SECOND_STICK_SCALE = 0.803f;
    constexpr float SECOND_CORNER_MIN_DEGREES = 27.98f;
    constexpr float SECOND_CORNER_MAX_DEGREES = 73.62f;
    // Side spin keeps the side-to-top law this one grew from (قيم-0027, up
    // to 55.4 degrees): see adjustDirection.
    constexpr float SECOND_TOP_SPIN_MAX_DEGREES = 57.4f;
    // A dial reading within this of the center is center spin (as in applySideSpin).
    constexpr float SIDE_SPIN_CENTER_NOISE = 0.025f;

    float secondCornerSlopeScale(float tangential, float normalComponent,
        float maxDegrees = SECOND_CORNER_MAX_DEGREES)
    {
        const float angle = std::atan2(tangential, normalComponent) * RADIANS_TO_DEGREES;
        const float weight = calibrationWeight(angle, SECOND_CORNER_MIN_DEGREES, maxDegrees);
        const float fitted = (std::max)(firstSlideSlopeScale(tangential, normalComponent), SECOND_STICK_SCALE);
        return 1.0f + weight * (fitted - 1.0f);
    }

    // Third and later rebounds, center spin (قيم-0027 and قيم-0028, 35 owner
    // strokes, charge 0.62-0.98, measured from the tracked path). After the
    // opposite rail, or one right-angle turn after it, the rail kept the
    // first-rail share (12 contacts at 29.6-47.7 degrees, within 0.13).
    // After two right-angle turns in a row it kept more of the slope, as if
    // the cushions had added running side: 0.8682 + 0.0973 / tan(angle), never
    // less than the first-rail share (29 contacts at 18.5-63.9 degrees). Taper
    // to a mirror just outside the measured angles. Only the cue ball: no
    // object ball has been measured past its second rail.
    constexpr float LATER_FIRST_MIN_DEGREES = 27.6f;
    constexpr float LATER_FIRST_MAX_DEGREES = 49.7f;
    constexpr float LATER_TWO_TURN_MIN_DEGREES = 16.5f;
    constexpr float LATER_TWO_TURN_MAX_DEGREES = 65.9f;
    constexpr float LATER_TWO_TURN_BASE = 0.8682f;
    constexpr float LATER_TWO_TURN_GAIN = 0.0973f;
    // Top, left, then right (sheet drawing 5) kept the first-rail share at
    // 48.8-50.2 degrees (قيم-0034) and 50.5-51.2 (قيم-0035, drawn at 51.3,
    // where the fade from 50.2 had left the line 1.9 degrees narrow).
    constexpr float LATER_TOP_LEFT_RIGHT_MAX_DEGREES = 53.3f;
    // The fourth rail after three right-angle turns in a row, full charge:
    // 1.183-1.184 of the slope, wider than a mirror, on seven strokes at
    // 25.0-35.1 degrees (قيم-0027 three, قيم-0034 four, both ways round).
    constexpr float LATER_THREE_TURN_SCALE = 1.184f;
    constexpr float LATER_THREE_TURN_MIN_DEGREES = 23.0f;
    constexpr float LATER_THREE_TURN_MAX_DEGREES = 37.1f;

    float laterSlopeScale(float tangential, float normalComponent, int cornerRun,
        float firstMaxDegrees, bool threeTurnsMeasured)
    {
        const float angle = std::atan2(tangential, normalComponent) * RADIANS_TO_DEGREES;
        const float firstShare = firstSlideSlopeScale(tangential, normalComponent);
        if (cornerRun == 0 || cornerRun == 1)
            return 1.0f + calibrationWeight(angle, LATER_FIRST_MIN_DEGREES, firstMaxDegrees)
                * (firstShare - 1.0f);
        if (cornerRun == 3 && threeTurnsMeasured)
            return 1.0f + calibrationWeight(angle, LATER_THREE_TURN_MIN_DEGREES, LATER_THREE_TURN_MAX_DEGREES)
                * (LATER_THREE_TURN_SCALE - 1.0f);
        if (cornerRun == 2 && tangential > EPS)
        {
            const float fitted = (std::max)(firstShare,
                LATER_TWO_TURN_BASE + LATER_TWO_TURN_GAIN * normalComponent / tangential);
            return 1.0f + calibrationWeight(angle, LATER_TWO_TURN_MIN_DEGREES, LATER_TWO_TURN_MAX_DEGREES)
                * (fitted - 1.0f);
        }
        return 1.0f;
    }

    bool sideRail(const cv::Point2f& normal) { return normal.y == 0.0f && std::abs(normal.x) == 1.0f; }
    bool endRail(const cv::Point2f& normal) { return normal.x == 0.0f && std::abs(normal.y) == 1.0f; }

    cv::Point2f normalize(const cv::Point2f& v)
    {
        float length = static_cast<float>(cv::norm(v));

        if (!std::isfinite(length) || length <= EPS)
            return {};

        return v * (1.0f / length);
    }
}

namespace ReboundCalibration
{
    ContactBounds contactBounds(const cv::Rect& tableRect)
    {
        if (tableRect.empty())
            return {};

        const float x = static_cast<float>(tableRect.x);
        const float y = static_cast<float>(tableRect.y);
        const float w = static_cast<float>(tableRect.width);
        const float h = static_cast<float>(tableRect.height);

        // Reference calibration geometry
        constexpr float REF_X = 191.0f;
        constexpr float REF_Y = 638.0f;
        constexpr float REF_W = 697.0f;
        constexpr float REF_H = 1360.0f;

        constexpr float REF_LEFT = 226.5f;
        constexpr float REF_RIGHT = 849.0f;
        constexpr float REF_TOP = 675.5f;
        constexpr float REF_BOTTOM = 1959.5f;

        const float scaleX = w / REF_W;
        const float scaleY = h / REF_H;

        const float calibratedLeft =
            x + (REF_LEFT - REF_X) * scaleX;

        const float calibratedRight =
            x + (REF_RIGHT - REF_X) * scaleX;

        const float calibratedTop =
            y + (REF_TOP - REF_Y) * scaleY;

        const float calibratedBottom =
            y + (REF_BOTTOM - REF_Y) * scaleY;

        ContactBounds bounds;
        bounds.reference = cv::Rect2f(
            calibratedLeft,
            calibratedTop,
            calibratedRight - calibratedLeft,
            calibratedBottom - calibratedTop
        );

        bounds.legacyMeasured = bounds.measured = bounds.reference;
        constexpr float referenceAspectRatio = REF_H / REF_W;
        if (std::abs(h / w - referenceAspectRatio) <= 0.05f * referenceAspectRatio)
        {
            // Cue-ball center contact planes fitted in the portrait recording geometry.
            const float measuredLeft = x + 0.03363165f * w;
            const float measuredRight = x + 0.95295542f * w;
            const float measuredTop = y + 0.01471454f * h;
            const float measuredBottom = y + 0.97702868f * h;
            bounds.legacyMeasured = cv::Rect2f(
                measuredLeft, measuredTop,
                measuredRight - measuredLeft, measuredBottom - measuredTop);
            // Where the cue ball's center turned: the meeting points of the
            // tracked lines into and out of 282 owner contacts on rails 1-3
            // (قيم-0026 to قيم-0036, every charge), as medians from the lines
            // drawn before, which were the mean of the planes above and the
            // first contacts of the first two live sessions. Those put the
            // left, top and bottom lines 5.5, 3.6 and 4.9 px outside where
            // the ball turned and the right one 0.8 px. With each match held
            // out in turn the medians moved by at most 0.9 px and the line
            // met the second rail 10.9 -> 8.2 px and the third 12.3 -> 9.3 px
            // from where the ball did (median). A faster ball turns deeper
            // (about 3.6 px per 1000 px/s into the rail): contactDepth.
            // Those tracks were of the logged motion center, 1.0 px left of
            // and 3.25 px above the center of the ball's outline on moving
            // frames at every speed; the line starts at the outline center
            // (cueCenter), so the lines sit 1.0 px right and 3.25 px lower on
            // the 697 x 1360 reference table.
            const float left = x + 0.0482324f * w;
            const float right = x + 0.9532153f * w;
            const float top = y + 0.0206329f * h;
            const float bottom = y + 0.9733794f * h;
            bounds.measured = {left, top, right - left, bottom - top};
        }
        return bounds;
    }

    cv::Point2f adjustDirection(
        cv::Point2f dir,
        cv::Point2f normal,
        int reboundIndex,
        const cv::Point2f* firstNormal,
        std::optional<float> shotPower,
        ReboundState& state,
        float sideSpin,
        bool cueBall)
    {
        // The second-rail corner law was measured on center-spin strokes. On
        // 52 owner full side-spin strokes (قيم-0001..0026, replayed with
        // learning off) it drew the second rail worse than the laws before it
        // (mean exit error 1.24 -> 1.30 degrees; left spin at full charge
        // -0.28 -> +0.93), so with side spin those laws stay.
        const bool sideSpinUsed = std::abs(sideSpin) > SIDE_SPIN_CENTER_NOISE;

        // Calibrate direct rebounds between the horizontal cushions.
        constexpr float firstBounceSlopeScale = FIRST_STICK_SCALE;
        constexpr float secondBounceSlopeScale = 0.38f;
        const bool horizontalCushion =
            normal.x == 0.0f && std::abs(normal.y) == 1.0f;
        if (firstNormal != nullptr && horizontalCushion)
        {
            if (reboundIndex == 0)
            {
                // The end rails follow the same law as the side rails. It used
                // to fade to a mirror beyond 29.24°, but bottom-rail shots at
                // 30.1-32.1° (2026-12-03, 52-98% charge) kept 0.69-0.72 of the
                // slope and were drawn 3-9° too wide.
                dir = normalize({ dir.x * firstSlideSlopeScale(std::abs(dir.x), std::abs(dir.y)), dir.y });
                state.firstCalibratedNormalY = normal.y;
            }
            else if (reboundIndex == 1 &&
                normal.y == -state.firstCalibratedNormalY)
            {
                // Measured second contacts on the opposite end rail.
                const float measuredLimit = normal.y > 0.0f ? 11.49f : 10.20f;
                const float angle = std::atan2(std::abs(dir.x), std::abs(dir.y))
                    * RADIANS_TO_DEGREES;
                constexpr float fadeDegrees = 2.0f;
                const float weight = 1.0f - std::clamp((angle - measuredLimit) / fadeDegrees, 0.0f, 1.0f);
                if (weight > 0.0f)
                    dir = normalize({ dir.x * (1.0f + weight * (secondBounceSlopeScale - 1.0f)), dir.y });
            }
            else if (reboundIndex == 1 &&
                std::abs(firstNormal->x) == 1.0f && firstNormal->y == 0.0f)
            {
                // A side rail then an end rail (secondCornerSlopeScale). With
                // side spin only the top rail has it, up to 57.4 degrees.
                float scale = 1.0f;
                if (!sideSpinUsed)
                    scale = secondCornerSlopeScale(std::abs(dir.x), std::abs(dir.y));
                else if (normal.y == 1.0f)
                    scale = secondCornerSlopeScale(std::abs(dir.x), std::abs(dir.y), SECOND_TOP_SPIN_MAX_DEGREES);
                if (normal.y == -1.0f)
                {
                    // Side-to-bottom sequences share this response. Fit by
                    // recording group and taper only just outside the measured
                    // angle interval.
                    const float angle = std::atan2(std::abs(dir.x), std::abs(dir.y))
                        * RADIANS_TO_DEGREES;
                    const float weight = calibrationWeight(angle, 33.35f, 55.98f);
                    const float fittedScale = 0.85478f + 0.00603f * (angle - 45.0f);
                    scale += weight * (fittedScale - scale);
                }
                if (scale != 1.0f)
                    dir = normalize({ dir.x * scale, dir.y });
            }
        }

        if (!horizontalCushion)
        {
            if (reboundIndex == 0 && firstNormal != nullptr &&
                normal.y == 0.0f && std::abs(normal.x) == 1.0f &&
                std::abs(dir.x) > EPS)
            {
                const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                    * RADIANS_TO_DEGREES;
                const bool leftCushion = normal.x == 1.0f;
                float slopeScale = 1.0f;

                // Fit the left-cushion trials recorded near maximum power.
                if (leftCushion && shotPower && *shotPower >= 0.95f &&
                    *shotPower <= 1.0f && angle >= 16.0f && angle <= 49.0f)
                {
                    slopeScale = 0.58956f + 0.0066114f * angle;
                    // Refine the oblique window using the measured cross-table shots.
                    const float obliqueWeight = calibrationWeight(angle, 38.0f, 49.0f);
                    if (obliqueWeight > 0.0f)
                    {
                        const float fittedScale = 0.85128f + 0.006421f * (angle - 45.0f);
                        slopeScale += obliqueWeight * (fittedScale - slopeScale);
                    }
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

                if (leftCushion)
                {
                    // Older direct trials at 49.6 and 54.3 degrees give a
                    // median outgoing/incoming tangential slope ratio of 0.897.
                    const float weight = calibrationWeight(angle, 47.5f, 56.5f);
                    slopeScale += weight * (0.897f - slopeScale);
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
                        const float obliqueWeight =
                            calibrationWeight(angle, RIGHT_OBLIQUE_MIN, RIGHT_OBLIQUE_MAX);
                        if (obliqueWeight > 0.0f)
                        {
                            const float obliqueAngle = std::atan(RIGHT_OBLIQUE_SLOPE * reflectedSlope)
                                * RADIANS_TO_DEGREES;
                            fittedAngle += obliqueWeight * (obliqueAngle - fittedAngle);
                        }
                        const float outgoingAngle =
                            baselineAngle + weight * (fittedAngle - baselineAngle);
                        slopeScale =
                            std::tan(outgoingAngle / RADIANS_TO_DEGREES) / reflectedSlope;
                    }
                    // Tracked center shots at 51.7, 54.0 and 55.1 degrees, one in
                    // each of three recordings, kept 0.898, 0.907 and 0.926 of the
                    // slope, as the left rail does here (0.897); the curve above
                    // took 0.80 and drew them 2-3 degrees too narrow.
                    const float steepWeight = calibrationWeight(angle, 47.5f, 57.711874f);
                    slopeScale += steepWeight * (0.907f - slopeScale);
                }

                // Beyond the slide angle every rail keeps the same sliding slope;
                // the side-rail curves above join it over the two degrees before.
                const float slideWeight =
                    std::clamp((angle - (FIRST_SLIDE_DEGREES - 2.0f)) / 2.0f, 0.0f, 1.0f);
                slopeScale += slideWeight *
                    (firstSlideSlopeScale(std::abs(dir.y), std::abs(dir.x)) - slopeScale);

                if (slopeScale != 1.0f)
                    dir = normalize({ dir.x, dir.y * slopeScale });
            }

            if (reboundIndex == 0)
                state.firstHitLeftCushion = normal.x == 1.0f && normal.y == 0.0f;

            // Live replays with no readable charge also matched this
            // left-to-right correction within its measured angular range.
            if (reboundIndex == 1 && firstNormal != nullptr && state.firstHitLeftCushion &&
                normal.x == -1.0f && normal.y == 0.0f &&
                (!shotPower || (*shotPower >= 0.95f && *shotPower <= 1.0f)))
            {
                const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                    * RADIANS_TO_DEGREES;
                if (angle <= 27.0f)
                {
                    // At 3.15 degrees the recorded outgoing slope was 0.53
                    // of the incoming slope. Join the existing fit at 7 degrees.
                    const float shallow = std::clamp((7.0f - angle) / (7.0f - 3.15f), 0.0f, 1.0f);
                    const float slopeScale = 0.37438f + (0.53f - 0.37438f) * shallow
                        + 0.025564f * std::max(angle - 16.0f, 0.0f);
                    dir = normalize({ dir.x, dir.y * slopeScale });
                }
            }

            if (reboundIndex == 1 && firstNormal != nullptr &&
                (*firstNormal).x == -1.0f && (*firstNormal).y == 0.0f &&
                normal.x == 1.0f && normal.y == 0.0f)
            {
                // Second rebound from the left rail after a right-rail rebound.
                const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                    * RADIANS_TO_DEGREES;
                // The second session measured 7.01 -> 2.50 degrees on this rail.
                // Blend its near-normal slope into the established oblique fit.
                const float shallow = std::clamp((10.30f - angle) / (10.30f - 7.01f), 0.0f, 1.0f);
                const float weight = std::clamp((27.989577f - angle) / 2.0f, 0.0f, 1.0f);
                if (weight > 0.0f)
                {
                    const float fittedSlopeScale = 0.425689f + (0.356f - 0.425689f) * shallow;
                    const float slopeScale = 1.0f + weight * (fittedSlopeScale - 1.0f);
                    dir = normalize({ dir.x, dir.y * slopeScale });
                }
            }

            if (reboundIndex == 1 && !sideSpinUsed && firstNormal != nullptr &&
                firstNormal->x == 0.0f && std::abs(firstNormal->y) == 1.0f &&
                normal.y == 0.0f && std::abs(normal.x) == 1.0f)
            {
                // An end rail then a side rail (secondCornerSlopeScale), center spin.
                const float scale = secondCornerSlopeScale(std::abs(dir.y), std::abs(dir.x));
                if (scale != 1.0f)
                    dir = normalize({ dir.x, dir.y * scale });
            }

            if (reboundIndex == 2 && firstNormal != nullptr && normal == *firstNormal &&
                state.previousNormal == normal * -1.0f && normal.y == 0.0f && std::abs(normal.x) == 1.0f)
            {
                // Fit the outgoing angle on 21 recorded alternating side-rail
                // shots. The tangential slope rises after the near-normal band.
                constexpr float lastMeasuredAngle = 11.28f;
                constexpr float fadeDegrees = 2.0f;
                const float angle = std::atan2(std::abs(dir.y), std::abs(dir.x))
                    * RADIANS_TO_DEGREES;
                const float weight = 1.0f - std::clamp((angle - lastMeasuredAngle) / fadeDegrees, 0.0f, 1.0f);
                if (weight > 0.0f)
                {
                    const float measuredAngle = (std::min)(angle, lastMeasuredAngle);
                    const float slope = 0.441548f + 0.056286f * (std::max)(0.0f, measuredAngle - 5.120944f);
                    dir = normalize({ dir.x, dir.y * (1.0f + weight * (slope - 1.0f)) });
                }
            }
        }

        const bool straightRail = sideRail(normal) || endRail(normal);
        if (!straightRail)
            state.cornerRun = -1;
        else if (reboundIndex == 0)
            state.cornerRun = 0;
        else if (state.previousNormal == normal * -1.0f)
            state.cornerRun = 0;
        else if (state.cornerRun >= 0 && (sideRail(normal) != sideRail(state.previousNormal)))
            ++state.cornerRun;
        else
            state.cornerRun = -1;

        if (reboundIndex >= 2 && !sideSpinUsed && cueBall && straightRail)
        {
            const bool side = sideRail(normal);
            const float tangential = std::abs(side ? dir.y : dir.x);
            const float normalComponent = std::abs(side ? dir.x : dir.y);
            const bool topLeftRight = reboundIndex == 2 && firstNormal != nullptr &&
                *firstNormal == cv::Point2f(0.0f, 1.0f) && state.previousNormal == cv::Point2f(1.0f, 0.0f) &&
                normal == cv::Point2f(-1.0f, 0.0f);
            const bool fullCharge = shotPower && *shotPower >= 0.95f && *shotPower <= 1.0f;
            const float scale = laterSlopeScale(tangential, normalComponent, state.cornerRun,
                topLeftRight ? LATER_TOP_LEFT_RIGHT_MAX_DEGREES : LATER_FIRST_MAX_DEGREES,
                reboundIndex == 3 && fullCharge);
            if (scale != 1.0f)
                dir = normalize(side ? cv::Point2f{ dir.x, dir.y * scale } : cv::Point2f{ dir.x * scale, dir.y });
        }
        state.previousNormal = normal;
        return dir;
    }

    cv::Point2f applySideSpin(cv::Point2f outgoing, cv::Point2f normal, float sideSpin, int priorContacts)
    {
        constexpr float centerNoise = 0.025f;
        if (!std::isfinite(sideSpin) || std::abs(sideSpin) <= centerNoise)
            return outgoing;

        // Change tangent/normal slope. The two video-matched left-cushion
        // launches at x = -0.56 give gains 0.38 and 0.46 per dial radius.
        constexpr float slopePerRadius = 0.42f;
        // Later contacts, fitted to 50 dial-read second and third contacts in
        // six sessions (tools/tests/fit_side_spin.py). They replace one
        // retention factor of 0.83, which overstated the third contact.
        constexpr float secondContactGain = 0.3916f;
        // Check spin at a second contact off a side or bottom rail. All five
        // dial-read cases needed less than the running gain (0.000-0.294,
        // median 0.228): five rebounds in four live sessions, each session
        // held out in turn, mean error 5.35 -> 1.94 degrees, better on all
        // five (tools/tests/second_contact_check.py; one more left out, a
        // 39.8-degree tracking fault). Running second contacts near it need
        // 0.38-0.43, so the check gain is reached over the first degree from
        // the normal, where the two meet. Few cases: experimental.
        constexpr float secondCheckGain = 0.228f;
        constexpr float secondCheckBlendSlope = 0.0174551f; // tan(1 degree)
        // Check spin at a second contact on the top rail (no measured case),
        // and running spin from the fourth contact on (none measured either).
        constexpr float secondTopGain = 0.0914f;
        constexpr float laterRunningGain = 0.1379f;
        // Running spin at the third contact, and at a second contact on the
        // top rail, by the spin-free outgoing angle a from the normal: 0.240
        // up to 37 degrees, falling to none at 50.5 and the other way beyond
        // (at most half). Check spin adds 0.315 at the third contact and 0.245
        // from the fourth on. Fitted on 81 dial-read rebounds from two
        // sources, 45 in eight live sessions and 36 in three video
        // recordings; each session or recording held out in turn: mean error
        // 1.33 -> 0.89 degrees, median 0.63 -> 0.22, better at every arriving
        // speed (tools/tests/later_contact_spin.py --top-second). The old
        // constants (0.138 at the third contact, 0.091 at the second on the
        // top rail) were right near 45 degrees only: a third running rebound
        // at 24-34 degrees left about 2.2 degrees wider than drawn, in every
        // recording.
        constexpr float fadingRunningGain = 0.240f;
        constexpr float fadingRunningFull = 37.0f;
        constexpr float fadingRunningZero = 50.5f;
        constexpr float thirdCheckGain = 0.315f;
        constexpr float laterCheckGain = 0.245f;
        // Spin that narrows the rebound opposes the ball's motion along the
        // rail and keeps about a third of its effect at the first contact.
        // Fitted to 91 dial-read contacts and checked on each held-out session.
        constexpr float firstCheckScale = 0.3353f;
        // First contacts near a perpendicular rebound: the gain at the normal,
        // and the spin-free outgoing angle where the full gains apply. The
        // gain each rebound needed rises from about 0.35 at the normal to
        // the full running gain near 9 degrees, and check spin falls to its
        // own by then. Fitted on 138 dial-read first rebounds (98 in 13 live
        // sessions, 40 tracked in six recordings), each session or recording
        // held out in turn (G0 0.350-0.365, B 8.5-9 in every fold): within 5
        // degrees of the normal mean error 1.91 -> 0.60 degrees (24, better
        // on 22), 5-10 degrees 0.95 -> 0.65 (30), all 1.11 -> 0.81; better
        // at every charge and arriving speed (tools/tests/first_contact_spin.py).
        constexpr float firstPerpendicularGain = 0.365f;
        constexpr float firstBlendSlope = 0.158384f; // tan(9 degrees)
        const cv::Point2f tangent(normal.y, -normal.x);
        const bool widens = outgoing.dot(tangent) * sideSpin * outgoing.dot(normal) > 0.0f;
        // Near a perpendicular rebound nothing moves along the rail to oppose
        // the spin, so the check scale is blended in over the first 5 degrees.
        const float tangentSlope = std::abs(outgoing.dot(tangent)) /
            (std::max)(std::abs(outgoing.dot(normal)), EPS);
        const float checkBlend = std::clamp(tangentSlope / 0.0874887f, 0.0f, 1.0f); // tan(5 degrees)

        const float outgoingAngle = std::atan2(std::abs(outgoing.dot(tangent)), std::abs(outgoing.dot(normal)))
            * RADIANS_TO_DEGREES;
        const bool secondTop = priorContacts == 1 && normal.y > 0.0f;
        float gain = secondContactGain;
        if (priorContacts == 2 || secondTop)
        {
            // Check spin blends in from the running gain at a perpendicular
            // rebound, where the two meet.
            const float running = fadingRunningGain * std::clamp(
                (fadingRunningZero - outgoingAngle) / (fadingRunningZero - fadingRunningFull), -0.5f, 1.0f);
            const float check = secondTop ? secondTopGain : thirdCheckGain;
            gain = widens ? running : fadingRunningGain + checkBlend * (check - fadingRunningGain);
        }
        else if (priorContacts >= 3)
            gain = widens ? laterRunningGain : laterRunningGain + checkBlend * (laterCheckGain - laterRunningGain);
        else if (!widens)
            gain = secondContactGain + std::clamp(tangentSlope / secondCheckBlendSlope, 0.0f, 1.0f) *
                (secondCheckGain - secondContactGain);
        if (((priorContacts == 1 && !secondTop) || priorContacts >= 3) && widens)
        {
            // At a second contact off the top rail (and the fourth on, not measured) running
            // spin turns the ball less the more it runs along the rail: full
            // effect up to 42 degrees from the normal, none at 52, and half of
            // it the other way beyond 57. Fitted on 119 tracked rebounds of four
            // recordings, each held out in turn: mean error 1.77 -> 1.38
            // degrees, and at second end-rail contacts beyond 50 degrees
            // 5.17 -> 1.40 (tools/tests/rebound_cells.py).
            gain *= (std::max)(-0.5f, 1.0f - (std::max)(0.0f, outgoingAngle - 42.0f) / 10.0f);
        }
        if (priorContacts == 0)
        {
            float base = slopePerRadius;
            if (normal.y == 0.0f)
            {
                // First side-cushion contacts in session 1796113462902239.
                // Taper outside the observed outgoing-angle range.
                const float angle = std::atan2(std::abs(outgoing.y), std::abs(outgoing.x)) * RADIANS_TO_DEGREES;
                const float coverage = calibrationWeight(angle, 0.0f, 51.75f);
                base += coverage * (0.466f - slopePerRadius);
            }
            // Running spin turns a first rebound 14% more than the base up to
            // 20 degrees from the normal (spin-free outgoing angle), 24% more
            // at 22.5, then 0.016 of the base less per degree (1.0 at 37.5,
            // 0.8 at 50). Refitted with the sliding first-rebound law
            // (firstSlideSlopeScale), which leaves the side rails narrower
            // beyond 28.66 degrees in: 130 running first rebounds in 17
            // sessions or recordings, each held out in turn (the same values
            // in 16 folds), mean error 0.92 -> 0.69 degrees against the old
            // fade on the new law, beyond 20 degrees 1.00 -> 0.42 (51, better
            // on 46) (tools/tests/first_contact_spin.py --fit-taper). The fade from
            // 1.14 to 1.0 between 20 and 30 degrees it replaces leaned on the
            // old side-rail curves.
            constexpr float runningPeak = 1.24f;
            constexpr float runningPeakAngle = 22.5f;
            constexpr float runningFallPerDegree = 0.016f;
            const float runningScale = outgoingAngle <= runningPeakAngle
                ? 1.14f + (runningPeak - 1.14f) *
                    std::clamp((outgoingAngle - 20.0f) / (runningPeakAngle - 20.0f), 0.0f, 1.0f)
                : (std::max)(0.0f, runningPeak - runningFallPerDegree * (outgoingAngle - runningPeakAngle));
            const float full = widens ? base * runningScale : base * firstCheckScale;
            // Near a perpendicular rebound the spin alone sets the angle, and
            // it turns the ball less: running and check spin both start from
            // firstPerpendicularGain and reach their full gains 9 degrees from
            // the normal (firstBlendSlope). The old blend started at the base
            // and ran over 5 degrees; all 15 such rebounds under 5 degrees in
            // four live sessions left 0.9-3.7 degrees narrower than drawn.
            const float firstBlend = std::clamp(tangentSlope / firstBlendSlope, 0.0f, 1.0f);
            gain = firstPerpendicularGain + firstBlend * (full - firstPerpendicularGain);

            if (!widens)
            {
                // Check spin from 38.5 degrees spin-free on does not turn the
                // first rebound at all: nine owner strokes on the right rail
                // at 38.5-40.8 (قيم-0034, قيم-0035, dial 0.31-0.58, charge
                // 0.68-0.98) left where a center ball goes, as did one on the
                // top rail at 59.4 and one on the left at 77.8 (قيم-0019,
                // قيم-0016); the gain above drew them 1.8-3.4 degrees too
                // narrow. Near the normal (under 3 degrees, ten strokes) the
                // gain above holds; 3-38 degrees is not measured.
                gain *= 1.0f - calibrationWeight(outgoingAngle, 36.5f, 79.8f);
            }
            else if (normal.y == 0.0f && std::abs(sideSpin) < 0.55f)
            {
                // Half running spin off a side rail turns the ball less than
                // its share of full spin: dial 0.35-0.42 at 40.0-47.5 degrees
                // spin-free (قيم-0034, six strokes, charge 0.68-0.98) left
                // 1.5-2.5 degrees narrower than drawn. The turn grows with
                // the dial past 0.26 and meets full spin (0.58-0.62, measured
                // right at these angles) at 0.55; each stroke held out in
                // turn gave 0.25-0.27 and mean error 1.94 -> 0.42 degrees.
                const float dial = std::abs(sideSpin);
                const float share = std::clamp(0.55f * (dial - 0.26f) / (0.29f * dial), 0.0f, 1.0f);
                gain *= 1.0f + calibrationWeight(outgoingAngle, 38.0f, 49.5f) * (share - 1.0f);
            }
        }
        // Ease out of the center deadband so moving the marker across one
        // threshold cannot jump the end of a long rebound by several pixels.
        const float weight = std::clamp((std::abs(sideSpin) - centerNoise) / (0.08f - centerNoise), 0.0f, 1.0f);
        return normalize(outgoing + tangent * (outgoing.dot(normal) * gain *
            std::clamp(sideSpin, -1.0f, 1.0f) * weight));
    }

    std::optional<float> shotTravelDistance(
        const cv::Rect2f& powerReferenceBounds, std::optional<float> shotPower)
    {
        if (!shotPower || !std::isfinite(*shotPower) || *shotPower < 0.0f ||
            *shotPower > 1.0f || !std::isfinite(powerReferenceBounds.height) ||
            powerReferenceBounds.height <= 0.0f)
            return std::nullopt;

        // Normalize by the reference rail span. Fitted to where the cue ball
        // stopped (or, for shots that reached a ball, where its measured speed
        // would have carried it) in 132 tracked shots of four recordings,
        // power 0.46-0.98, each recording held out in turn
        // (tools/tests/cue_travel.py --keep=1.0). The budget is spent along
        // the path; the cue ball's rails before a ball keep the distance of
        // the speed they leave (travelAfterCushion). Its launch speed matched
        // the speed this budget rolls from within 5% at every charge (126
        // owner shots, قيم-0026 to قيم-0036).
        constexpr float travelAtZero = -0.24253f;
        constexpr float travelPerPower = 2.54538f;
        constexpr float minMeasuredPower = 0.40f;
        if (*shotPower < minMeasuredPower)
        {
            // Below the measured range, approximate roll distance by kinetic
            // energy and anchor the estimate to the lowest measured pull.
            const float fraction = *shotPower / minMeasuredPower;
            return fraction * fraction * (travelPerPower * minMeasuredPower + travelAtZero) *
                powerReferenceBounds.height;
        }
        return (travelPerPower * *shotPower + travelAtZero) * powerReferenceBounds.height;
    }

    float cushionTravelRetention()
    {
        // The share of the distance budget left after a rail for an object
        // ball, and for the cue ball after a ball (not measured; the cue
        // ball's rails before a ball use travelAfterCushion). The old 0.85939
        // drew stopped full-power shots about 0.33 table heights short. Seven
        // shots that stopped after 2-5 rails put the best free fit at 1.01-1.06
        // per held-out recording; a rail cannot add travel, so it is held at 1.
        return 1.0f;
    }

    namespace
    {
        // The cloth slowing of travelAfterImpact: c + k v.
        constexpr double slowingPerSpeed = 0.717;      // 1/s
        constexpr double slowingAtRest = 0.041;        // table heights / s^2

        // The power reference span is the contact-line height of the
        // reference table: (1959.5 - 675.5) / 1360 of the table height.
        double heightOf(const cv::Rect2f& powerReferenceBounds)
        {
            return powerReferenceBounds.height * (1360.0 / 1284.0);
        }

        // How far a ball starting at `speed` pixels per second rolls.
        double rollDistance(double speed, const cv::Rect2f& powerReferenceBounds)
        {
            const double k = slowingPerSpeed;
            const double c = slowingAtRest * heightOf(powerReferenceBounds);
            return speed <= 0.0 ? 0.0 : speed / k - (c / (k * k)) * std::log1p(k * speed / c);
        }

        // The speed that rolls `remaining` pixels; rollDistance is increasing, so bisect.
        double speedFor(double remaining, const cv::Rect2f& powerReferenceBounds)
        {
            double lo = 0.0, hi = std::max(1.0, slowingPerSpeed * remaining +
                slowingAtRest * heightOf(powerReferenceBounds) / slowingPerSpeed);
            while (rollDistance(hi, powerReferenceBounds) < remaining)
                hi *= 2.0;
            for (int i = 0; i < 60; ++i)
            {
                const double mid = 0.5 * (lo + hi);
                (rollDistance(mid, powerReferenceBounds) < remaining ? lo : hi) = mid;
            }
            return 0.5 * (lo + hi);
        }

        // The distance left to roll at `speedShare` of the speed that had
        // `remaining` to go, the share as given.
        float travelAtSpeedShare(float remaining, float speedShare, const cv::Rect2f& powerReferenceBounds)
        {
            if (!(remaining > 0.0f) || !(speedShare > 0.0f) || !std::isfinite(remaining) || !std::isfinite(speedShare))
                return 0.0f;
            if (!std::isfinite(powerReferenceBounds.height) || powerReferenceBounds.height <= 0.0f)
                return remaining * speedShare;
            return static_cast<float>(rollDistance(
                speedFor(remaining, powerReferenceBounds) * speedShare, powerReferenceBounds));
        }
    }

    float travelAfterImpact(float remaining, float speedShare, const cv::Rect2f& powerReferenceBounds)
    {
        if (!(remaining > 0.0f) || !(speedShare > 0.0f) || !std::isfinite(remaining))
            return 0.0f;
        speedShare = std::min(speedShare, 1.0f);
        // Slowing on the cloth = c + k v (table heights and seconds), from
        // 158 cue-ball legs between rails before any ball contact in four
        // recordings (tools/tests/cue_travel.py: 0.041 + 0.717 v). Almost all
        // of it grows with speed, so the distance left grows nearly in step
        // with speed, not with its square. The struck ball's and the cue
        // ball's speeds after the impact are the arriving speed times cos and
        // sin of the cut (the cue ball's measured 0.97 sin over 28 contacts).
        //
        // Against 13 shots whose cue ball stopped on the table after hitting
        // a ball (tools/tests/cue_after_contact.py, distance after the
        // contact): median |log(drawn/measured)| 1.37 with the old split by
        // kinetic energy (sin^2: drawn about 4x short) and 0.39 with this
        // one, 0.39 / 0.59 / 0.40 in the three recordings that have such
        // shots; nothing here was fitted to them.
        return travelAtSpeedShare(remaining, speedShare, powerReferenceBounds);
    }

    float travelAfterCushion(float remaining, float speedShare, const cv::Rect2f& powerReferenceBounds)
    {
        // 83 owner strokes that rolled to rest touching no ball (قيم-0026 to
        // قيم-0036, 79 off three rails or more, charge 0.62-0.98): with the
        // rails taking nothing the line ran a median 314 px past where the
        // ball stopped along its path, with the cushion's share as is 111 px
        // short, and with this factor (fitted, median |log(drawn/real)|) 1 px,
        // |error| median 19 px and p90 53 px. Each match held out in turn:
        // 19 and 70 px. The angle fit leaves the speed's scale free; this
        // sets it from where the balls stopped.
        //
        // The share is not capped at 1: on the running side of a shallow
        // contact the rail turns side spin into speed (cueRebound's share
        // over 1), and the ball leaves faster than it came. 11 full-charge
        // strokes with full side spin that rolled to rest off 3-5 rails in
        // قيم-0005..0016 (not used for anything above) stopped a median
        // 221 px past the capped line along their paths, 73 px uncapped; the
        // 26 strokes above with such a contact 46 and 2 px; the 58 without
        // spin unchanged in median.
        constexpr float cushionSpeedFactor = 1.0326f;
        return travelAtSpeedShare(remaining, speedShare * cushionSpeedFactor, powerReferenceBounds);
    }

    float arrivalSpeed(float remaining, const cv::Rect2f& powerReferenceBounds)
    {
        if (!(remaining > 0.0f) || !std::isfinite(remaining) ||
            !std::isfinite(powerReferenceBounds.height) || powerReferenceBounds.height <= 0.0f)
            return 0.0f;
        return static_cast<float>(speedFor(remaining, powerReferenceBounds));
    }

    float tableHeight(const cv::Rect2f& powerReferenceBounds)
    {
        return static_cast<float>(heightOf(powerReferenceBounds));
    }

    float contactDepth(float normalSpeed, const cv::Rect2f& powerReferenceBounds)
    {
        // 310 owner contacts on rails 1-3 (قيم-0026 to قيم-0036, every
        // charge): where the tracked line into each contact met the one out
        // of it, against the speed into the rail along its normal. The center
        // turned 3.63 px deeper per 1000 px/s (wall offsets fitted alongside;
        // residual sd 3.74 -> 3.27 px), about 2 px before the line below
        // 400 px/s and 2.6 px past it above 1400. The rail lines are those
        // contacts' medians, at 930 px/s. Pixels and speeds are on the
        // 1360-px reference table and scale with it.
        if (!std::isfinite(normalSpeed))
            return 0.0f;
        const double height = heightOf(powerReferenceBounds);
        if (!std::isfinite(height) || height <= 0.0)
            return 0.0f;
        constexpr double depthPerSpeed = 3.63 / 1000.0;   // px per px/s
        constexpr double speedOnTheLine = 930.0;           // px/s
        return static_cast<float>(depthPerSpeed * (normalSpeed - speedOnTheLine * height / 1360.0));
    }

    std::optional<float> remainingVerticalTravel(
        const cv::Point2f& start,
        const cv::Point2f& direction,
        const cv::Point2f& normal,
        const cv::Rect2f& powerReferenceBounds,
        std::optional<float> shotPower)
    {
        if (normal.x == 0.0f && std::abs(normal.y) == 1.0f &&
            shotPower && *shotPower >= 0.40f && *shotPower <= 1.0f &&
            std::abs(direction.x) <= 0.18f * std::abs(direction.y) &&
            std::abs(start.y - (powerReferenceBounds.y + 0.5f * powerReferenceBounds.height))
            <= 0.05f * powerReferenceBounds.height)
        {
            constexpr float referenceRailSpan = 607.0f;
            // Fade out the low-power correction by the middle of the measured range.
            const float lowPowerCorrection =
                20.0f * std::clamp((0.50f - *shotPower) / 0.10f, 0.0f, 1.0f);
            const float referenceTravel =
                1611.12f * *shotPower - 501.12f + lowPowerCorrection;
            return referenceTravel * powerReferenceBounds.height / referenceRailSpan;
        }
        return std::nullopt;
    }

    namespace
    {
        // The cue ball against a cushion, fitted (least squares, soft L1) to
        // 683 owner rebounds of 242 strokes on rails 1-5: قيم-0026 to قيم-0036
        // and the side/top spin clips. Each match held out in turn, the share
        // of rebounds off by a degree or more fell from 19% (the laws before
        // it) to 6%, on every rail order; fitted on 0026-0036 alone it took
        // the 0001-0025 spin clips from 24% to 10%. No center-spin bias by
        // rail or power (about -0.1 degrees).
        constexpr float CUE_RESTITUTION = 0.9494f;
        constexpr float CUE_FRICTION = 0.1915f;
        // The rubbing that stops the slide changes the spin's surface speed
        // this many times as much as it changes the ball's own speed along
        // the rail (a solid ball would give 2.5).
        constexpr float CUE_SPIN_COUPLING = 1.702f;
        // Surface speed at a full dial, in units of the ball's speed; the
        // sign makes a right dial (positive) turn the ball to its right.
        constexpr float CUE_SPIN_PER_DIAL = -1.3772f;
        // The dial eases out of its center noise over this much travel, as in
        // applySideSpin.
        constexpr float CUE_SPIN_EASE = 0.055f;
        // Where the rubbing stops the slide, a ball without side spin from the
        // dial (and a struck ball) leaves with this coupling instead: 127
        // center-spin first rails met within 25 degrees of the normal, owner
        // strokes of قيم-0001..0038, kept 0.6768 of the slope (0.6761-0.6773,
        // every charge and rail), against 0.6635 from the fit above, which
        // was carried by the spin strokes. tan(out) = C / (1 + C) / e tan(in).
        // Sliding rebounds and spin strokes keep the fit above.
        constexpr float CUE_STICK_COUPLING_CENTERED = 1.798f;
        // That grip was measured up to slide / into = tan(25 degrees); it eases
        // back to the fit above by the end of the fitted grip, slide / into =
        // friction (1 + coupling) (27.36 degrees without spin), so the grip
        // ends where it did and the spin the ball carries on does not jump.
        constexpr float MEASURED_GRIP_END = 0.4663077f;
        constexpr float FITTED_GRIP_END = CUE_FRICTION * (1.0f + CUE_SPIN_COUPLING);

        // The unit direction out of the rail; `speed` becomes the speed out
        // as a share of the speed in.
        // `stickCoupling`: the coupling where the rubbing stops the slide.
        cv::Point2f rubAgainstCushion(cv::Point2f incoming, cv::Point2f normal, float& spin, float& speed,
            float stickCoupling)
        {
            const cv::Point2f tangent(normal.y, -normal.x);
            const float along = incoming.dot(tangent);
            const float into = -incoming.dot(normal);
            speed = 1.0f;
            if (!(into > 0.0f))
                return incoming;
            const float slide = along + spin;
            const float limit = CUE_FRICTION * into;
            const float ease = std::clamp((std::abs(slide) / into - MEASURED_GRIP_END) /
                (FITTED_GRIP_END - MEASURED_GRIP_END), 0.0f, 1.0f);
            const float grip = stickCoupling + (CUE_SPIN_COUPLING - stickCoupling) * ease;
            const bool stops = std::abs(slide) / (1.0f + grip) < limit;
            const float coupling = stops ? grip : CUE_SPIN_COUPLING;
            const float rub = stops ? -slide / (1.0f + grip) : -std::copysign(limit, slide);
            const cv::Point2f out = tangent * (along + rub) + normal * (CUE_RESTITUTION * into);
            speed = static_cast<float>(cv::norm(out));
            spin = (spin + coupling * rub) / speed;
            return out * (1.0f / speed);
        }
    }

    CueRebound cueRebound(cv::Point2f incoming, cv::Point2f normal, float sideSpin, ReboundState& state)
    {
        const float dial = std::isfinite(sideSpin) ? std::clamp(sideSpin, -1.0f, 1.0f) : 0.0f;
        const float weight = std::clamp(
            (std::abs(dial) - SIDE_SPIN_CENTER_NOISE) / CUE_SPIN_EASE, 0.0f, 1.0f);
        if (!state.cueSpin)
        {
            state.cueSpin = CUE_SPIN_PER_DIAL * dial * weight;
            state.cueSpinWithoutDial = 0.0f;
        }
        const float length = static_cast<float>(cv::norm(incoming));
        if (!(length > 0.0f))
            return { incoming, incoming };
        const cv::Point2f in = incoming * (1.0f / length);
        float spin = *state.cueSpin, speed = 1.0f, speedWithoutSpin = 1.0f;
        const float stickCoupling = CUE_STICK_COUPLING_CENTERED +
            (CUE_SPIN_COUPLING - CUE_STICK_COUPLING_CENTERED) * weight;
        const cv::Point2f direction = rubAgainstCushion(in, normal, spin, speed, stickCoupling);
        state.cueSpin = spin;
        const cv::Point2f withoutSpin = rubAgainstCushion(in, normal, state.cueSpinWithoutDial, speedWithoutSpin,
            CUE_STICK_COUPLING_CENTERED);
        return { direction, withoutSpin, speed };
    }

    cv::Point2f followAtFirstRail(cv::Point2f out, cv::Point2f incoming, cv::Point2f normal,
        float sideSpin, float verticalSpin, std::optional<float> shotPower)
    {
        // قيم-0037, the first rail a side rail met at 35.1-37.7 degrees with
        // the side centered (dial 0.007-0.013): full follow (dial up +0.585,
        // charge 0.70-0.98) left it 1.07 degrees wider than the friction law
        // (5 strokes, 0.84-1.23), full draw (-0.596, charge 0.70) 1.59
        // narrower (3 strokes, 1.57-1.61; a fourth with only a 100 px leg
        // after the rail left out). Used only near that: a dial from 0.45,
        // full at 0.55; side spin fading it out from 0.08 to 0.15; 34-40
        // degrees, fading out by 32 and 42; a charge from 0.65. A short dial
        // with side spin (قيم-0036 stroke 27: draw -0.12, half right) left on
        // the law's line, and follow at 11 degrees (قيم-0019 stroke 39) went
        // the other way.
        constexpr float FOLLOW_DEGREES = 1.07f;
        constexpr float DRAW_DEGREES = 1.59f;
        if (!shotPower || *shotPower < 0.65f || !std::isfinite(verticalSpin) || !std::isfinite(sideSpin) ||
            std::abs(normal.x) < 0.99f)
            return out;
        const float into = -incoming.dot(normal);
        const cv::Point2f tangent(normal.y, -normal.x);
        const float along = incoming.dot(tangent);
        if (!(into > 0.0f))
            return out;
        const float degreesIn = std::atan2(std::abs(along), into) * 180.0f / static_cast<float>(CV_PI);
        const float full = std::clamp((std::abs(verticalSpin) - 0.45f) / 0.10f, 0.0f, 1.0f);
        const float centered = std::clamp((0.15f - std::abs(sideSpin)) / 0.07f, 0.0f, 1.0f);
        const float turn = (verticalSpin > 0.0f ? FOLLOW_DEGREES : -DRAW_DEGREES) * full * centered *
            calibrationWeight(degreesIn, 32.0f, 42.0f);
        if (turn == 0.0f)
            return out;
        // Wider is further along the way the ball ran down the rail.
        const cv::Point2f way = tangent * (along >= 0.0f ? 1.0f : -1.0f);
        const float angle = std::atan2(out.dot(way), out.dot(normal)) + turn * static_cast<float>(CV_PI) / 180.0f;
        return normal * std::cos(angle) + way * std::sin(angle);
    }
}
