[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# PlatoVision: aim-line steadiness and the struck ball's direction (independent analysis)

You are reviewing an overlay for a mobile 8-ball game (screen 1080x2460, drawn ball radius R = 20.4 px). Each
analysed frame does three things:
- it finds the cue ball;
- it reads the aim from the game's own guide line, the cue stick behind the ball, or the ghost ring;
- it predicts the cue ball's and the struck ball's paths.

The owner played three new matches: 0040 (8 min), 0041 (38 min) and 0042 (17 min, dedicated strokes). They report:
- the line trembles, disappears and comes back;
- it sometimes points the wrong way, even when aiming straight at a ball;
- the struck ball's path to the pocket is often wrong.

Please analyse the data below independently. For each problem:
- name the root cause you think is most likely, and say what evidence would separate it from the alternatives;
- give the most robust fix (mathematical or algorithmic) that adds no lag.

Do not explore the repository; the attached excerpts are the relevant code.

Attachments:
- `aim_detector_excerpt.cpp`: AimDetector.cpp, covering detect, detectGuide, measureCueStick and aimFromGhostRing;
- `pipeline_excerpt.cpp`: TrajectoryPipeline process/predictCue and PhysicsEngine rayCircle;
- `notice_excerpt.cpp`: the struck-ball contact model;
- `contacts.csv`: one row per owner stroke that met a ball.

## A. Measurements of the aim on replays (owner's turn only)

Method:
- the pipeline was replayed frame by frame over each recording, with no learning;
- one row was logged per analysed frame, at about 38 fps.

Aim sources and their noise. Noise is the drawn angle's distance from the median of the ±3 neighbouring frames.

| match | source | share of frames | P90 | P99 |
|---|---|---|---|---|
| 0040 | stick (with guide) | 70.6% | 0.009° | 0.076° |
| 0040 | guide ≥ 15R, no stick | 21% | 0.068° | 0.21° |
| 0040 | guide 8–15R | 3.8% | 0.18° | 0.43° |
| 0040 | guide < 8R or ring | 1.6% | 0.61° | 61° |
| 0040 | held | 3% | 0 | — |
| 0042 | stick | 65.5% | 0.0017° | 0.022° |
| 0042 | guide ≥ 15R | 32.1% | 0.0047° | 0.062° |
| 0042 | guide 8–15R | 1.2% | 0.16° | 175° |
| 0042 | guide < 8R | 0.5% | 52° | 96° |

Stick on/off switches:
- 0040: 53 switches; jump median 0.04°, P90 24.9°.
- 0042: 26 switches; jump median 0.03°, P90 75.8°.

Some of these switches are real re-aims (taps), not errors.

**Flickers.** A flicker is when the drawn aim leaves a steady value for 1–3 frames, then returns within 0.3°.

| match | flicker rate | sources | blinks (line missing 1–3 frames between agreeing frames) |
|---|---|---|---|
| 0040 | 1.1/min | 5 of 7 with a guide under 8R and no stick | 1.3/min |
| 0042 | 1.2/min | mostly guide 8–15R and guide ≥ 15R with no stick | 1.4/min |
| 0041 (3.6 min traced so far) | 5.5/min | 18 of 20 with a guide of 8–15R and no stick | — |

**Live dropouts.** These are frames with no aim during the owner's aiming windows, taken from the live log:

| match | frames missing | gaps |
|---|---|---|
| 0040 | 0.6% | — |
| 0041 | 8.4% | 18 gaps ≥ 0.5 s, the longest 6.5 s |
| 0042 | 0.2% | — |

Release-window dropouts were 6–13%.

**Stored aim against the real launch direction.** These are owner strokes, as the median of |error|:
- 0040: 0.10–0.33°;
- 0041: 0.05–0.17°;
- 0042: 0.02–0.03°.

The P90 was at most 1.4°, and the largest single error was 2.95°, apart from one unchecked 10.9° row.

### Specific cases

1. **0040 at 333.4–340.3 s.** The cue ball is near a corner; the game guide is 5.6R long, from the ball to a ring at
   the rail. Frames alternate between two readings:
   - stick found (span 25R): −166.70°;
   - stick not found, guide alone: −162.30°.

   The game ring's centre, measured from the frame image, lies at about −167° from the cue centre. The rejected stick is
   the one that `measureCueStick` returns when its final test `axis.dot(direction) >= cos(3°)` fails against the guide
   direction it was handed. The same thing happens at 165–167 s, with a guide of 5.9R and a stick of 5.2R, giving a
   5° oscillation.
2. **0042 at 324.3–324.7 s.** The cue ball is being placed (ball in hand). The game draws a thin horizontal line
   through the cue ball across the whole table, on both sides, with no stick and no ring. The detector reads it as a
   guide of about 15R, and the angle alternates between 0.0° and 180.0° from frame to frame (7 flips in 0.35 s).
3. **0040 at 114.98 s.** A "ball" is detected 1.61R from the cue ball's centre, lying on the guide where the guide
   leaves the ball. The real balls touch at 2R. `rayCircle` then returns a collision at distance 0, so the drawn path
   bends at once: −99° drawn against −156.6° detected. This happens in 36 of 10,123 drawn frames.
4. **0041 at 1560 s.** Of the game guide, under 1R is visible: the ghost ring touches another ball and is joined to the
   deflection lines, so the ring fails the size/area test. A long, clear stick lies behind the ball. The detector
   returns nothing, because the stick search needs a direction hint from a guide or a ring. Some other 0041 gaps
   (572 s, 933 s) show no stick or guide on screen at all, so there the game itself shows nothing.
5. **0041 at 602–604 s.** A guide of 9–10R with no stick found. The angle jumps 1–4° every few frames.
6. **Route flips.** With the aim still (under 0.02° change), the struck ball's predicted route flips 0.4–2.3 times a
   second. About 0.03° of aim moves the ghost about 1 px and turns the struck ball's direction 2–4° (geometric
   sensitivity, about 1.4–2.8° per px at the contact).

## B. The struck ball's direction at the first contact

`notice_excerpt.cpp` holds the model. When the circles first touch (2R apart), the cue centre runs on into the overlap
by `speed * 0.015 s`, but no further than the chord. The struck ball leaves along the line of centres taken halfway
along that run. The speed is the engine's arrival speed, computed from the charge reading and the path length. On 0041
it matched the measured arrival speed within 1% (median ratio 0.99, 36 strokes). The 15 ms was fitted on 2026-12-04, to
34 contacts in six recordings.

`contacts.csv` has one row per owner stroke that met a ball, with these columns:
- `recording`;
- `charge`;
- `drawn_turn_deg`: how far the drawn struck direction is turned from the drawn line of centres at first touch;
- `real_turn_signed_deg`: the real struck direction from the real line of centres at the real first touch, positive when
  turned the same way as the drawn one;
- `struck_err_now_deg`: the drawn struck direction against the real one;
- `struck_err_centres_line_deg`: the same, if the line of centres at first touch were drawn;
- `arrival_err_deg`: the drawn line of centres against the real one, at the struck ball.

Recordings from 2026-12-04 to 12-08 are matches 0001–0038. 2026-12-11 is 0038, and 2026-12-15 is 0040–0042.

Summary of the rows, as the median of the real signed turn for each bin of the drawn turn:

| drawn turn | old (12-04 to 12-08, 287 strokes) | new (12-15, 58 strokes) |
|---|---|---|
| 0–1° | +0.15 | −0.09 |
| 1–3° | +3.30 | +0.26 |
| 3–6° | +4.02 | +2.47 |
| 6–10° | +8.01 | +2.26 |
| 10–15° | +10.27 | +3.18 |
| 15–40° | +16.06 | +2.63 |

A separate tool works from exported tracks and includes every player. It gives the run delay implied by the measured
speed, per recording:
- 0001–0031: 6.4–18.6 ms;
- 0040: 18.8 ms (7 contacts);
- 0041: 2.5 ms (31 contacts, consistent from the first shot of the match to the last).

0040 and 0041 were played 26 minutes apart, and the cue launch speed per charge is the same in every match
(1.45–1.69 table heights/s per unit of charge).

Choosing one delay with each recording held out in turn (33 recordings, 342 strokes):

| delay | old median error | new median error |
|---|---|---|
| 15 ms | 5.05° | 4.23° |
| 7.5 ms | 5.31° | 2.66° |
| 0 | 6.04° | 2.47° |

On new direct shots at charge ≥ 0.8, the current error is a median 13.3° (n=14).

## C. Rails (for context; no change asked)

On cue-ball-only strokes of 0040–0042, whose paths were never used in fitting, the rail hit point along the rail has a
median |error| of 2.9 / 6.3 / 7.1 px at rails 1 / 2 / 3. On strokes where the cue ball hits a rail before the ball
(kick shots, 13 strokes), the rail-1 hit is within 0.3–5.4 px, but the line of centres at the ball is off by 0.8–14.9°
(median about 3°).

## Questions

1. **Aim cases 1–5.** For each case:
   - What is the root cause?
   - What is the best detector change?

   Within that, address:
   - how the stick and a short or biased guide should be combined or gated;
   - whether the stick should be searched independently of the guide, and how to do it cheaply (budget about 1–2 ms
     per frame, CPU, OpenCV);
   - how to reject the placement line;
   - the right rule for a detected ball overlapping the cue ball;
   - what temporal logic (if any) removes 1–3-frame flickers with no lag on a real re-aim.
2. **Struck-ball model.**
   - What do you make of the session-to-session difference?
   - Is there a sound fixed choice, or should the delay be estimated per session from something the live system can
     observe? The live system tracks the cue ball before and after the contact, but not the struck ball.
   - How should either choice be validated?
