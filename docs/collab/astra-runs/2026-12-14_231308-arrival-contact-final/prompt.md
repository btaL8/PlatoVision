[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# المراجعة النهائية: التعديلات المنفّذة ونتائجها

استمرار لخيط `arrival-contact-confidence`. **لا تقرأ أي ملف آخر.** كل ما تحتاجه مرفق: `final.patch` فيه الفرق الكامل للكود والاختبارات. المطلوب مراجعة نقدية مختصرة بجهد high.

## ما نُفّذ

### C1: مركز البيضاء في أداة التصدير
`track_export` كان يصدّر مركز `trackCue`. صار يصدّر مركز حدود الكرة نفسه الذي يستعمله الخط الحي، عبر `TrajectoryPrecision::trackedCueCenter`.

على 638 إطارًا متحركًا حقيقيًا، قيس الفرق عن مركز الحدود المستقل (تطبيق Python للتعريف نفسه، يعمل منفصلًا عن الكود):

| المصدر | dx | dy |
|---|---:|---:|
| قبل | −0.74 | −2.09 |
| بعد | 0.00 | −0.01 |

### C2: خطوط الجدار في إحداثيات مركز الحدود
خطوط `contactBounds` ضُبطت سابقًا على مركز الحركة المسجَّل. قيس انحياز هذا المركز عن مركز الحدود على 1888 إطارًا متحركًا: dx −1.0، وdy بين −2.96 و−3.42، ثابت تقريبًا مع السرعة.

التعديل: إزاحة الخطوط +1.0 px في x و+3.25 px في y على الطاولة المرجعية. **لا يوجد معامل مُلاءَم في هذا التعديل.**

### C3: تماسك الانزلاق للضربة بلا سبين جانبي
هذا التعديل من اكتشافك: η≈0.0191β.

- **تحققتُ** على جدولي `rebounds` الخاص: الميل +0.0191 [0.0181, 0.0201]، ووسيط |η| ينخفض من 0.139 إلى 0.018 بعد إزالة الميل.
- **السبب الجذري:** الكرة البيضاء تستعمل `rubAgainstCushion`، لا 0.68. في منطقة التماسك يعطي القانون tan(out) = C/(1+C)/e·tan(in)، أي 0.6635 مع C=1.702 وe=0.9494.
- **القياس المباشر** من اتجاهَي الدخول والخروج المرصودين حول عمودي الجدار الهندسي: 127 ارتدادًا أول بلا سبين جانبي، بزاوية دخول ≤25°، من 30 مباراة. النسبة 0.6768، وفترة ثقتها بإعادة سحب المباريات [0.6761, 0.6773]. القيمة ثابتة لكل قوة وكل جدار وكل نصف من المباريات (0.6765–0.6774).
- **حساب المعامل:** C = s·e/(1−s·e) = 1.798.

**جرّبت ثلاثة أشكال:**

| الشكل | النتيجة |
|---|---|
| C=1.798 عالميًا | حسّن ضربات الجدار الواحد بمقدار −0.82° [−1.07, −0.56]، وأفسد ضربات الجدارين فأكثر بمقدار +1.85° [+0.03, +3.69]. السبب أن C يغيّر السبين المحمول في منطقة الانزلاق. |
| C'=1.798 في منطقة التماسك فقط | الكل −0.51° [−0.91, −0.10]، لكن ميل ضعيف للسوء في ضربات السبين الجانبي والجدران المتعددة. |
| **المعتمد:** C' في منطقة التماسك فقط، ومزجها مع C حسب وزن القرص نفسه (0 عند \|dial\|≤0.025، و1 عند ≥0.08) | انظر الأرقام أدناه. |

**تفاصيل الشكل المعتمد:**
- منطقة الانزلاق والسبين المحمول فيها لم يتغيرا.
- الكرة المضروبة (sideSpin=0) والمسار بلا سبين يأخذان C'.
- كل ضربات البيانات إما ≤0.025 (359 ضربة) أو ≥0.15 (162 ضربة)، فلا تأثير لمنطقة المزج على النتائج.

**الكرة المضروبة:** النسبة المرصودة لارتدادها الأول 0.6745، لكن فترة الثقة [0.536, 0.838] واسعة (42 ارتدادًا). الدليل ضعيف لكنه لا يتعارض.

## النتائج

### التطوير 0001–0038
مقارنة مزدوجة على الضربات نفسها، وفترات الثقة بإعادة سحب المباريات.

**C2 مقابل master، اتجاه المضروبة:**
- الكل: −0.54° [−0.87, −0.23].
- النصف الأول: −0.51.
- النصف الثاني: −0.58.
- خارج 0026–0036: −0.54 [−0.92, −0.18].
- الشحن <50%: +0.22 [−0.27, +0.64]، 6 ضربات أفضل و7 أسوأ.

**C3 مقابل C2، اتجاه المضروبة:**
- الكل (243 ضربة): −0.63° [−0.84, −0.43]. الوسيط 4.57→3.66، و`db` −0.53 px.
- النصف الأول −0.47 [−0.75, −0.22]، والثاني −0.88 [−1.22, −0.56].
- الشحن 50–80%: −0.59 (دال)، و≥80%: −0.70 (دال)، و<50%: −0.44 (غير دال، 14 ضربة).
- الجدران المتعددة: +0.05 [0.00, +0.10]. السبين الجانبي: بلا تغيير.
- الحالات الدقيقة: 1 من 56 ضربة كانت ≤2° صارت >5°.

**المجموع مقابل master** (`accuracy_eval`، بعد استبعاد 89 من 462 بالتدقيق):

| المقياس | master | بعد التعديل |
|---|---:|---:|
| وسيط `db` | 2.72 px | 1.65 px |
| ≤2 px | 42% | 55% |
| وسيط اتجاه المضروبة | 5.68° | 4.37° |
| P90 الاتجاه | 26.1° | 22.9° |
| أحكام الجيب الصحيحة | 280/373 | 289/374 |
| TP | 73 | 84 |
| FP | 38 | 41 |
| FN | 55 | 44 |

**لقطات المرجع القديمة** (9 تماسات، خارج 0001–0038): وسيط endpoint انخفض من 5.16 إلى 3.06 px. تحسنت 8، وساءت 1 (left-repeat: 5.16→6.76).

### الاختبار المستقل 0039
86 ضربة. التعديلات ثُبّتت قبل فتح النتائج. فترات الثقة هنا بإعادة سحب الضربات داخل مباراة واحدة.

**`accuracy_eval`، master مقابل بعد:**

| المقياس | master | بعد التعديل |
|---|---:|---:|
| وسيط `db` | 1.17 px | 0.89 px |
| P90 `db` | 6.0 px | 3.7 px |
| ≤2 px | 67% | 76% |
| وسيط اتجاه المضروبة | 5.87° | 4.04° |
| P90 الاتجاه | 17.9° | 14.6° |
| أحكام الجيب الصحيحة | 44/76 | 46/76 |
| FP | 9 | 6 |
| TP | 29 | 28 |
| FN | 23 | 24 |

**مقارنة مزدوجة على 50 ضربة:**
- الكل: −1.19° [−2.15, −0.37]، والوسيط 4.03→3.07، و`db` 1.00→0.68. تحسنت 11، وساءت 5، ولم تنتقل أي ضربة دقيقة.
- الشحن ≥80%: −3.39.
- الشحن 50–80%: −0.10 [−0.77, +0.51].
- الشحن <50%: بلا تغيير.

**ميل η على الارتداد الأول:** 0.0186 في master، و−0.0011 بعد. الوسيط 0.113→0.008° على 14 ارتدادًا، تحسنت منها 10 ولم يسؤ أي منها.

**الزمن:** 23 ms لـ521 تنبؤًا قبل التعديل وبعده. الزمن الحي غير مقاس.

**ما لم يُنفَّذ بعد:**
- تصحيح عمق الجدار بأرقامك التشخيصية.
- P4 الاحتمالي.
- قانون الجدران اللاحقة.

## الأسئلة (أجب باختصار، 600 كلمة كحد أقصى)
1. هل الاشتقاق C = s·e/(1−s·e) وتقييد C' بمنطقة التماسك صحيحان رياضيًا؟ هل في `final.patch` خطأ، مثل انقطاع عند حد المنطقتين، أو أثر على `withoutSpin`، أو `LiveLearning`، أو الكرة المضروبة؟
2. هل تكفي الأدلة لاعتماد C2 وC3 ورفعهما، وفق معايير القبول التي اقترحتها في القسم 6؟ أين لا تتحقق المعايير؟
3. ما الخطر الأهم الذي يجب أن أذكره لصاحب المشروع؟ وما الخطوة التالية الأعلى قيمة؟

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-14\astra\final.patch

```
diff --git a/PlatoVision/ReboundCalibration.cpp b/PlatoVision/ReboundCalibration.cpp
index 310954b..eecbc91 100644
--- a/PlatoVision/ReboundCalibration.cpp
+++ b/PlatoVision/ReboundCalibration.cpp
@@ -192,11 +192,16 @@ namespace ReboundCalibration
             // out in turn the medians moved by at most 0.9 px and the line
             // met the second rail 10.9 -> 8.2 px and the third 12.3 -> 9.3 px
             // from where the ball did (median). A faster ball turns deeper
-            // (about 3.6 px per 1000 px/s into the rail); not modelled yet.
-            const float left = x + 0.0467977f * w;
-            const float right = x + 0.9517806f * w;
-            const float top = y + 0.0182432f * h;
-            const float bottom = y + 0.9709897f * h;
+            // (about 3.6 px per 1000 px/s into the rail): contactDepth.
+            // Those tracks were of the logged motion center, 1.0 px left of
+            // and 3.25 px above the center of the ball's outline on moving
+            // frames at every speed; the line starts at the outline center
+            // (cueCenter), so the lines sit 1.0 px right and 3.25 px lower on
+            // the 697 x 1360 reference table.
+            const float left = x + 0.0482324f * w;
+            const float right = x + 0.9532153f * w;
+            const float top = y + 0.0206329f * h;
+            const float bottom = y + 0.9733794f * h;
             bounds.measured = {left, top, right - left, bottom - top};
         }
         return bounds;
@@ -862,10 +867,20 @@ namespace ReboundCalibration
         // The dial eases out of its center noise over this much travel, as in
         // applySideSpin.
         constexpr float CUE_SPIN_EASE = 0.055f;
+        // Where the rubbing stops the slide, a ball without side spin from the
+        // dial (and a struck ball) leaves with this coupling instead: 127
+        // center-spin first rails met within 25 degrees of the normal, owner
+        // strokes of قيم-0001..0038, kept 0.6768 of the slope (0.6761-0.6773,
+        // every charge and rail), against 0.6635 from the fit above, which
+        // was carried by the spin strokes. tan(out) = C / (1 + C) / e tan(in).
+        // Sliding rebounds and spin strokes keep the fit above.
+        constexpr float CUE_STICK_COUPLING_CENTERED = 1.798f;
 
         // The unit direction out of the rail; `speed` becomes the speed out
         // as a share of the speed in.
-        cv::Point2f rubAgainstCushion(cv::Point2f incoming, cv::Point2f normal, float& spin, float& speed)
+        // `stickCoupling`: the coupling where the rubbing stops the slide.
+        cv::Point2f rubAgainstCushion(cv::Point2f incoming, cv::Point2f normal, float& spin, float& speed,
+            float stickCoupling)
         {
             const cv::Point2f tangent(normal.y, -normal.x);
             const float along = incoming.dot(tangent);
@@ -874,22 +889,24 @@ namespace ReboundCalibration
             if (!(into > 0.0f))
                 return incoming;
             const float slide = along + spin;
-            const float stop = std::abs(slide) / (1.0f + CUE_SPIN_COUPLING);
-            const float rub = -std::copysign((std::min)(stop, CUE_FRICTION * into), slide);
+            const float limit = CUE_FRICTION * into;
+            const bool stops = std::abs(slide) / (1.0f + stickCoupling) < limit;
+            const float coupling = stops ? stickCoupling : CUE_SPIN_COUPLING;
+            const float rub = stops ? -slide / (1.0f + stickCoupling) : -std::copysign(limit, slide);
             const cv::Point2f out = tangent * (along + rub) + normal * (CUE_RESTITUTION * into);
             speed = static_cast<float>(cv::norm(out));
-            spin = (spin + CUE_SPIN_COUPLING * rub) / speed;
+            spin = (spin + coupling * rub) / speed;
             return out * (1.0f / speed);
         }
     }
 
     CueRebound cueRebound(cv::Point2f incoming, cv::Point2f normal, float sideSpin, ReboundState& state)
     {
+        const float dial = std::isfinite(sideSpin) ? std::clamp(sideSpin, -1.0f, 1.0f) : 0.0f;
+        const float weight = std::clamp(
+            (std::abs(dial) - SIDE_SPIN_CENTER_NOISE) / CUE_SPIN_EASE, 0.0f, 1.0f);
         if (!state.cueSpin)
         {
-            const float dial = std::isfinite(sideSpin) ? std::clamp(sideSpin, -1.0f, 1.0f) : 0.0f;
-            const float weight = std::clamp(
-                (std::abs(dial) - SIDE_SPIN_CENTER_NOISE) / CUE_SPIN_EASE, 0.0f, 1.0f);
             state.cueSpin = CUE_SPIN_PER_DIAL * dial * weight;
             state.cueSpinWithoutDial = 0.0f;
         }
@@ -898,9 +915,12 @@ namespace ReboundCalibration
             return { incoming, incoming };
         const cv::Point2f in = incoming * (1.0f / length);
         float spin = *state.cueSpin, speed = 1.0f, speedWithoutSpin = 1.0f;
-        const cv::Point2f direction = rubAgainstCushion(in, normal, spin, speed);
+        const float stickCoupling = CUE_STICK_COUPLING_CENTERED +
+            (CUE_SPIN_COUPLING - CUE_STICK_COUPLING_CENTERED) * weight;
+        const cv::Point2f direction = rubAgainstCushion(in, normal, spin, speed, stickCoupling);
         state.cueSpin = spin;
-        const cv::Point2f withoutSpin = rubAgainstCushion(in, normal, state.cueSpinWithoutDial, speedWithoutSpin);
+        const cv::Point2f withoutSpin = rubAgainstCushion(in, normal, state.cueSpinWithoutDial, speedWithoutSpin,
+            CUE_STICK_COUPLING_CENTERED);
         return { direction, withoutSpin, speed };
     }
 
diff --git a/PlatoVision/TrajectoryPrecision.cpp b/PlatoVision/TrajectoryPrecision.cpp
index 358e598..5fc76a0 100644
--- a/PlatoVision/TrajectoryPrecision.cpp
+++ b/PlatoVision/TrajectoryPrecision.cpp
@@ -296,6 +296,14 @@ cv::Point2f TrajectoryPrecision::cueCenter(const cv::Mat& frame, cv::Point2f bri
     return brightness + cv::Point2f(0.048f, 0.156f) * radius;
 }
 
+cv::Point2f TrajectoryPrecision::trackedCueCenter(const cv::Mat& frame, DetectedBall tracked, float radius)
+{
+    tracked.radius = radius;
+    cv::Point2f motion;
+    refineCueCenter(frame, tracked, &motion);
+    return cueCenter(frame, motion, radius);
+}
+
 TrajectoryPrecision::VisibleCuePath TrajectoryPrecision::visibleCuePath(
     std::span<const TrajectorySegment> path,
     const TableModel& table)
diff --git a/PlatoVision/TrajectoryPrecision.h b/PlatoVision/TrajectoryPrecision.h
index 50f3302..5451ddd 100644
--- a/PlatoVision/TrajectoryPrecision.h
+++ b/PlatoVision/TrajectoryPrecision.h
@@ -26,6 +26,11 @@ namespace TrajectoryPrecision
     // gap between the two.
     cv::Point2f cueCenter(const cv::Mat& frame, cv::Point2f brightness, float radius);
 
+    // Where a cue ball that BallDetector::trackCue followed on a moving frame
+    // is: its motion center refined from the tracked disk, then the center of
+    // its outline (cueCenter). `radius` is the drawn ball radius.
+    cv::Point2f trackedCueCenter(const cv::Mat& frame, DetectedBall tracked, float radius);
+
     VisibleCuePath visibleCuePath(
         std::span<const TrajectorySegment> path,
         const TableModel& table);
diff --git a/tools/tests/track_export.cpp b/tools/tests/track_export.cpp
index f4d92db..3dc3496 100644
--- a/tools/tests/track_export.cpp
+++ b/tools/tests/track_export.cpp
@@ -23,6 +23,7 @@
 #include "ReboundCalibration.h"
 #include "SpinIndicator.h"
 #include "TrajectoryPipeline.h"
+#include "TrajectoryPrecision.h"
 #include "VideoReplay.h"
 
 #include <opencv2/imgcodecs.hpp>
@@ -252,7 +253,7 @@ int main(int argc, char** argv)
                     if (whiteShare(frame, white->center, radius) >= 0.8f && cv::norm(white->center - *restCue) > 0.5 * radius)
                     {
                         cueMoved = true;
-                        cueNow = white->center;
+                        cueNow = TrajectoryPrecision::trackedCueCenter(frame, *white, radius);
                     }
             }
             if (!cueMoved)
@@ -439,7 +440,12 @@ int main(int argc, char** argv)
                     DetectedBall from{center, radius, 1.0f, true};
                     if (const auto white = detector.trackCue(frame, table, from, gate))
                         if (!isClaimed(white->center) && whiteShare(frame, white->center, radius) >= cueWhiteShare)
-                            found.push_back({ti, white->center, false, float(cv::norm(white->center - center))});
+                        {
+                            // The rest position is the outline center (the
+                            // pipeline's measured cue); so is every sample.
+                            const auto at = TrajectoryPrecision::trackedCueCenter(frame, *white, radius);
+                            found.push_back({ti, at, false, float(cv::norm(at - center))});
+                        }
                     continue;
                 }
                 std::optional<Found> best;
diff --git a/tests/PhysicsTests.cpp b/tests/PhysicsTests.cpp
index c12c916..d61b208 100644
--- a/tests/PhysicsTests.cpp
+++ b/tests/PhysicsTests.cpp
@@ -879,8 +879,12 @@ namespace
 TEST(cue_rebound_without_spin_keeps_the_measured_first_rail_share)
 {
     // A center-spin first rebound keeps the share of the slope the tracker
-    // measured: 0.887 at 50.5 and 0.890 at 51.2 degrees (قيم-0035), about
-    // 0.68 while the ball still grips the cushion (20 degrees).
+    // measured: 0.887 at 50.5 and 0.890 at 51.2 degrees (قيم-0035). While
+    // the ball still grips the cushion it keeps 0.6768 (0.6761-0.6773 with
+    // whole matches resampled): 127 center-spin first rails met within 25
+    // degrees of the normal, owner strokes of قيم-0001..0038, against the
+    // rail's own normal; 0.6766-0.6774 at every charge, on every rail and in
+    // both halves of the matches. The friction fitted with side spin drew 0.6635.
     const cv::Point2f right(-1, 0);
     const auto share = [&](double degrees)
     {
@@ -890,7 +894,8 @@ TEST(cue_rebound_without_spin_keeps_the_measured_first_rail_share)
     };
     CHECK_NEAR(share(50.5), 0.887, 0.005);
     CHECK_NEAR(share(51.2), 0.890, 0.005);
-    CHECK_NEAR(share(20.0), 0.68, 0.02);
+    CHECK_NEAR(share(10.0), 0.6768, 0.001);
+    CHECK_NEAR(share(20.0), 0.6768, 0.001);
     // Straight into a rail, straight back.
     CHECK_NEAR(cueRebounds({ { right, arriving(right, 0.0) } }, 0.0f)[0], 0.0, 1e-4);
 }
@@ -1163,17 +1168,20 @@ TEST(the_line_turns_where_a_ball_of_its_speed_turns)
     CHECK_NEAR(contact.y, near.y + glancing.y * (line + soft - near.x) / into, 0.05);
 }
 
-TEST(rail_lines_sit_where_the_cue_ball_turned)
+TEST(rail_lines_sit_where_the_center_of_the_cue_balls_outline_turned)
 {
     // The meeting points of the tracked lines into and out of 282 owner
-    // contacts on rails 1-3 (قيم-0026 to قيم-0036, every charge): the ball's
-    // center turned 5.5, 3.6 and 4.9 px inside the left, top and bottom lines
-    // drawn before and 0.8 px inside the right one.
+    // contacts on rails 1-3 (قيم-0026 to قيم-0036, every charge) put the
+    // lines at 222.67, 854.34, 662.81 and 1958.57. Those tracks were of the
+    // logged motion center, which sat 1.0 px left of and 3.25 px above the
+    // center of the ball's outline on 1600+ moving frames at every speed. The
+    // line and the motion now start at the outline center (cf5f940), so the
+    // lines are in that frame too.
     const auto lines = ReboundCalibration::contactBounds(cv::Rect(190, 638, 698, 1360)).measured;
-    CHECK_NEAR(lines.x, 222.67, 0.3);
-    CHECK_NEAR(lines.x + lines.width, 854.34, 0.3);
-    CHECK_NEAR(lines.y, 662.81, 0.3);
-    CHECK_NEAR(lines.y + lines.height, 1958.57, 0.3);
+    CHECK_NEAR(lines.x, 223.67, 0.3);
+    CHECK_NEAR(lines.x + lines.width, 855.34, 0.3);
+    CHECK_NEAR(lines.y, 666.06, 0.3);
+    CHECK_NEAR(lines.y + lines.height, 1961.82, 0.3);
 }
 
 TEST(engine_draws_the_cue_ball_off_a_rail_with_the_cue_rebound)
diff --git a/tests/VisionTests.cpp b/tests/VisionTests.cpp
index 00f994f..f958d64 100644
--- a/tests/VisionTests.cpp
+++ b/tests/VisionTests.cpp
@@ -175,6 +175,20 @@ TEST(the_line_and_the_motion_start_at_the_center_of_the_games_shaded_cue_ball)
         CHECK(cv::norm(*stats.measuredCue - cue) < 0.4);
 }
 
+TEST(a_tracked_moving_cue_ball_is_placed_at_the_center_of_its_outline)
+{
+    // BallDetector::trackCue follows the white disk; on 693 recorded moving
+    // frames its center sat 0.74 px left of and 2.04 px above the circle
+    // through the ball's outline. Tools that export the moving ball must
+    // report the center the line and the motion log use.
+    const cv::Point2f cue(520.4f, 1300.7f);
+    auto scene = renderScene(cue, 23.0f, {300, 800});
+    drawGameCueBall(scene.frame, cue, scene.radius);
+    const DetectedBall tracked{cue + cv::Point2f(-0.74f, -2.04f), scene.radius, 1.0f, true};
+    const auto center = TrajectoryPrecision::trackedCueCenter(scene.frame, tracked, scene.radius);
+    CHECK(cv::norm(center - cue) < 0.4);
+}
+
 TEST(aim_detector_recovers_the_guide_direction)
 {
     for (const float degrees : {-63.0f, -31.5f, -7.25f, 0.0f, 12.4f, 37.9f, 71.0f, 151.0f, 205.3f})
```

