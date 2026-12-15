[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# Final review: aim-line fixes and the contact delay (same thread)

Below are the changes made after your independent analysis, and their measured results. Please review them.

1. Look for errors, weak evidence and unstated assumptions in the code (`final_diff.patch`, tests in `final_tests.patch`) and in the measurements below.
2. Say whether each change should ship, ship with a change, or be held back. Give the reason.
3. On the contact delay, say whether keeping 15 ms is right given section C. If not, say which test would decide it.

Do not explore the repository. The patches and the numbers are the evidence. A short answer is fine.

## A. Changes

All changes were made test-first. Final state: platovision_tests 175/175, ctest 5/5, CMake Release and MSBuild Release x64 with no warnings.

| # | Change | Where |
|---|---|---|
| 1 | **Short guide disagrees with the stick.** A guide under 15R with no stick at its direction: the stick is looked for at ±5° (min span 12R); if found it sets the aim alone. This is your case 1, −162.3 vs −166.7. | `withCueStick` |
| 2 | **Mid guide (8–15R), stick not on felt.** This is the stick over the rail and frame in 0041, 602–604 s. The rail-side wood search, limited to ±6° of the guide in 0.5° steps, sets the aim only when it is more than 1° from the guide. | same |
| 3 | **Short guide (<8R), no stick within ±5°.** The wood search runs all round. When it disagrees with the guide by more than 1°, the stick is measured along that line (min span 6R) and sets the aim, or the wood line is used. This is 0041 at 908.7 s and 1851–1855 s, where a 4–5R guide read 22–46°, −106° or about 90° against a stick at 33.6° / 77.7°. | same |
| 4 | **No guide or ring found.** The wood search now runs anywhere, not only within 6R of a rail, and is refined with `measureCueStick` (min span 6R) when the stick lies on felt. This is 0041, 1558–1563 s: the stick was in plain view in mid-table and no line was drawn for 5 s. | end of `detect` |
| 5 | **Line continuing behind the ball.** A guide candidate is rejected when its own line continues 1.3–6R behind the ball on at least 60% of samples. This is the table's head-string line (3 px wide, (96, 175, 101) on felt (71, 161, 76)) through a placed or resting ball. A sample counts only if the colour 0.3R to either side of it matches the felt 1R out, within an RGB sum of 45. The first version had no such check and dropped the opponent's faint guide in 0040 (318.8–321.0 s, 349.7 s). There the see-through stick behind the ball is a 10–12 px band, (165, 195, 125), with a dark edge. | `continuesBehindBall` |
| 6 | **Non-penetration.** A detected ball nearer than 2R to the cue centre is dropped when at least 60% of its points 0.45–0.75R out (away from the cue, ±60°) match the felt 2.2R out (RGB sum < 60, both felt-tinted). Cases: 0040 at 114.98 s (fake ball 1.61R out, 0.73R across the aim), and 0041 at 1557.75–1558.11 s (one at about 1.95R, 30° off the aim, bent the drawn path 60°). Real balls touching the cue (red, dark green, black, white) at 1.6/1.8/1.95R read are kept in the test. | `AimDetector::isCueEdgeArtifact`, pipeline ball filter |

**Not changed:**
- the hold policy;
- the contact delay (15 ms);
- the rail laws.

## B. Results

**Builds and data.**
- B = the 2566107 build; H = the final build.
- Windows are the owner's frames in the 10 s before each charged owner stroke (badge-confirmed turn).
- 0040 and 0041 are natural play, 0042 is the dedicated recording. None of them was used to fit any constant. The thresholds above were set from the cases named, which lie inside these recordings, so the window numbers are not held-out for those cases.

**Aim windows.**
- A flicker is the drawn aim leaving a value by more than 1° for 1–3 frames and returning within 0.3°.
- A blink is the line vanishing for 1–3 frames and returning.

| Recording | Owner aim | Flickers/min B → H | Blinks B → H | Drawn B → H | Frames lost | Frames gained |
|---|---|---|---|---|---|---|
| 0040 | 2.9 min | 1.71 → 0 (5 → 0) | 0 → 0 | 85.63% → 85.90% | 0 | 19 |
| 0041 | 6.6 min | 9.70 → 3.49 (64 → 23) | 2 → 1 | 87.22% → 89.39% | 0 | 350 |
| 0042 | 3.5 min | 0 → 0 | 0 → 0 | 72.24% → 72.44% | 0 | 17 |

**Remaining flickers in 0041, by source:**
- guide 8–15R: 14 (mostly 1.0–1.2° steps at 600–604 s and 1129–1220 s);
- guide <8R or ring: 8;
- stick: 1.

**Sensitivity of change 2's 1° gate,** simulated on the same traces:
- 1.5° gives 31 flickers; 2° gives 34;
- launch errors are identical at 1°, 1.5° and 2°.

**Cases** (jumps over 1° between consecutive drawn owner frames, B → H):

| Case | B | H | Notes |
|---|---|---|---|
| 0040 333–341 | 8 | 0 | |
| 0042 324 placement | 14 (33 drawn frames) | 0 (3 drawn) | |
| 0042 214.6–215.4, end of roll on the head string | 13 wrong frames | 0 drawn | |
| 0041 600–606 | 25 | 12 | max step 1.30° |
| 0040 114.5–116 | 3 | 1 | the −99° jump is gone; the one left (−160.2 → −157.4° on a 24–25R guide) is identical in B |
| 0041 908.6–909.1 | 12 | 0 | all frames now 33.61–33.67° |
| 0041 1850–1856 | 85 | 4 | see below |
| 0041 1558–1563 | 0 of 203 frames drawn | 203 drawn | 74.0–75.1°, all from the stick |

The 4 jumps left in 0041 1850–1856:
- 2 are at 1850.46–1850.51 s, while the cue ball was being moved into place (its read centre jumps 605 → 685 → 707 → 740 → 795 → 778 px). They are identical in B;
- 2 are one frame at 1852.578 s. There the detector read 77.44° correctly, but a contact at the cue centre bent the drawn path to 144.9°. B has the same frame.

**Opponent's turn** (0040, 318–322 s and 347–350 s, 278 frames): H is identical to B.

**Contact at the cue centre** (owner drawn frames, first contact at under 0.3R from the cue centre):

| Recording | B | H |
|---|---|---|
| 0041 | 47 | 8 |
| 0040 | 0 | 0 |
| 0042 | 0 | 0 |

**Launch accuracy.** The drawn aim in the last drawn frame 0.05–0.6 s before the cue ball moved is compared with the cue ball's first observed direction. 92 owner strokes had a line in both builds.

| Power | n | Median B → H | P90 B → H | H better / worse |
|---|---|---|---|---|
| <0.5 | 12 | 0.16 → 0.11 | 0.36 → 0.66 | 3 / 1 |
| 0.5–0.8 | 28 | 0.06 → 0.06 | 0.39 → 0.45 | 2 / 2 |
| ≥0.8 | 52 | 0.05 → 0.05 | 0.29 → 0.28 | 2 / 1 |

**Strokes that changed** (signed error, B → H):

| Stroke | Power | B → H |
|---|---|---|
| 0040 144.84 | 0.80 | −0.06 → −0.12 |
| 0041 162.49 | 0.32 | −0.36 → 0.66 |
| 0041 206.61 | 0.43 | 2.03 → 1.88 |
| 0041 594.73 | 0.75 | 10.90 → 10.98 |
| 0041 626.2 | 0.68 | −0.18 → −0.01 |
| 0041 650.35 | 0.98 | 1.03 → 0.80 |
| 0041 701.45 | 0.44 | −0.17 → −0.06 |
| 0041 1222.07 | 0.65 | −0.02 → 0.45 |
| 0041 1227.48 | 0.48 | −0.13 → 0.00 |
| 0042 474.75 | 0.79 | −0.07 → 0.01 |
| 0042 831.32 | 0.84 | −0.06 → 0.00 |

The two strokes that got worse by more than 0.1° (162.49 and 1222.07) are not moved readings. B drew no line in their last 0.3 s; H draws one there from the wood search (change 4), 0.66° and 0.45° off. B's figure comes from an earlier frame.

**Timing.** `pipeline_benchmark`, 1200 frames per run, alternating B/H, 3 pairs per recording:

| Recording (from) | Total mean B → H | Total P95 B → H | Total P99 B → H | Aim-stage mean B → H | Aim-stage P95 B → H |
|---|---|---|---|---|---|
| 0041 (1540 s, 2 pairs) | 11.69 → 11.73 ms | 16.21 → 16.36 | 20.57 → 20.17 | 0.706 → 0.735 | 5.08 → 5.21 |
| 0040 (320 s, 2 pairs) | 11.50 → 11.30 | 16.41 → 16.55 | 19.17 → 18.91 | 0.782 → 0.865 | 4.52 → 4.76 |
| 0042 (300 s, 1 pair) | 12.13 → 11.90 | 20.93 → 20.83 | 25.40 → 26.00 | 1.869 → 1.911 | 6.07 → 6.43 |

The third pair (and the second on 0042) ran under machine load, where every stage doubled, table detection included. Those runs are left out of the table, but they agree: aim 1.42 → 1.51 and 3.79 → 3.81.

Prediction frames per 1200:
- 0041: 797 → 817;
- 0040: 612 → 613;
- 0042: 461 → 423. All 38 are at 324.29–325.27 s, the placement on the head-string line.

## C. Contact delay: what was measured

The data covers owner ball-first strokes. The per-stroke error is |drawn struck direction − observed struck direction|.

**Game frame interval while balls move** (container timestamps, 31 recordings):
- the median is 24.6–28.7 ms in every recording;
- for 0041 it is 25.0 ms;
- its correlation with each recording's best delay is −0.20.

**Game mode.** Old 2v2 recordings have best delays of 0–20 ms, like the 1v1 recordings.

**Arrival speed.** In 0041 the engine's arrival speed matches the measured speed (ratio 0.99, n=36).

**Is 0041 beyond chance?**

| Sample | Result |
|---|---|
| Whole of 0041 (best 3.75 ms) | Random sets of 38 old strokes reach a best of 3.75 ms or less in 10.8% of 400 draws |
| 0041 at charge ≥0.8 | median(15 ms) − median(5 ms) = 10.61° (n=12); random sets of 12 old strokes at the same charge reach it in 0 of 2000 draws (old quartiles −0.94/0.17/1.53°) |

**Fixed delays, median error by charge (n):**

| delay | old <0.5 | old 0.5–0.8 | old ≥0.8 | 0040 0.5–0.8 | 0040 ≥0.8 | 0041 <0.5 | 0041 0.5–0.8 | 0041 ≥0.8 |
|---|---|---|---|---|---|---|---|---|
| 0 ms | 6.65 (19) | 5.58 (136) | 6.16 (132) | 6.03 (6) | 5.00 (11) | 1.69 (11) | 2.71 (15) | 2.73 (12) |
| 5 ms | 6.97 | 5.05 | 5.75 | 6.16 | 4.03 | 1.28 | 1.16 | 2.41 |
| 7.5 ms | 6.57 | 5.11 | 5.95 | 6.11 | 3.95 | 0.79 | 1.61 | 3.49 |
| 10 ms | 6.14 | 4.68 | 5.60 | 6.06 | 3.86 | 1.12 | 2.52 | 6.43 |
| 15 ms | 5.39 | 4.44 | 5.99 | 5.97 | 2.95 | 0.92 | 4.05 | 13.02 |

**Chronological session learner (simulation only).**
- Each stroke uses only earlier strokes of its own recording.
- The delay leaves 15 ms only when the summed truncated error (cap 15°) over earlier strokes improves by at least 20°.
- Result: no change on any of the 31 old recordings or on 0040.
- On 0041, compared with fixed 15 ms:

| Charge | Fixed 15 ms | Learned | Better / worse |
|---|---|---|---|
| ≥0.8 | 13.02 | 2.03 | 9 / 1 |
| 0.5–0.8 | 4.05 | 1.76 | 13 / 1 |
| <0.5 | 0.92 (P90 7.49) | 1.65 (P90 3.10) | 3 / 4 |

The threshold was picked from 10/20/40, all on these same data.

**Cue-ball impulse as a live estimate of the normal** (unit(v− − v+) against the struck ball's observed direction), median error:

| Cut angle | Old | New |
|---|---|---|
| 5–25° | 2.6° (n=100) | 3.6° (n=18) |
| 25–45° | 9.6° (n=75) | 13.3° (n=15) |
| 45–75° | 16.6° (n=33) | 15.3° (n=9) |

The live pipeline tracks only the cue ball.

**Decision taken:**
- 15 ms is kept.
- The session learner is not built, because a live learner would need the struck ball tracked live.
- 0042 has 13 ball-first strokes, but none has a power reading or an observed struck direction, so it adds nothing here.

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-aim\final_tests.patch

```
diff --git a/tests/VisionTests.cpp b/tests/VisionTests.cpp
index c3f0587..a890f68 100644
--- a/tests/VisionTests.cpp
+++ b/tests/VisionTests.cpp
@@ -502,6 +502,186 @@ TEST(cue_stick_steadies_a_short_skewed_guide)
     CHECK(angleBetween(aim.direction, scene.aim) > 0.4);
 }
 
+// قيم-0040, 333-340 s: a cue ball near a corner, a guide 5.6 radii long to a
+// ring at the rail, and the stick 25 radii long behind the ball. The guide
+// alone read -162.3 deg; the stick and the ring's center both lay at -166.7.
+// The stick was looked for only within 3 degrees of the guide, so frames
+// swapped between the two readings and the line shook by 4.4 degrees.
+TEST(cue_stick_sets_the_aim_when_a_short_guide_is_more_than_three_degrees_off)
+{
+    for (const float error : {-4.5f, 4.5f, -7.0f})
+    {
+        const cv::Point2f cue(540.4f, 1500.7f);
+        const auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {5.6f, error, true});
+        const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
+        CHECK(aim.valid);
+        CHECK(aim.stick.valid);
+        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.08);
+    }
+}
+
+namespace
+{
+    // A wooden stick as the game draws it, 0.6 radii wide, from 2 to 32 radii
+    // behind the ball, and the cue ball drawn again on top.
+    void drawWoodenStick(cv::Mat& frame, cv::Point2f cue, cv::Point2f aim, float r)
+    {
+        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
+        const cv::Point2f across(-aim.y, aim.x);
+        const cv::Point2f nearEnd = cue - aim * (2.0f * r), farEnd = cue - aim * (32.0f * r);
+        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
+            fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
+            fixed(nearEnd - across * (0.3f * r))};
+        cv::fillConvexPoly(frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
+        cv::circle(frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
+    }
+}
+
+// قيم-0041, 908.7-909.0 s and 1851-1855 s: a guide of 4-5 radii read 10-140
+// degrees off the stick on many frames, while the stick, 30 radii long on the
+// felt, was found on the others. Looked for only near the guide, the stick
+// was missed and the line jumped.
+TEST(stick_sets_the_aim_when_a_short_guide_points_far_off)
+{
+    const auto rect = referenceRect();
+    const cv::Point2f cue(540.4f, 1400.3f);
+    for (const float error : {-12.0f, 12.0f, 140.0f})
+    {
+        auto scene = renderScene(cue, 35.0f, {300, 1900}, true, {5.0f, error, false});
+        drawWoodenStick(scene.frame, cue, scene.aim, scene.radius);
+        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, scene.radius);
+        CHECK(aim.valid);
+        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.3);
+    }
+}
+
+// قيم-0041, 1558-1563 s: the cue ball in mid-table, the guide too short to
+// read and the ring joined to its lines, the stick in plain view: no line was
+// drawn for five seconds. The stick alone gives the aim, as it does at a rail.
+TEST(stick_alone_gives_the_aim_in_mid_table)
+{
+    const auto rect = referenceRect();
+    const cv::Point2f cue(540.4f, 1400.3f);
+    for (const float degrees : {35.0f, -100.0f, 170.0f})
+    {
+        auto scene = renderScene(cue, degrees, {300, 1900}, false);
+        drawWoodenStick(scene.frame, cue, scene.aim, scene.radius);
+        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, scene.radius);
+        CHECK(aim.valid);
+        if (aim.valid)
+            CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.3);
+    }
+}
+
+// قيم-0041, 602-604 s: the cue ball 3 radii from the left rail, a guide 9
+// radii long to a ring, and a long clear stick behind the ball lying over the
+// rail and the frame, not the felt. The felt-bounded stick search found under
+// 6 radii of it, so the guide alone set the aim and the line jumped 1-4
+// degrees every few frames.
+TEST(stick_over_the_rail_sets_the_aim_of_a_mid_length_guide)
+{
+    const auto rect = referenceRect();
+    const float r = 0.028f * rect.width;
+    const cv::Point2f cue(static_cast<float>(rect.x) + 3.0f * r, 1500.3f);
+    for (const float error : {-2.5f, 2.5f})
+    {
+        auto scene = renderScene(cue, 60.0f, {700, 1900}, true, {9.0f, error, false});
+        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
+        const cv::Point2f across(-scene.aim.y, scene.aim.x);
+        const cv::Point2f nearEnd = cue - scene.aim * (2.0f * r), farEnd = cue - scene.aim * (32.0f * r);
+        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
+            fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
+            fixed(nearEnd - across * (0.3f * r))};
+        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
+        cv::circle(scene.frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
+        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, r);
+        CHECK(aim.valid);
+        CHECK_NEAR(angleBetween(aim.direction, scene.aim), 0.0, 0.3);
+    }
+    // The stick read there is good to about half a degree (0.26-0.79 deg off
+    // the launch on three قيم-0041 strokes where the guide was within 0.4), so
+    // it only overrules a guide more than a degree away.
+    for (const float error : {-0.6f, 0.6f})
+    {
+        auto scene = renderScene(cue, 60.0f, {700, 1900}, true, {9.0f, error, false});
+        const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
+        const cv::Point2f across(-scene.aim.y, scene.aim.x);
+        const cv::Point2f nearEnd = cue - scene.aim * (2.0f * r), farEnd = cue - scene.aim * (32.0f * r);
+        const std::vector<cv::Point> outline{fixed(nearEnd + across * (0.3f * r)),
+            fixed(farEnd + across * (0.3f * r)), fixed(farEnd - across * (0.3f * r)),
+            fixed(nearEnd - across * (0.3f * r))};
+        cv::fillConvexPoly(scene.frame, outline, cv::Scalar(52, 96, 160), cv::LINE_AA, 4);
+        cv::circle(scene.frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
+        const auto aim = AimDetector{}.detect(scene.frame, rect, cue, r);
+        CHECK(aim.valid);
+        CHECK_NEAR(angleBetween(aim.direction, scene.aim), std::abs(error), 0.1);
+    }
+}
+
+// قيم-0042, 324.3-324.7 s: while the owner placed the cue ball (ball in hand)
+// the game drew a thin line through it across the whole table, with no stick
+// and no ring. It was read as a guide 15 radii long, and the drawn aim swapped
+// between 0 and 180 degrees seven times in 0.35 s. The game's guide only runs
+// ahead of the ball.
+TEST(a_line_through_the_cue_ball_on_both_sides_is_not_an_aim)
+{
+    // On the recording the line is felt-tinted, (96, 175, 101) on felt of
+    // (71, 161, 76), 3 px wide, and passes 3.9 px (0.19 radii) from the
+    // ball's center.
+    const cv::Point2f cue(540.4f, 1500.7f);
+    for (const float degrees : {90.0f, 63.0f})
+        for (const int look : {0, 1, 2})
+        {
+            auto scene = renderScene(cue, 0.0f, {300, 1900}, false);
+            const double a = degrees * CV_PI / 180.0;
+            const cv::Point2f way(static_cast<float>(std::sin(a)), static_cast<float>(std::cos(a)));
+            const cv::Point2f aside = look == 2 ? cv::Point2f(-way.y, way.x) * (0.19f * scene.radius) : cv::Point2f();
+            const cv::Point2f from = cue + aside - way * (12.0f * scene.radius), to = cue + aside + way * (12.0f * scene.radius);
+            const cv::Scalar colors[] = {cv::Scalar(175, 205, 175), cv::Scalar(235, 240, 235), cv::Scalar(65, 154, 55)};
+            cv::line(scene.frame, cv::Point(cvRound(from.x * 16), cvRound(from.y * 16)),
+                cv::Point(cvRound(to.x * 16), cvRound(to.y * 16)), colors[look], look + 1, cv::LINE_AA, 4);
+            cv::circle(scene.frame, cv::Point(cvRound(cue.x * 16), cvRound(cue.y * 16)), cvRound(scene.radius * 16),
+                cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
+            const auto aim = AimDetector{}.detect(scene.frame, referenceRect(), cue, scene.radius);
+            CHECK(!aim.valid);
+        }
+}
+
+// On the opponent's turn (قيم-0040, 318.8-321.0 s and 349.7 s) the game draws
+// the guide faint and the stick see-through: a band 10-12 px wide behind the
+// ball, (165, 195, 125) on felt of (80, 170, 72), with a dark edge of
+// (50, 125, 45). Unlike the 3 px table line it is not felt 0.3 radii either
+// side of its middle, so it is no reason to drop the guide in front.
+TEST(see_through_stick_behind_the_ball_keeps_the_faint_guide)
+{
+    const cv::Point2f cue(540.4f, 1500.7f);
+    const auto fixed = [](cv::Point2f p) { return cv::Point(cvRound(p.x * 16), cvRound(p.y * 16)); };
+    for (const float degrees : {100.0f, 63.0f, -150.0f})
+        for (const float length : {7.7f, 12.8f})
+        {
+            auto scene = renderScene(cue, degrees, {300, 1900}, false);
+            const float r = scene.radius;
+            const cv::Point2f aim = scene.aim, across(-aim.y, aim.x);
+            cv::line(scene.frame, fixed(cue + aim * (1.3f * r)), fixed(cue + aim * (length * r)),
+                cv::Scalar(142, 197, 147), 3, cv::LINE_AA, 4);
+            const cv::Point2f nearEnd = cue - aim * (2.0f * r), farEnd = cue - aim * (30.0f * r);
+            const auto band = [&](float from, float to, const cv::Scalar& color)
+            {
+                const std::vector<cv::Point> outline{fixed(nearEnd + across * (from * r)),
+                    fixed(farEnd + across * (from * r)), fixed(farEnd + across * (to * r)),
+                    fixed(nearEnd + across * (to * r))};
+                cv::fillConvexPoly(scene.frame, outline, color, cv::LINE_AA, 4);
+            };
+            band(-0.3f, 0.15f, cv::Scalar(125, 195, 165));
+            band(0.15f, 0.3f, cv::Scalar(45, 125, 50));
+            cv::circle(scene.frame, fixed(cue), cvRound(r * 16), cv::Scalar(245, 245, 245), cv::FILLED, cv::LINE_AA, 4);
+            const auto detected = AimDetector{}.detect(scene.frame, referenceRect(), cue, r);
+            CHECK(detected.valid);
+            if (detected.valid)
+                CHECK_NEAR(angleBetween(detected.direction, aim), 0.0, 1.0);
+        }
+}
+
 // The owner's 1v1 match 13 of December 6-7 (MatchLogs قيم-0013, 620-628 s):
 // the cue ball rested against a rail, no guide was drawn, and while the
 // owner charged the shot the wooden stick drew back until its tip was about
@@ -676,6 +856,46 @@ TEST(pipeline_draws_the_rail_path_from_a_ghost_ring)
         CHECK(stats.prediction.cuePath.front().endType == CollisionType::Cushion);
 }
 
+// قيم-0040, 114.98 s: where the guide leaves the cue ball, its edge and the
+// guide were read as a ball 1.61 radii from the cue center, 0.73 radii off
+// the aim; the line met it at distance zero and bent to -99 degrees for a
+// frame. Its part outside the cue ball is felt. A real ball touching the cue
+// ball, read as near as 1.6 radii, shows its own color there.
+TEST(a_ball_sunk_into_the_cue_ball_over_felt_is_no_ball)
+{
+    const cv::Point2f cue(540.4f, 1500.7f);
+    const auto scene = renderScene(cue, 156.6f - 90.0f, {300, 1900});
+    const float r = scene.radius;
+    const cv::Point2f across(-scene.aim.y, scene.aim.x);
+    for (const float side : {-1.0f, 1.0f})
+    {
+        const cv::Point2f fake = cue + scene.aim * (1.44f * r) + across * (side * 0.73f * r);
+        CHECK(AimDetector::isCueEdgeArtifact(scene.frame, cue, fake, r));
+        // قيم-0041, 1557.75-1558.11 s: one nearer touching, 30 degrees off
+        // the aim, bent the drawn path 60 degrees at the cue ball on 3 frames.
+        const cv::Point2f touching = cue + (scene.aim * 0.87f + across * (side * 0.5f)) * (1.95f * r);
+        CHECK(AimDetector::isCueEdgeArtifact(scene.frame, cue, touching, r));
+    }
+    // Real balls touching the cue ball, ahead and beside the aim, read up to
+    // 0.4 radii too near: red, dark green, black and a white-banded stripe.
+    for (const auto& color : {cv::Scalar(30, 30, 200), cv::Scalar(20, 90, 40), cv::Scalar(15, 15, 15),
+             cv::Scalar(235, 235, 235)})
+        for (const float degrees : {0.0f, 27.0f, -60.0f})
+        {
+            auto real = renderScene(cue, 156.6f - 90.0f, {300, 1900});
+            const double a = degrees * CV_PI / 180.0;
+            const cv::Point2f way(scene.aim.x * static_cast<float>(std::cos(a)) - scene.aim.y * static_cast<float>(std::sin(a)),
+                scene.aim.x * static_cast<float>(std::sin(a)) + scene.aim.y * static_cast<float>(std::cos(a)));
+            const cv::Point2f ball = cue + way * (2.0f * r);
+            cv::circle(real.frame, cv::Point(cvRound(ball.x * 16), cvRound(ball.y * 16)), cvRound(r * 16), color,
+                cv::FILLED, cv::LINE_AA, 4);
+            for (const float read : {1.6f, 1.8f, 1.95f})
+                CHECK(!AimDetector::isCueEdgeArtifact(real.frame, cue, cue + way * (read * r), r));
+        }
+    // Two radii or more out it does not overlap the cue ball.
+    CHECK(!AimDetector::isCueEdgeArtifact(scene.frame, cue, cue + scene.aim * (2.0f * r) + across * (0.7f * r), r));
+}
+
 // The stick's tip and its rail crossing were read as balls; a real ball
 // under the stick must stay.
 TEST(stick_artifacts_are_told_from_real_balls)
```