3. **Method.** Is anything above measured in a way that could mislead (selection, sign conventions, held-out design)?

Answer in English, concisely, with numbered recommendations ranked by expected benefit to the owner.

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-aim\aim_detector_excerpt.cpp

```
=== PlatoVision/AimDetector.cpp: detect() (lines 855-1014)
DetectedAim AimDetector::detect(
    const cv::Mat& frame,
    const cv::Rect& tableRect,
    const cv::Point2f& cueBallCenter,
    float ballRadius,
    const std::atomic<bool>* stop)
{
    if (frame.empty() ||
        tableRect.empty() ||
        !std::isfinite(cueBallCenter.x) ||
        !std::isfinite(cueBallCenter.y) ||
        !std::isfinite(ballRadius) ||
        ballRadius <= 0.0f)
        return {};

    const cv::Rect roi = tableRect & cv::Rect(0, 0, frame.cols, frame.rows);
    if (roi.empty())
        return {};

    cv::Mat bgr;
    if (frame.type() == CV_8UC4)
        cv::cvtColor(frame(roi), bgr, cv::COLOR_BGRA2BGR);
    else if (frame.type() == CV_8UC3)
        bgr = frame(roi);
    else
        return {};

    cv::Mat mask;
    guideColorMask(bgr, mask);

    const cv::Point2f roiOffset(static_cast<float>(roi.x), static_cast<float>(roi.y));
    const cv::Point2f localCenter = cueBallCenter - roiOffset;
    // A short guide gives a noisy direction (0.8 degrees at the 90th percentile
    // under eight radii on recorded games); the stick behind the ball lies on
    // the same line within 0.03 degrees and is read to about 0.02. Weight the
    // two by the square of their measured lengths, so the stick decides on
    // short guides and a long guide keeps its say. A stick seen for only 6-12
    // radii (pulled back past the rail) is off the shot line by up to 0.4
    // degrees at the 90th percentile, so it is used only against a guide
    // shorter than 8 radii, which is worse.
    auto withCueStick = [&](DetectedAim aim)
    {
        if (!aim.valid || frame.type() != CV_8UC3)
            return aim;
        const float guideLength = static_cast<float>(cv::norm(aim.end - aim.start));
        const float minSpan = guideLength < 8.0f * ballRadius ? 6.0f : 12.0f;
        const auto stick = measureCueStick(frame, aim.start, ballRadius, aim.direction, minSpan);
        if (!stick.valid)
            return aim;
        const float guideWeight = guideLength * guideLength;
        const float stickWeight = 4.0f * stick.span * stick.span;
        auto combined = aim.direction * guideWeight + stick.direction * stickWeight;
        const float norm = static_cast<float>(cv::norm(combined));
        if (!(norm > 0.0f))
            return aim;
        combined *= 1.0f / norm;
        aim.direction = combined;
        aim.end = aim.start + combined * guideLength;
        aim.angle = static_cast<float>(std::atan2(combined.y, combined.x) * 180.0 / CV_PI);
        aim.stick = stick;
        return aim;
    };

    // A rail highlight can mimic a faint guide when the ball is near the table edge.
    // Search only the interior of the felt in a window around the cue ball.
    const bool faintPossible = !(ballRadius * 4.0f >= (std::min)(bgr.cols, bgr.rows) ||
        localCenter.x < 0 || localCenter.x >= bgr.cols ||
        localCenter.y < 0 || localCenter.y >= bgr.rows);
    cv::Rect window;
    if (faintPossible)
    {
        const int margin = cvRound(1.75f * ballRadius);
        const int reach = cvRound(20.0f * ballRadius);
        const int x = cvRound(localCenter.x), y = cvRound(localCenter.y);
        const cv::Rect felt(margin, margin, bgr.cols - 2 * margin, bgr.rows - 2 * margin);
        window = felt & cv::Rect(x - reach, y - reach, 2 * reach + 1, 2 * reach + 1);
    }
    const cv::Point2f windowOffset(static_cast<float>(window.x), static_cast<float>(window.y));

    // The faint search is used only when the main one finds nothing, which
    // is often. It only reads the frame, so it starts alongside the main
    // search and is stopped as soon as the main search succeeds.
    std::atomic<bool> stopFaint{false};
    std::future<DetectedAim> faint;
    if (!window.empty())
        faint = std::async(std::launch::async, [&]
        {
            const cv::Mat feltPixels = bgr(window);
            auto faintMask = faintGuideMask(feltPixels, ballRadius, &stopFaint);
            if (stopFaint.load())
                return DetectedAim{};
            return detectGuide(feltPixels, faintMask, localCenter - windowOffset, ballRadius, true, &stopFaint);
        });

    auto result = detectGuide(bgr, mask, localCenter, ballRadius, false, stop);
    if (stop && stop->load())
    {
        stopFaint = true;
        return {};
    }
    if (result.valid)
    {
        stopFaint = true;
        if (faint.valid())
            faint.wait();
        translateAim(result, roiOffset);
        return withCueStick(result);
    }
    if (!faint.valid())
        return {};
    result = faint.get();
    if (result.valid)
    {
        translateAim(result, roiOffset + windowOffset);
        return withCueStick(result);
    }
    result = aimFromGhostRing(mask, localCenter, TableGeometry::drawnBallRadius(tableRect));
    if (result.valid)
    {
        translateAim(result, roiOffset);
        // The cue center is read from the ball's lit face, 2-4 px off the
        // drawn disc, which turns the short way to the ring by up to 6
        // degrees on recorded games. The stick is looked for at it and 5
        // degrees either side (each look covers about 3) and, when found,
        // sets the aim alone.
        if (frame.type() == CV_8UC3)
        {
            const float ringLength = static_cast<float>(cv::norm(result.end - result.start));
            for (const float degrees : {0.0f, -5.0f, 5.0f})
            {
                const float a = degrees * static_cast<float>(CV_PI / 180.0);
                const cv::Point2f hint(result.direction.x * std::cos(a) - result.direction.y * std::sin(a),
                    result.direction.x * std::sin(a) + result.direction.y * std::cos(a));
                const auto stick = measureCueStick(frame, result.start, ballRadius, hint, 6.0f);
                if (!stick.valid)
                    continue;
                result.direction = stick.direction;
                result.end = result.start + stick.direction * ringLength;
                result.angle = static_cast<float>(std::atan2(stick.direction.y, stick.direction.x) * 180.0 / CV_PI);
                result.stick = stick;
                break;
            }
        }
        if (result.stick.valid)
            return result;
    }
    const float edgeDistance = (std::min)({localCenter.x, localCenter.y,
        bgr.cols - localCenter.x, bgr.rows - localCenter.y});
    // The stick's reach is counted in the radius the balls are drawn at: the
    // circle fit reads 17.2-22.3 px on a 20.4 px ball, and at full charge the
    // stick's wood starts 15.75 drawn radii out (MatchLogs قيم-0013). Its
    // line does not depend on the cue center, so it is kept over the ring's.
    if (edgeDistance <= 6.0f * ballRadius)
    {
        const auto shaft = aimFromRailSideShaft(frame, cueBallCenter, TableGeometry::drawnBallRadius(tableRect));
        if (shaft.valid)
            return shaft;
    }
    return result;
}

=== AimDetector.cpp: measureCueStick acceptance (lines 653-785, abridged search loop kept)
CueStickAxis AimDetector::measureCueStick(const cv::Mat& bgr, cv::Point2f center, float radius,
    cv::Point2f direction, float minSpan)
{
    CueStickAxis result;
    const float length = static_cast<float>(cv::norm(direction));
    if (bgr.empty() || bgr.type() != CV_8UC3 || radius <= 0.0f || !(length > 0.0f))
        return result;
    direction *= 1.0f / length;
    const cv::Point2f back = -direction;
    const cv::Point2f across(-back.y, back.x);

    // Felt above this, stick below it. Edges are placed where the profile
    // crosses the midpoint.
    constexpr float feltLevel = 25.0f, stickLevel = 8.0f, edgeLevel = 16.5f;
    const float step = 0.5f;
    const float reach = 2.2f * radius;
    std::vector<cv::Point2f> midpoints;
    float offset = 0.0f;            // tracked axis offset across the search line
    float misses = 0.0f;
    std::vector<float> profile;
    for (float d = 1.6f * radius; d <= 90.0f * radius; d += 0.5f * radius)
    {
        const cv::Point2f base = center + back * d;
        const int count = static_cast<int>(2.0f * reach / step) + 1;
        profile.resize(count);
        for (int i = 0; i < count; ++i)
            profile[i] = feltness(bgr, base + across * (-reach + i * step));

        // The stick run nearest the tracked offset, with felt on both sides.
        const int middle = cvRound((offset + reach) / step);
        int bestLeft = -1, bestRight = -1;
        float bestDistance = 1e9f;
        for (int i = 0; i < count; )
        {
            if (profile[i] >= stickLevel)
            {
                ++i;
                continue;
            }
            int j = i;
            while (j + 1 < count && profile[j + 1] < feltLevel)
                ++j;
            int left = i;
            while (left > 0 && profile[left - 1] < feltLevel)
                --left;
            const bool bounded = left > 0 && j + 1 < count &&
                profile[left - 1] >= feltLevel && profile[j + 1] >= feltLevel;
            const float distance = std::abs(0.5f * (left + j) - middle) * step;
            if (bounded && distance < bestDistance)
            {
                bestDistance = distance;
                bestLeft = left;
                bestRight = j;
            }
            i = j + 1;
        }

        bool found = false;
        if (bestLeft > 0 && bestDistance <= 0.8f * radius)
        {
            // Sub-pixel edges from the midpoint crossings.
            auto crossing = [&](int felt, int stick)
            {
                const float a = profile[felt], b = profile[stick];
                const float t = a != b ? (a - edgeLevel) / (a - b) : 0.5f;
                return (felt + std::clamp(t, 0.0f, 1.0f) * (stick - felt)) * step - reach;
            };
            const float leftEdge = crossing(bestLeft - 1, bestLeft);
            const float rightEdge = crossing(bestRight + 1, bestRight);
            const float width = rightEdge - leftEdge;
            if (width >= 0.45f * radius && width <= 1.6f * radius)
            {
                offset = 0.5f * (leftEdge + rightEdge);
                midpoints.push_back(base + across * offset);
                found = true;
            }
        }
        if (found)
            misses = 0.0f;
        else if (!midpoints.empty() && (misses += 0.5f) > 8.0f)
            break;
    }
    if (midpoints.size() < 10)
        return result;

    // Fit, drop points off the axis (a ball or a highlight), fit again.
    cv::Vec4f fit;
    cv::fitLine(midpoints, fit, cv::DIST_L2, 0, 0.01, 0.01);
    for (int pass = 0; pass < 2; ++pass)
    {
        const cv::Point2f axis(fit[0], fit[1]), point(fit[2], fit[3]);
        std::vector<cv::Point2f> kept;
        for (const auto& p : midpoints)
            if (std::abs((p - point).cross(axis)) <= 0.15f * radius)
                kept.push_back(p);
        if (kept.size() < 10)
            return result;
        cv::fitLine(kept, fit, cv::DIST_L2, 0, 0.01, 0.01);
        if (pass == 1)
            midpoints = std::move(kept);
    }

    cv::Point2f axis(fit[0], fit[1]);
    const cv::Point2f point(fit[2], fit[3]);
    if (axis.dot(direction) < 0.0f)
        axis = -axis;
    float lo = 1e9f, hi = -1e9f;
    double squares = 0.0;
    for (const auto& p : midpoints)
    {
        const float along = (p - point).dot(axis);
        lo = (std::min)(lo, along);
        hi = (std::max)(hi, along);
        const float off = static_cast<float>((p - point).cross(axis));
        squares += off * off;
    }
    result.direction = axis;
    result.point = point;
    result.span = hi - lo;
    result.nearest = 1e9f;
    for (const auto& p : midpoints)
    {
        const float behind = (center - p).dot(axis);
        result.nearest = (std::min)(result.nearest, behind);
        result.farthest = (std::max)(result.farthest, behind);
    }
    result.samples = static_cast<int>(midpoints.size());
    result.residual = static_cast<float>(std::sqrt(squares / midpoints.size()));
    result.centerOffset = static_cast<float>(std::abs((center - point).cross(axis)));
    result.valid = result.span >= minSpan * radius && result.residual <= 0.12f * radius &&
        result.centerOffset <= 0.6f * radius && axis.dot(direction) >= std::cos(3.0 * CV_PI / 180.0);
    return result;
}

=== AimDetector.cpp: detectGuide (lines 373-618)
    DetectedAim detectGuide(
        const cv::Mat& bgr,
        cv::Mat& mask,
        const cv::Point2f& localCenter,
        float ballRadius,
        bool faint,
        const std::atomic<bool>* stop = nullptr)
    {
        DetectedAim result{};
        const float minimumLength = ballRadius * (faint ? 4.0f : 3.0f);
        const float maximumGap = ballRadius * (faint ? 1.5f : 2.0f);
        const float maximumAlignmentError = ballRadius * (faint ? 0.45f : 0.65f);
        const float maximumStartDistance = ballRadius * (faint ? 3.0f : 4.0f);
        cv::circle(mask, localCenter, cvRound(ballRadius * 1.15f), cv::Scalar(0), -1);

        std::vector<cv::Vec4i> lines;
        fastHoughLinesP(mask, lines, 1, CV_PI / 720.0, 12, minimumLength, maximumGap, stop);
        if (stop && stop->load())
            return result;

        float bestScore = 0.55f;
        cv::Point2f bestA, bestB;

        for (const auto& line : lines)
        {
            cv::Point2f a(static_cast<float>(line[0]), static_cast<float>(line[1]));
            cv::Point2f b(static_cast<float>(line[2]), static_cast<float>(line[3]));
            float startDistance = static_cast<float>(cv::norm(a - localCenter));
            const float endDistance = static_cast<float>(cv::norm(b - localCenter));
            if (startDistance > endDistance)
            {
                std::swap(a, b);
                startDistance = endDistance;
            }

            cv::Point2f direction = b - a;
            const float length = static_cast<float>(cv::norm(direction));
            if (length < minimumLength || startDistance > maximumStartDistance)
                continue;

            direction *= 1.0f / length;
            const cv::Point2f delta = a - localCenter;
            const float error = std::abs(delta.x * direction.y - delta.y * direction.x);
            if (error > maximumAlignmentError || delta.dot(direction) <= 0.0f)
                continue;

            // Use the same confidence scale for both passes.
            const float alignment = 1.0f - error / (0.65f * ballRadius);
            const float proximity = 1.0f - startDistance / (4.0f * ballRadius);
            const float lengthScore = (std::min)(1.0f, length / (15.0f * ballRadius));
            const float score = alignment * 0.50f + proximity * 0.25f + lengthScore * 0.25f;
            if (score <= bestScore ||
                (faint && !hasFeltContrast(bgr, a, direction, length, ballRadius)) ||
                looksLikeCueShaft(bgr, a, direction, length, ballRadius))
                continue;

            bestScore = score;
            bestA = a;
            bestB = b;
            result.start = localCenter;
            result.direction = direction;
            result.confidence = score;
            result.valid = true;
        }

        if (!result.valid)
            return result;

        // Refine the initial Hough direction.

        cv::Point2f a = bestA;
        cv::Point2f b = bestB;

        cv::Point2f direction = result.direction;

        float length = static_cast<float>(
            cv::norm(b - a)
            );

        float stripWidth = (std::max)(
            2.0f,
            ballRadius * 0.18f
            );

        int padding = cvRound(stripWidth) + 2;

        int left = cvFloor(
            (std::min)(a.x, b.x)
        ) - padding;

        int top = cvFloor(
            (std::min)(a.y, b.y)
        ) - padding;

        int right = cvCeil(
            (std::max)(a.x, b.x)
        ) + padding;

        int bottom = cvCeil(
            (std::max)(a.y, b.y)
        ) + padding;

        cv::Rect searchRect(
            left,
            top,
            right - left + 1,
            bottom - top + 1
        );

        searchRect &= cv::Rect(
            0, 0, mask.cols, mask.rows
        );

        std::vector<cv::Point2f> support;

        for (int y = searchRect.y;
            y < searchRect.y + searchRect.height;
            ++y)
        {
            const uchar* row = mask.ptr<uchar>(y);

            for (int x = searchRect.x;
                x < searchRect.x + searchRect.width;
                ++x)
            {
                if (row[x] == 0)
                    continue;

                cv::Point2f p(
                    static_cast<float>(x),
                    static_cast<float>(y)
                );

                cv::Point2f delta = p - a;

                float along = delta.dot(direction);

                if (along < length * 0.08f ||
                    along > length * 0.92f)
                    continue;

                float perpendicular = std::abs(
                    delta.x * direction.y -
                    delta.y * direction.x
                );

                if (perpendicular > stripWidth)
                    continue;

                support.push_back(p);
            }
        }

        if (support.size() >= 12)
        {
            cv::Vec4f fitted;

            cv::fitLine(
                support,
                fitted,
                cv::DIST_HUBER,
                0,
                0.01,
                0.001
            );

            cv::Point2f refined(
                fitted[0],
                fitted[1]
            );

            float magnitude = static_cast<float>(
                cv::norm(refined)
                );

            if (std::isfinite(magnitude) &&
                magnitude > 0.0001f)
            {
                refined *= 1.0f / magnitude;

                if (refined.dot(direction) < 0.0f)
                    refined *= -1.0f;

                cv::Point2f fitCenter(
                    fitted[2],
                    fitted[3]
                );

                cv::Point2f offset =
                    localCenter - fitCenter;

                float centerError = std::abs(
                    offset.x * refined.y -
                    offset.y * refined.x
                );

                float agreement =
                    refined.dot(direction);

                float minAgreement =
                    static_cast<float>(
                        std::cos(3.0 * CV_PI / 180.0)
                        );

                if (agreement >= minAgreement &&
                    centerError <= ballRadius * 0.65f)
                {
                    result.direction = refined;

                    // On a long, bright guide use its intensity distribution
                    // to reduce binary-mask pixel quantization.
                    if (!faint && length >= 6.0f * ballRadius)
                    {
                        const cv::Point2f across(-refined.y, refined.x);
                        double sw = 0.0, su = 0.0, sv = 0.0, suu = 0.0, suv = 0.0;
                        for (const auto& p : support)
                        {
                            const auto delta = p - fitCenter;
                            const double u = delta.dot(refined), v = delta.dot(across);
                            const auto& color = bgr.ptr<cv::Vec3b>(cvRound(p.y))[cvRound(p.x)];
                            const double weight = (std::max)(0, neutralLevel(color) - 165);
                            sw += weight;
                            su += weight * u;
                            sv += weight * v;
                            suu += weight * u * u;
                            suv += weight * u * v;
                        }
                        const double spread = sw * suu - su * su;
                        if (spread > 0.0)
                        {
                            const double slope = (sw * suv - su * sv) / spread;
                            constexpr double maximumSubpixelSlope = 0.00139626; // tan(0.08 degrees)
                            if (std::abs(slope) <= maximumSubpixelSlope)
                                result.direction = (refined + across * static_cast<float>(slope)) *
                                    static_cast<float>(1.0 / std::sqrt(1.0 + slope * slope));
                        }
                    }
                }
            }
        }

        // Draw the same ray that the physics engine receives.
        const float endDistance = (bestB - localCenter).dot(result.direction);
        result.end = localCenter + result.direction * endDistance;
        result.angle = static_cast<float>(
            std::atan2(result.direction.y, result.direction.x) * 180.0 / CV_PI);

=== AimDetector.cpp: aimFromGhostRing (lines 172-292)
    // The game's ghost ring marks where the cue ball's center meets the first
    // rail or ball: a white band 0.77-0.97 drawn radii from its center (15.7-
    // 19.7 px on a 20.4 px ball in the recorded games). Aimed into a near
    // cushion it touches or covers the cue ball and leaves no room for a
    // guide, so the direction from the ball to the ring's center is the aim.
    // `white` is the guide color mask with the cue ball's disc cleared.
    DetectedAim aimFromGhostRing(const cv::Mat& white, cv::Point2f center, float radius)
    {
        // A guide of 3 radii, enough for the guide search, fits between the
        // ball and a ring more than about 5 radii out; nearer rings are kept.
        const float farthest = 5.5f * radius;
        const int reach = cvCeil(farthest + 1.1f * radius);
        const cv::Rect window = cv::Rect(cvRound(center.x) - reach, cvRound(center.y) - reach,
            2 * reach + 1, 2 * reach + 1) & cv::Rect({}, white.size());
        if (window.empty())
            return {};
        cv::Mat local = white(window).clone();
        const cv::Point2f ball = center - cv::Point2f(window.tl());
        cv::circle(local, cv::Point(cvRound(ball.x), cvRound(ball.y)), cvRound(1.05f * radius), cv::Scalar(0), cv::FILLED);
        const float bandArea = static_cast<float>(CV_PI) * (0.97f * 0.97f - 0.77f * 0.77f) * radius * radius;
        // Most frames that reach here show no ring at all.
        if (cv::countNonZero(local) < 0.3f * bandArea)
            return {};
        cv::Mat labels, stats, centroids;
        const int count = cv::connectedComponentsWithStats(local, labels, stats, centroids, 8, CV_32S);

        int bestArea = 0;
        cv::Point2f bestCenter;
        std::vector<cv::Point2f> pixels;
        for (int i = 1; i < count; ++i)
        {
            const int area = stats.at<int>(i, cv::CC_STAT_AREA);
            const int left = stats.at<int>(i, cv::CC_STAT_LEFT), top = stats.at<int>(i, cv::CC_STAT_TOP);
            const int width = stats.at<int>(i, cv::CC_STAT_WIDTH), height = stats.at<int>(i, cv::CC_STAT_HEIGHT);
            if (area < 0.3f * bandArea || area > 1.6f * bandArea || area <= bestArea ||
                width > 2.2f * radius || height > 2.2f * radius)
                continue;

            // A circle through the band's pixels, about the box's center so
            // the sums stay small.
            const cv::Point2f origin(left + 0.5f * width, top + 0.5f * height);
            pixels.clear();
            cv::Mat rows(area, 3, CV_64F), sums(area, 1, CV_64F);
            for (int y = top; y < top + height; ++y)
            {
                const int* label = labels.ptr<int>(y);
                for (int x = left; x < left + width; ++x)
                {
                    if (label[x] != i)
                        continue;
                    const cv::Point2f p = cv::Point2f(static_cast<float>(x), static_cast<float>(y)) - origin;
                    const int k = static_cast<int>(pixels.size());
                    rows.at<double>(k, 0) = 2.0 * p.x;
                    rows.at<double>(k, 1) = 2.0 * p.y;
                    rows.at<double>(k, 2) = 1.0;
                    sums.at<double>(k, 0) = p.x * p.x + p.y * p.y;
                    pixels.push_back(p);
                }
            }
            cv::Mat fit;
            if (!cv::solve(rows, sums, fit, cv::DECOMP_SVD))
                continue;
            const cv::Point2f fitted(static_cast<float>(fit.at<double>(0)), static_cast<float>(fit.at<double>(1)));
            const double squared = fit.at<double>(2) + fitted.dot(fitted);
            if (!(squared > 0.0))
                continue;
            const float ringRadius = static_cast<float>(std::sqrt(squared));
            if (ringRadius < 0.72f * radius || ringRadius > 1.0f * radius)
                continue;

            // A thin band that goes at least partly around: not a ball, a
            // highlight or a pocket's rim.
            int onBand = 0;
            std::array<int, 16> sectors{};
            for (const auto& p : pixels)
            {
                const auto offset = p - fitted;
                const float distance = static_cast<float>(cv::norm(offset));
                onBand += distance >= 0.65f * radius && distance <= 1.1f * radius;
                const double angle = std::atan2(offset.y, offset.x) + CV_PI;
                ++sectors[(std::min)(15, static_cast<int>(angle / (2.0 * CV_PI) * 16.0))];
            }
            const auto covered = std::count_if(sectors.begin(), sectors.end(), [](int n) { return n >= 2; });
            if (onBand < 0.95f * pixels.size() || covered < 7)
                continue;

            const cv::Point2f ring = fitted + origin;
            const float distance = static_cast<float>(cv::norm(ring - ball));
            if (distance < 0.4f * radius || distance > farthest)
                continue;

            // Hollow: felt, or the cleared ball, inside the band.
            const float hollow = 0.5f * radius;
            int inside = 0, filled = 0;
            const cv::Rect core = cv::Rect(cvFloor(ring.x - hollow), cvFloor(ring.y - hollow),
                cvCeil(2.0f * hollow) + 2, cvCeil(2.0f * hollow) + 2) & cv::Rect({}, local.size());
            for (int y = core.y; y < core.y + core.height; ++y)
                for (int x = core.x; x < core.x + core.width; ++x)
                {
                    const cv::Point2f p(static_cast<float>(x) - ring.x, static_cast<float>(y) - ring.y);
                    if (p.dot(p) > hollow * hollow)
                        continue;
                    ++inside;
                    filled += local.at<uchar>(y, x) != 0;
                }
            if (inside == 0 || filled > 0.05f * inside)
                continue;

            bestArea = area;
            bestCenter = ring;
        }
        if (bestArea == 0)
            return {};
        const cv::Point2f toRing = bestCenter - ball;
        const cv::Point2f direction = toRing * (1.0f / static_cast<float>(cv::norm(toRing)));
        return {center, center + toRing, direction,
            static_cast<float>(std::atan2(direction.y, direction.x) * 180.0 / CV_PI), 0.6f, true};
    }

    bool isGreenFelt(const cv::Vec3b& color)
    {
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-aim\pipeline_excerpt.cpp

```
=== PlatoVision/TrajectoryPipeline.cpp: aim, hold and prediction part of process() (lines 816-905)
    stats.aimConfidence = aim.confidence;
    stats.aim = aim;
    clock.mark(PipelineStage::Aim);
    const auto sampleTime = mediaTime
        ? Clock::time_point(std::chrono::duration_cast<Clock::duration>(*mediaTime)) : captured;
    // Once the power is let go the game hides its guide and stick for 0.1-
    // 0.37 s before the ball moves (MatchLogs قيم-0037; the line went for part
    // of that time on 31 of 38 owner strokes of قيم-0016). The aim is fixed by then,
    // so the last steady aim is drawn until the ball leaves its spot, for at
    // most half a second, with the power then read: the bar goes on the same
    // frame. An aim read in another direction, the player turning the stick,
    // is drawn as read. The shot log keeps the aim and power as read. The
    // spot is the refined center: the found one moved 3.2 px when the ring
    // left a ball aimed at a near rail (قيم-0008 at 1192.15 s), the refined
    // one under 0.01 px.
    const DetectedAim detectedAim = aim;
    const bool steady = aim.valid &&
        (aim.stick.valid || cv::norm(aim.end - aim.start) >= 15.0f * refinedCue.radius);
    if (steady)
        steadyAim_ = SteadyAim{stats.tableRect, refinedCue.center, aim, sampleTime, stats.shotPower};
    else if (steadyAim_ && steadyAim_->table == stats.tableRect &&
        cv::norm(refinedCue.center - steadyAim_->center) <= 0.15f * measuredCue.radius &&
        sampleTime >= steadyAim_->time && sampleTime - steadyAim_->time <= std::chrono::milliseconds(500) &&
        (!aim.valid || std::abs(TrajectoryValidator::signedDirectionError(
            steadyAim_->aim.direction, aim.direction)) <= 2.0))
    {
        aim = steadyAim_->aim;
        stats.aimHeld = true;
    }
    if (!aim.valid)
    {
        collect({}, stats.shotPower);
        previous_.reset();
        clock.mark(PipelineStage::Motion);
        return stats;
    }

    // The stick's tip and its crossing of the rail can be read as balls.
    std::erase_if(balls, [&](const DetectedBall& ball)
    {
        return isRailGuideRing(frame, table.bounds, aim, ball) || (!ball.isCueBall &&
            AimDetector::isStickArtifact(frame, aim.stick, aim.start, ball.center, refinedCue.radius,
                table.bounds));
    });
    clock.mark(PipelineStage::Aim);
    if (!calibration_ || !mediaTime)
        stats.shotPower = readShotPower(frame, stats.tableRect);
    clock.mark(PipelineStage::ShotPower);
    if (steady)
        steadyAim_->power = stats.shotPower;
    const auto power = stats.aimHeld ? steadyAim_->power : stats.shotPower;
    collect(detectedAim.valid ? detectedAim : DetectedAim{}, stats.shotPower);
    auto profile = calibration_ ? calibration_->profile() : nullptr;
    std::optional<TableModel> adjustedTable;
    if (profile && profile->matches(stats.tableRect, measuredCue.radius))
        adjustedTable = tableGeometry_.build(stats.tableRect, pockets, measuredCue.radius, profile.get());
    if (!adjustedTable || !adjustedTable->valid)
        profile.reset();
    const auto& predictionTable = profile ? *adjustedTable : table;
    const double seconds = std::chrono::duration<double>(sampleTime.time_since_epoch()).count();
    float sideSpin = 0.0f, verticalSpin = 0.0f;
    if (calibration_ && mediaTime)
    {
        sideSpin = calibration_->previewSideSpin(seconds);
        verticalSpin = calibration_->previewVerticalSpin(seconds);
    }
    else
    {
        previewDial_.observe(readTableSpinIndicator(frame, stats.tableRect, seconds));
        if (auto dial = previewDial_.latest(seconds))
        {
            sideSpin = dial->tip.x;
            verticalSpin = dial->tip.y;
        }
    }
    stats.previewSideSpin = sideSpin;
    stats.previewVerticalSpin = verticalSpin;
    // The engine starts the cue ball from the center of its outline.
    auto engineCue = refinedCue;
    engineCue.center = resting ? resting->outline : foundOutline;
    for (auto& ball : balls)
        if (ball.isCueBall)
            ball.center = engineCue.center;
    auto prediction = predictCue(stats.tableRect, predictionTable, balls, engineCue, aim,
        power, sampleTime, profile.get(), sideSpin, verticalSpin);
    if (calibration_ && mediaTime)
        calibration_->notePrediction(seconds, prediction);
    // The charges compared on this aim and spin; a stroke that meets no ball
    // has nothing to put in a pocket.
    if (prediction.valid && !prediction.objectPath.empty())

=== TrajectoryPipeline.cpp: predictCue smoothing (lines 916-969)
    stats.prediction = std::move(prediction);
    return stats;
}

PhysicsResult TrajectoryPipeline::predictCue(
    const cv::Rect& tableRect,
    const TableModel& table,
    const std::vector<DetectedBall>& balls,
    const DetectedBall& cue,
    const DetectedAim& aim,
    std::optional<float> power,
    Clock::time_point captured,
    const LivePhysicsProfile* profile, float sideSpin, float verticalSpin)
{
    auto current = physicsEngine_.predict(table, balls, aim, power, PredictionScope::CueAndObject, profile, sideSpin,
        learned_, verticalSpin);
    const auto prior = previous_;
    previous_.reset();
    if (!current.valid || hasBallOrPocketContact(current))
        return current;

    previous_ = Sample{tableRect, cue.center, aim.direction, power, sideSpin, verticalSpin, captured};
    // Cap the change to half a pixel at the recording scale. Real aim changes,
    // missed frames, and configuration changes use their current result immediately.
    const float tolerance = 0.5f * tableShortSide(tableRect) / 307.0f;
    if (!prior || prior->tableRect != tableRect || prior->power != power || prior->sideSpin != sideSpin ||
        prior->verticalSpin != verticalSpin ||
        captured <= prior->time || captured - prior->time > std::chrono::milliseconds(100) ||
        cv::norm(cue.center - prior->center) > tolerance)
        return current;

    // A stick-steadied aim moves under 0.02 degrees per frame at the 90th
    // percentile on recorded games, so averaging it only adds lag.
    if (aim.stick.valid)
        return current;

    // This is the rounded 95th percentile of adjacent static-guide changes on
    // fit clips. Use just the previous raw sample so small changes cannot accumulate.
    constexpr double staticChangeDegrees = 0.115;
    const auto change = std::abs(TrajectoryValidator::signedDirectionError(
        prior->direction, aim.direction));
    if (change == 0.0 || change > staticChangeDegrees)
        return current;

    DetectedAim stabilizedAim = aim;
    stabilizedAim.direction = aim.direction + prior->direction;
    auto stabilized = physicsEngine_.predict(
        table, balls, stabilizedAim, power, PredictionScope::CueAndObject, profile, sideSpin, learned_,
        verticalSpin);
    if (stabilized.valid && !hasBallOrPocketContact(stabilized) &&
        sameVisibleRoute(current, stabilized, table, tolerance))
        return stabilized;
    return current;
}

=== PhysicsEngine.cpp: rayCircle (lines 31-63)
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
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-aim\notice_excerpt.cpp

```
    cv::Point2f noticedContactNormal(
        const PhysicsCollision& touch, cv::Point2f direction, float distance, float speed)
    {
        const cv::Point2f center = touch.position - touch.normal * distance;
        const float overlap = -2.0f * distance * touch.normal.dot(direction);
        if (!(overlap > 0.0f) || !(speed > 0.0f))
            return touch.normal;
        const float run = (std::min)(speed * noticeDelay, overlap);
        const auto normal = normalize(touch.position + direction * (0.5f * run) - center);
        return normal == cv::Point2f{} ? touch.normal : normal;
    }

    PhysicsCollision findCollision(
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
    // tools/LivePhysicsCalibration.md, December 4, 2026).
    constexpr float noticeDelay = 0.015f;               // seconds
    // Without a charge reading the cue ball is taken to arrive at the median
    // speed of those contacts (held out 3.96 / 3.07 deg).
    constexpr float typicalArrivalSpeed = 0.70f;        // table heights per second

    cv::Point2f noticedContactNormal(
        const PhysicsCollision& touch, cv::Point2f direction, float distance, float speed)
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-aim\contacts.csv

```
recording,charge,drawn_turn_deg,real_turn_signed_deg,struck_err_now_deg,struck_err_centres_line_deg,arrival_err_deg
2026-12-04_20-01-41,0.5,6.39,10.92,2.91,9.3,-1.62
2026-12-04_20-01-41,0.98,3.52,17.78,23.32,19.8,-37.58
2026-12-04_20-01-41,0.44,2.66,8.39,5.01,7.66,-0.73
2026-12-04_20-01-41,0.98,1.09,2.61,2.46,3.55,-0.93
2026-12-04_20-01-41,0.59,1.28,3.76,2.24,3.52,-0.24
2026-12-04_20-01-41,0.66,6.29,18.09,28.17,34.47,16.37
2026-12-04_20-01-41,0.87,2.89,6.63,4.12,7.01,-0.39
2026-12-04_20-01-41,0.61,0.84,-1.02,7.37,8.21,9.23
2026-12-04_20-01-41,0.56,0.77,-4.83,5.51,4.73,-0.1
2026-12-04_20-01-41,0.98,12.32,2.31,12.18,24.49,22.18
2026-12-04_20-01-41,0.57,2.77,4.47,2.68,5.45,0.98
2026-12-04_20-01-41,0.49,2.75,3.5,0.54,3.3,-0.2
2026-12-04_20-48-25,0.64,4.24,0.6,2.79,1.45,0.85
2026-12-04_20-48-25,0.71,1.57,4.09,1.25,2.82,1.27
2026-12-04_20-48-25,0.69,0.4,0.93,4.18,4.58,-3.65
2026-12-04_20-48-25,0.98,0.45,-99.89,31.18,30.74,-69.15
2026-12-04_20-48-25,0.56,0.01,6.4,7.03,7.04,-0.65
2026-12-04_20-48-25,0.51,0.79,-1.53,14.8,14.01,-12.48
2026-12-04_21-37-53,0.51,1.53,10.54,12.64,14.17,-3.63
2026-12-04_21-37-53,0.72,2.46,3.05,23.24,25.7,22.65
2026-12-04_21-37-53,0.44,0.69,-7.08,7.51,6.82,0.26
2026-12-04_21-37-53,0.98,17.14,22.92,2.71,14.42,-8.5
2026-12-04_21-37-53,0.77,1.67,43.31,1.29,0.38,42.93
2026-12-04_21-37-53,0.98,9.05,-5.89,31.47,22.42,16.53
2026-12-04_21-37-53,0.98,2.63,2.85,7.6,4.97,7.81
2026-12-04_21-52-42,0.66,3.27,9.08,7.77,11.04,1.96
2026-12-04_21-52-42,0.66,0.06,-0.8,0.26,0.32,-1.12
2026-12-04_21-52-42,0.98,5.06,2.53,2.46,2.61,-0.07
2026-12-04_21-52-42,0.63,3.01,1.19,7.15,10.16,-8.98
2026-12-04_21-52-42,0.55,4.17,8.2,4.86,9.03,-0.83
2026-12-04_21-52-42,0.92,0.32,3.17,5.03,5.35,2.19
2026-12-04_21-52-42,0.52,10.42,21.74,5.75,16.17,-5.57
2026-12-04_21-52-42,0.77,4.4,4.65,0.56,3.83,-0.82
2026-12-04_21-52-42,0.98,0.18,5.16,26.69,26.86,-21.71
2026-12-04_21-52-42,0.98,0.97,-0.88,8.6,9.57,10.45
2026-12-04_22-09-55,0.88,1.48,1.24,6.34,4.86,-6.1
2026-12-04_22-09-55,0.81,3.59,6.47,7.42,11.01,-4.54
2026-12-04_22-09-55,0.96,5.93,3.23,8.01,2.08,-5.31
2026-12-04_22-09-55,0.56,2.49,11.5,11.82,14.31,-2.82
2026-12-04_22-09-55,0.7,0.72,-0.54,0.93,0.21,-0.33
2026-12-04_22-09-55,0.83,2.56,4.99,7.67,10.23,5.24
2026-12-04_22-09-55,0.79,3.47,-3.58,31.69,28.21,-24.63
2026-12-04_22-09-55,0.98,1.48,10.48,16.54,18.02,-7.53
2026-12-04_22-09-55,0.98,1.14,1.68,25.6,24.46,26.15
2026-12-05_08-43-38,0.74,2.0,7.48,5.86,7.86,-0.38
2026-12-05_08-43-38,0.73,4.9,18.83,10.94,15.83,-3.0
2026-12-05_08-43-38,0.77,1.9,2.84,2.42,4.32,1.49
2026-12-05_08-43-38,0.47,7.09,-102.08,111.5,104.41,2.32
2026-12-05_08-43-38,0.98,5.79,-4.45,29.34,23.55,19.1
2026-12-05_09-02-24,0.51,0.96,5.74,0.83,1.79,3.95
2026-12-05_09-02-24,0.47,1.62,-0.49,1.42,3.04,3.53
2026-12-05_09-02-24,0.87,14.91,27.77,15.48,30.39,2.62
2026-12-05_09-02-24,0.51,1.23,4.51,2.73,3.95,-0.56
2026-12-05_09-02-24,0.79,1.16,-21.28,20.99,19.84,-1.44
2026-12-05_09-02-24,0.88,5.43,8.02,4.02,9.44,1.43
2026-12-05_09-02-24,0.49,0.12,4.03,7.17,7.29,3.26
2026-12-05_09-02-24,0.53,3.26,7.6,0.26,3.0,-4.6
2026-12-05_09-02-24,0.87,1.77,3.18,1.8,3.57,-0.39
2026-12-05_09-02-24,-1,0.98,4.28,6.25,5.27,-9.55
2026-12-05_21-55-22,0.86,4.93,5.98,2.69,7.62,-1.64
2026-12-05_21-55-22,0.96,12.48,14.56,2.87,15.35,0.79
2026-12-05_21-55-22,0.76,2.93,2.57,41.03,38.1,-40.67
2026-12-05_21-55-22,0.98,5.45,7.3,39.14,44.6,-37.3
2026-12-05_21-55-22,0.98,2.63,1.09,6.82,9.45,8.35
2026-12-05_21-55-22,0.74,4.04,-2.45,1.88,2.16,-4.61
2026-12-05_21-55-22,0.98,2.4,-0.95,1.11,1.29,2.24
2026-12-05_21-55-22,0.44,3.32,-2.59,14.54,11.23,8.64
2026-12-05_21-55-22,0.55,2.13,-2.38,12.65,10.52,8.14
2026-12-05_21-55-22,0.5,0.69,3.95,3.41,4.1,-0.14
2026-12-05_21-55-22,0.98,5.49,6.35,35.12,29.63,-35.99
2026-12-05_21-55-22,0.67,0.0,97.86,49.37,49.37,48.49
2026-12-05_21-55-22,0.59,0.66,3.89,0.29,0.95,-2.94
2026-12-05_21-55-22,0.98,7.58,16.27,8.47,16.05,-0.21
2026-12-05_21-55-22,0.7,3.83,2.02,10.09,13.92,11.91
2026-12-05_21-55-22,0.98,1.0,-2.91,7.54,6.53,-3.62
2026-12-05_21-55-22,0.98,1.79,-2.26,3.24,1.45,-0.81
2026-12-05_21-55-22,0.67,9.37,6.1,3.93,5.45,-0.65
2026-12-05_21-55-22,0.98,3.47,13.32,14.03,17.5,4.18
2026-12-05_21-55-22,0.54,2.77,8.9,5.27,8.03,-0.86
2026-12-05_21-55-22,0.98,0.39,-1.46,3.03,2.64,-1.18
2026-12-05_21-55-22,0.98,3.1,-2.4,22.55,19.45,17.04
2026-12-05_21-55-22,0.98,0.33,2.03,1.33,1.66,0.37
2026-12-05_21-55-22,0.98,12.42,2.82,32.81,20.39,-23.21
2026-12-06_10-15-39,0.72,6.41,5.87,10.21,16.62,-10.75
2026-12-06_10-15-39,0.5,6.58,7.85,1.65,8.23,-0.38
2026-12-06_10-15-39,0.56,0.11,-5.13,1.21,1.11,-4.03
2026-12-06_10-15-39,0.76,1.62,0.42,0.8,0.82,0.4
2026-12-06_10-15-39,0.53,5.49,11.3,6.12,11.61,0.31
2026-12-06_10-15-39,0.54,3.77,0.05,8.59,4.82,4.87
2026-12-06_10-21-59,0.81,0.9,1.35,6.73,5.83,-7.17
2026-12-06_10-28-33,0.44,3.1,10.1,7.89,10.98,-0.88
2026-12-06_10-28-33,0.98,0.7,1.16,13.48,12.79,-13.94
2026-12-06_10-28-33,0.59,6.84,10.57,11.65,18.49,-7.92
2026-12-06_10-28-33,0.72,0.9,-1.95,1.38,2.28,4.23
2026-12-06_10-28-33,0.98,6.44,15.9,10.12,16.56,0.66
2026-12-06_10-28-33,0.52,1.44,-5.28,6.79,5.35,0.07
2026-12-06_10-28-33,0.56,0.44,-6.73,6.45,6.01,0.72
2026-12-06_10-28-33,0.51,0.65,3.26,7.96,8.61,5.35
2026-12-06_10-28-33,0.97,6.04,4.99,0.91,5.13,0.14
2026-12-06_10-28-33,0.81,6.34,6.86,5.09,1.25,-5.6
2026-12-06_10-28-33,0.98,10.19,4.71,4.85,5.35,-0.63
2026-12-06_10-42-44,0.6,3.21,7.33,2.52,5.73,-1.6
2026-12-06_10-42-44,0.98,12.12,3.42,9.68,2.43,-0.98
2026-12-06_10-42-44,0.84,1.44,0.43,0.63,2.07,-1.63
2026-12-06_10-42-44,0.58,0.29,4.83,3.13,3.42,-1.41
2026-12-06_10-42-44,0.81,3.84,6.26,6.25,10.09,-3.83
2026-12-06_10-42-44,0.79,2.09,2.33,2.06,0.03,2.3
2026-12-06_10-42-44,0.73,2.16,-2.68,4.95,2.79,-0.12
2026-12-06_10-42-44,0.76,1.32,3.3,2.22,0.9,-4.2
2026-12-06_10-42-44,0.74,3.28,3.02,2.4,5.68,-2.66
2026-12-06_10-42-44,0.95,5.5,4.37,5.4,0.1,-4.28
2026-12-06_10-42-44,0.98,9.41,11.76,4.81,4.6,7.16
2026-12-06_22-29-46,0.54,1.62,9.07,9.54,11.17,2.1
2026-12-06_22-29-46,0.56,3.66,-0.61,4.47,0.81,-0.2
2026-12-06_22-29-46,0.81,1.19,-2.82,5.11,3.92,-1.1
2026-12-06_22-29-46,0.56,3.14,9.35,10.67,13.8,4.45
2026-12-06_22-29-46,0.72,0.68,10.85,17.42,18.1,7.26
2026-12-06_22-29-46,0.98,8.11,5.72,32.91,24.8,-30.52
2026-12-06_22-29-46,0.98,2.28,-51.33,25.49,23.21,-28.12
2026-12-06_22-29-46,0.98,0.71,91.47,48.81,49.52,41.95
2026-12-06_22-29-46,0.98,5.75,5.32,25.63,19.87,25.2
2026-12-06_22-29-46,0.98,2.86,16.12,24.77,27.63,-11.5
2026-12-06_22-29-46,0.98,0.94,13.45,30.79,31.73,-18.28
2026-12-06_22-29-46,0.98,0.44,16.81,39.15,39.59,22.78
2026-12-06_22-29-46,0.98,0.23,2.68,1.55,1.32,4.0
2026-12-06_22-57-55,0.63,0.08,4.27,6.07,6.15,-1.88
2026-12-06_22-57-55,0.57,4.34,-165.47,8.34,3.99,161.48
2026-12-06_22-57-55,0.46,3.39,2.58,1.36,4.75,-2.17
2026-12-06_22-57-55,0.42,0.94,3.58,3.67,4.61,-1.03
2026-12-06_22-57-55,0.65,6.76,12.09,1.61,8.37,3.72
2026-12-06_22-57-55,0.98,7.79,5.41,32.09,24.3,-29.71
2026-12-06_22-57-55,0.98,21.64,3.99,13.93,7.71,3.72
2026-12-06_22-57-55,0.98,22.04,2.35,22.19,0.15,2.51
2026-12-06_22-57-55,0.59,3.03,0.71,2.08,0.95,0.24
2026-12-06_22-57-55,0.98,2.54,0.53,2.07,0.47,-0.06
2026-12-06_22-57-55,0.98,0.0,3.86,21.71,21.71,17.85
2026-12-07_08-43-09,0.75,1.71,4.65,0.49,2.2,-2.45
2026-12-07_08-43-09,0.76,2.6,0.98,2.89,0.29,-1.27
2026-12-07_08-43-09,0.72,7.28,1.56,8.77,1.49,3.05
2026-12-07_08-43-09,0.79,1.05,3.47,3.92,4.97,-1.5
2026-12-07_08-43-09,0.98,9.53,8.17,3.76,5.77,2.4
2026-12-07_08-43-09,0.89,1.46,-0.27,1.1,2.55,2.82
2026-12-07_08-43-09,0.51,3.89,6.88,5.33,9.22,-2.34
2026-12-07_08-43-09,0.98,11.65,7.64,24.66,13.01,-20.64
2026-12-07_08-43-09,0.98,2.83,4.86,9.87,7.04,11.9
2026-12-07_09-07-45,0.98,4.06,1.41,2.46,1.6,-0.19
2026-12-07_09-07-45,0.72,8.44,11.65,3.43,11.88,-0.23
2026-12-07_09-07-45,0.68,4.06,0.25,2.26,1.8,-1.55
2026-12-07_09-07-45,0.62,4.0,-0.07,4.4,0.4,-0.34
2026-12-07_09-07-45,0.82,2.15,1.38,0.84,1.31,-0.07
2026-12-07_09-07-45,0.66,4.67,8.42,1.73,2.93,5.48
2026-12-07_09-07-45,0.74,0.09,-2.86,3.83,3.74,-0.88
2026-12-07_09-07-45,0.64,2.88,4.38,3.11,5.99,1.61
2026-12-07_09-07-45,0.86,5.48,5.65,2.61,2.87,-2.78
2026-12-07_09-07-45,0.51,1.66,9.6,12.14,13.81,4.21
2026-12-07_09-07-45,0.89,3.66,6.07,2.3,5.96,0.11
2026-12-07_09-07-45,0.68,3.78,-0.89,5.72,1.94,1.05
2026-12-07_09-07-45,0.98,14.56,30.42,20.33,34.89,-4.47
2026-12-07_09-07-45,0.98,4.67,-0.62,13.61,18.27,-18.89
2026-12-07_09-07-45,0.98,4.38,115.59,48.41,52.79,62.79
2026-12-07_09-07-45,0.4,1.42,8.27,9.33,10.74,2.47
2026-12-07_11-28-31,0.84,0.78,-1.24,0.06,0.71,1.95
2026-12-07_11-28-31,0.58,5.05,0.34,0.99,4.06,3.73
2026-12-07_11-32-25,0.61,5.06,-0.79,9.24,4.18,3.38
2026-12-07_11-32-25,0.74,4.71,3.8,0.52,4.19,0.39
2026-12-07_11-32-25,0.82,0.3,1.28,1.11,1.42,0.13
2026-12-07_11-32-25,0.62,1.17,-0.98,2.07,3.24,4.22
2026-12-07_11-32-25,0.43,1.21,-6.62,2.37,3.59,10.2
2026-12-07_11-32-25,0.73,8.56,1.29,24.5,15.94,17.23
2026-12-07_12-37-03,0.74,1.03,4.46,4.47,5.49,-1.04
2026-12-07_12-37-03,0.42,0.7,-6.05,3.85,3.15,-2.9
2026-12-07_12-37-03,0.61,1.5,10.36,0.53,0.97,9.39
2026-12-07_12-37-03,0.59,3.96,13.17,12.79,16.74,3.57
2026-12-07_12-37-03,0.58,2.09,-2.41,0.93,3.02,-5.44
2026-12-07_12-37-03,0.98,8.41,10.19,0.65,7.75,-2.44
2026-12-07_12-37-03,0.48,0.23,-3.85,2.41,2.18,-1.67
2026-12-07_12-37-03,0.54,5.27,-1.39,16.04,10.77,9.38
2026-12-07_12-37-03,0.53,1.27,-0.98,8.42,9.7,10.68
2026-12-07_12-37-03,0.98,1.65,22.61,39.26,40.91,-18.3
2026-12-07_12-37-03,0.51,0.44,-1.94,17.79,18.23,-20.16
2026-12-07_12-37-03,0.98,2.72,1.28,31.78,29.06,30.34
2026-12-07_12-37-03,0.98,11.0,20.17,20.38,31.39,-11.22
2026-12-07_17-16-52,0.45,0.17,-4.95,5.45,5.28,0.33
2026-12-07_17-16-52,0.75,8.16,6.61,0.04,8.2,-1.58
2026-12-07_17-16-52,0.66,3.41,9.54,4.76,8.16,1.38
2026-12-07_17-16-52,0.56,5.72,8.71,0.42,5.3,-3.41
2026-12-07_17-16-52,0.98,10.66,6.5,7.1,3.56,-2.94
2026-12-07_17-16-52,0.72,4.62,7.27,2.82,7.44,0.17
2026-12-07_17-16-52,0.57,0.07,6.55,11.37,11.45,-4.89
2026-12-07_17-16-52,0.72,0.87,10.23,18.22,19.09,-8.86
2026-12-07_17-16-52,0.98,10.54,12.91,0.04,10.58,2.32
2026-12-07_19-48-10,0.91,3.54,-0.59,7.33,3.79,3.2
2026-12-07_19-48-10,0.79,0.59,-2.81,26.62,26.02,-23.22
2026-12-07_19-48-10,0.88,5.29,-3.35,6.25,0.96,-2.4
2026-12-07_19-48-10,0.8,0.71,-0.69,2.52,1.81,1.11
2026-12-07_19-48-10,0.63,3.67,4.89,11.49,7.82,-12.71
2026-12-07_19-48-10,0.58,1.9,7.81,4.9,6.79,1.02
2026-12-07_19-48-10,0.85,3.15,1.18,1.22,1.93,0.75
2026-12-07_19-48-10,0.52,2.06,6.24,0.54,2.61,-3.64
2026-12-07_19-48-10,0.54,0.65,6.63,9.66,10.3,-3.67
2026-12-07_19-48-10,0.98,6.89,103.71,48.38,55.27,-48.44
2026-12-07_19-48-10,0.82,0.33,-2.98,6.89,7.22,10.19
2026-12-07_19-48-10,0.98,0.31,0.15,7.74,7.43,-7.57
2026-12-07_20-37-44,0.51,1.44,4.91,0.62,0.82,-4.1
2026-12-07_21-44-56,0.77,3.77,3.67,1.38,2.39,-1.28
2026-12-07_21-44-56,0.56,2.03,-4.3,10.27,8.25,-3.95
2026-12-07_21-44-56,0.65,7.51,8.61,3.84,11.34,2.73
2026-12-07_21-44-56,0.67,2.15,-2.18,4.31,2.17,0.02
2026-12-07_21-44-56,0.5,2.91,16.56,0.65,3.56,-13.0
2026-12-07_21-44-56,0.58,2.42,10.15,10.15,12.57,2.42
2026-12-07_21-44-56,0.93,3.74,2.32,1.06,4.8,-2.48
2026-12-07_21-44-56,0.98,4.08,13.83,0.81,3.28,10.56
2026-12-07_21-44-56,0.83,0.83,-4.18,18.62,17.78,-13.61
2026-12-07_22-05-56,0.55,0.07,-5.94,3.69,3.62,2.33
2026-12-07_22-05-56,0.49,2.49,-3.14,13.48,10.99,7.86
2026-12-07_22-05-56,0.77,7.05,3.13,0.81,6.25,-3.11
2026-12-07_22-05-56,0.98,1.31,24.15,20.26,21.57,2.58
2026-12-07_22-05-56,0.66,3.27,9.85,10.89,14.17,-4.32
2026-12-07_22-05-56,0.75,6.06,10.48,2.02,8.08,2.4
2026-12-07_22-05-56,0.62,1.19,4.65,5.27,6.45,-1.8
2026-12-07_22-05-56,0.68,7.75,9.55,5.44,13.19,-3.64
2026-12-07_22-05-56,0.98,3.29,1.46,9.16,5.87,7.33
2026-12-07_22-05-56,0.71,0.75,-3.9,18.14,18.89,22.79
2026-12-07_22-26-08,0.85,1.26,6.02,8.39,9.65,-3.63
2026-12-07_22-26-08,0.47,2.09,1.87,1.08,1.01,0.86
2026-12-07_22-26-08,0.98,0.59,5.29,20.78,21.38,-16.08
2026-12-07_22-26-08,0.98,1.0,-6.69,31.53,30.52,-23.83
2026-12-07_22-26-08,0.98,1.22,-93.62,46.44,45.21,-48.41
2026-12-07_22-26-08,0.98,4.21,2.36,21.76,25.97,-23.61
2026-12-07_22-26-08,0.98,0.04,5.07,16.44,16.49,11.42
2026-12-08_00-41-13,0.51,0.83,-0.19,8.67,9.5,-9.69
2026-12-08_00-41-13,0.79,3.62,7.62,5.93,9.55,-1.93
2026-12-08_00-41-13,0.72,2.48,9.69,6.88,9.36,0.33
2026-12-08_00-41-13,0.98,17.06,44.43,36.68,53.74,-9.31
2026-12-08_00-41-13,0.83,0.27,-2.57,2.81,3.08,5.65
2026-12-08_00-41-13,0.63,0.39,4.76,5.58,5.97,-1.21
2026-12-08_00-41-13,0.73,1.39,2.83,3.57,4.96,-2.13
2026-12-08_00-41-13,0.58,0.85,-3.41,6.8,7.65,-11.05
2026-12-08_12-54-53,0.81,2.48,3.37,0.89,3.37,-0.0
2026-12-08_12-54-53,0.51,1.64,5.44,5.14,6.78,-1.34
2026-12-08_12-54-53,0.98,11.79,13.56,4.84,16.63,-3.07
2026-12-08_12-54-53,0.98,2.71,7.61,1.35,4.06,-3.55
2026-12-08_12-54-53,0.54,0.49,-1.52,1.81,1.31,-0.21
2026-12-08_13-01-23,0.81,2.01,4.36,2.37,4.39,-0.03
2026-12-08_13-01-23,0.98,17.83,16.06,5.77,12.06,3.99
2026-12-08_13-01-23,0.98,1.19,7.87,19.64,20.83,-12.96
2026-12-08_13-01-23,0.98,5.79,30.59,14.04,19.83,-10.76
2026-12-08_13-01-23,0.65,1.47,5.59,5.27,6.74,1.14
2026-12-08_13-01-23,0.6,3.3,4.25,0.15,3.15,-1.09
2026-12-08_13-01-23,0.45,1.01,6.55,11.06,12.07,-5.52
2026-12-08_13-01-23,0.98,0.05,-4.77,4.05,4.0,0.78
2026-12-08_13-01-23,0.98,5.21,-3.98,14.14,8.93,4.95
2026-12-08_13-01-23,0.88,1.49,5.5,23.07,24.56,-19.06
2026-12-08_13-01-23,0.98,0.31,3.56,4.21,4.52,0.96
2026-12-08_13-01-23,0.98,10.64,3.86,3.7,6.94,3.09
2026-12-08_13-01-23,0.66,3.84,1.64,3.41,7.25,5.61
2026-12-08_13-57-03,0.98,9.65,10.53,2.14,7.51,3.01
2026-12-08_13-57-03,0.91,3.57,4.98,2.4,5.97,-0.99
2026-12-08_13-57-03,0.65,1.67,2.75,10.71,9.04,11.79
2026-12-08_13-57-03,0.44,2.43,-0.56,1.19,1.24,1.81
2026-12-08_13-57-03,0.86,3.25,5.31,0.09,3.34,1.98
2026-12-08_13-57-03,0.87,6.06,7.23,1.08,4.98,-2.25
2026-12-08_13-57-03,0.58,1.48,19.25,13.14,14.62,4.63
2026-12-08_13-57-03,0.59,0.7,-2.41,2.3,1.61,-0.8
2026-12-08_13-57-03,0.82,2.28,6.13,3.43,5.71,-0.42
2026-12-08_13-57-03,0.75,2.06,3.05,10.06,8.0,11.05
2026-12-08_13-57-03,0.6,0.68,2.03,39.84,39.17,-41.2
2026-12-08_13-57-03,0.92,0.83,5.46,33.3,34.13,-28.68
2026-12-08_13-57-03,0.98,4.93,-4.61,45.02,40.09,-35.47
2026-12-08_16-55-43,0.98,5.73,7.22,6.25,11.97,-4.75
2026-12-11_19-56-46,0.88,4.55,1.74,6.19,1.64,-3.38
2026-12-11_19-56-46,0.69,0.69,3.17,0.39,1.08,2.09
2026-12-11_19-56-46,0.74,2.82,1.94,5.53,2.71,4.66
2026-12-11_19-56-46,0.86,0.62,0.11,7.04,6.42,6.53
2026-12-11_19-56-46,0.83,0.46,-2.14,1.76,1.3,-0.85
2026-12-11_19-56-46,0.98,0.95,-0.71,0.55,1.51,-2.22
2026-12-11_19-56-46,0.98,4.08,-0.35,2.03,2.06,-2.41
2026-12-11_19-56-46,0.98,0.53,-5.42,30.78,30.24,24.82
2026-12-11_19-56-46,0.91,4.83,-0.51,9.85,5.02,-4.51
2026-12-11_19-56-46,0.98,6.03,0.26,15.52,9.5,-9.76
2026-12-11_19-56-46,0.98,0.02,-0.11,12.02,11.99,-11.89
2026-12-11_19-56-46,0.98,1.93,3.26,22.37,20.44,-23.7
2026-12-11_19-56-46,0.98,0.4,-3.62,19.56,19.17,15.55
2026-12-11_19-56-46,0.76,5.93,4.44,0.06,5.87,1.43
2026-12-11_19-56-46,0.83,0.03,7.66,32.24,32.27,-24.61
2026-12-11_19-56-46,0.98,0.49,7.71,21.62,22.11,-14.39
2026-12-11_19-56-46,0.98,1.24,1.15,17.76,16.53,17.68
2026-12-15_01-56-15,0.76,2.5,0.83,4.52,2.02,-2.85
2026-12-15_01-56-15,0.76,4.39,7.42,7.75,12.14,4.72
2026-12-15_01-56-15,0.98,1.76,2.11,2.59,0.83,2.93
2026-12-15_01-56-15,0.76,1.82,-3.0,2.61,0.79,2.21
2026-12-15_01-56-15,0.98,7.22,2.7,4.48,11.7,-8.99
2026-12-15_01-56-15,0.8,0.75,0.94,0.6,0.15,0.79
2026-12-15_01-56-15,0.87,4.94,8.23,0.19,5.13,-3.1
2026-12-15_01-56-15,0.53,3.1,5.44,7.34,10.44,-5.01
2026-12-15_01-56-15,0.98,13.65,13.56,8.23,21.89,8.33
2026-12-15_01-56-15,0.98,8.41,-9.0,19.65,11.24,-2.23
2026-12-15_01-56-15,0.77,1.03,-5.1,2.59,1.56,3.54
2026-12-15_01-56-15,0.98,0.89,-1.11,0.23,1.12,-2.23
2026-12-15_01-56-15,0.98,1.52,3.02,6.55,8.06,-5.04
2026-12-15_01-56-15,0.98,0.52,-0.43,3.78,4.29,4.72
2026-12-15_01-56-15,0.66,1.36,1.06,12.04,10.68,11.74
2026-12-15_01-56-15,0.98,5.93,2.67,13.65,7.72,-10.38
2026-12-15_01-56-15,0.98,0.25,0.56,2.59,2.34,2.9
2026-12-15_02-22-11,0.43,0.13,-0.11,0.09,0.22,0.33
2026-12-15_02-22-11,0.32,3.23,2.43,2.97,6.2,-3.77
2026-12-15_02-22-11,0.89,14.34,0.89,12.96,1.37,0.48
2026-12-15_02-22-11,0.43,4.75,0.72,3.08,1.68,0.96
2026-12-15_02-22-11,-1,4.76,0.97,1.11,5.86,4.9
2026-12-15_02-22-11,0.71,2.74,0.26,10.35,7.61,7.87
2026-12-15_02-22-11,0.98,22.02,6.46,13.14,8.88,-2.42
2026-12-15_02-22-11,0.77,12.62,3.96,8.42,4.21,0.25
2026-12-15_02-22-11,0.75,4.15,1.03,3.34,0.81,-0.22
2026-12-15_02-22-11,0.4,2.1,0.83,0.35,2.44,-1.61
2026-12-15_02-22-11,0.75,1.27,-0.56,1.46,0.19,0.38
2026-12-15_02-22-11,0.68,2.01,-2.67,4.04,2.02,-0.64
2026-12-15_02-22-11,0.88,17.11,5.44,10.76,6.35,-0.91
2026-12-15_02-22-11,0.98,5.97,4.83,0.39,5.58,0.75
2026-12-15_02-22-11,0.68,7.71,1.48,6.73,0.98,-0.5
2026-12-15_02-22-11,0.98,17.53,-2.22,19.74,2.2,-0.02
2026-12-15_02-22-11,0.98,18.52,1.77,16.04,2.48,-0.71
2026-12-15_02-22-11,0.71,2.09,-3.94,4.8,2.71,1.23
2026-12-15_02-22-11,0.98,16.84,1.99,15.13,1.71,-0.28
2026-12-15_02-22-11,0.93,17.57,4.94,12.92,4.64,0.29
2026-12-15_02-22-11,0.94,16.42,2.57,13.43,2.99,-0.42
2026-12-15_02-22-11,0.53,6.76,3.82,3.97,2.79,1.03
2026-12-15_02-22-11,0.67,5.37,2.51,0.38,5.76,-3.25
2026-12-15_02-22-11,0.88,13.77,3.18,10.01,3.75,-0.58
2026-12-15_02-22-11,0.57,0.89,0.84,0.4,0.48,-0.36
2026-12-15_02-22-11,0.65,0.57,-3.49,4.22,3.65,-0.16
2026-12-15_02-22-11,0.48,6.95,0.79,7.48,0.54,-1.32
2026-12-15_02-22-11,0.29,0.44,0.14,0.5,0.94,0.8
2026-12-15_02-22-11,0.43,0.01,-2.89,2.63,2.62,0.27
2026-12-15_02-22-11,0.45,0.37,-0.06,0.91,0.54,0.48
2026-12-15_02-22-11,0.98,20.23,2.39,18.62,1.6,0.79
2026-12-15_02-22-11,0.76,10.01,-0.37,11.05,1.04,0.67
2026-12-15_02-22-11,0.63,7.02,3.19,2.88,4.15,0.96
2026-12-15_02-22-11,0.47,3.01,0.16,0.8,2.21,2.05
2026-12-15_02-22-11,0.85,5.25,0.15,5.09,0.16,-0.01
2026-12-15_02-22-11,0.4,1.41,-3.45,10.92,9.51,6.06
2026-12-15_02-22-11,0.65,6.44,2.47,3.42,3.02,0.55
2026-12-15_02-22-11,0.98,17.32,2.69,15.41,1.9,0.79
2026-12-15_02-22-11,0.37,2.1,1.53,0.41,1.68,0.15
2026-12-15_02-22-11,0.72,6.39,2.04,4.64,1.75,-0.29
2026-12-15_02-22-11,0.98,16.69,2.79,14.37,2.31,0.48
```

