[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# المراجعة النهائية: تماس البيضاء المباشرة مقابل التماس بعد جدار

هذه مراجعة نهائية لنفس المهمة في خيطك السابق. لا تقرأ ملفات المستودع إلا عند الضرورة القصوى. المرفقات تكفي:
- `kA.diff`: التعديل كاملًا، الكود والاختبارات.
- `results_dev_fresh.txt`: جداول القياس.

## ما اعتمده Claude (غير مرفوع بعد)
المنافس الذي جمّدته أنت: «2.3 px للمباشرة و15 ms للبقية».
- **إذا وصلت البيضاء إلى الكرة مباشرة من الضربة:** خط المراكز الذي يحدد اتجاه المضروبة يؤخذ على بعد ثابت بعد اللمس، قدره 2.3/40.8 من مسافة التماس، مهما كانت السرعة.
- **بعد جدار:** بلا تغيير، أي speed × 0.0075 s، بحد أقصى نصف التداخل.
- **سرعة الوصول** (60 تكرار bisection) صارت تُحسب فقط عند التماس بعد جدار.

## لماذا رُفض المتعلّم الحي الذي أوصيت به
نفذه Claude بـ TDD: خليتان (مباشر وبعد جدار)، والمسبق 7.5 ms بوزن k=4، ونافذة 24. القياس جاء من مسار المضروبة المرصود حيًا.
- **المحاكاة على الاتجاه المقيس عند الوصول:** fresh 3.14 → 1.46–1.63.
- **المسار الكامل فريمًا بفريم**، كل ضربة بحالة المتعلم قبلها، بالمحرك الحقيقي:
  - dev: 27 أحسن و42 أسوأ، وخسر 6 من 50 ضربة دقيقة (أقل من 1°)؛
  - 0041 بشحن أقل من 0.5: من 0.81 إلى 1.30.
- **السبب:** بيانات الإزاحة بالبكسل حسب السرعة (cut بين 15 و75):

| الفئة | Theil-Sen |
|---|---|
| dev بعد جدار (n=148) | 2.38 px + 5.73 ms·v |
| 0041 مباشر (n=26) | 2.23 px + 0.55 ms·v |
| 0040 بعد جدار (n=5) | 2.04 px + 7.7 ms·v |

  المباشر شبه ثابت بالبكسل، فالتأخير الزمني لا يمثله.
- **ما رُفض أيضًا:**
  - kB، أي الفرع بعد الجدار = 2.38 + 5.73 ms·v: 74 أحسن و62 أسوأ، وخسر 15 من 50 دقيقة.
  - عمق المضروبة فوق kA: الهندسة تحسنت، dev 57 أحسن و26 أسوأ عند حد 1 px. لكنه خسر 4 من 18 مقطعًا دقيقًا، وانخفضت أحكام الجيوب من 79.4% إلى 79.1%.

## النتائج: فريمًا بفريم، بالمحرك الحقيقي
التفاصيل في `results_dev_fresh.txt`.
- **dev:** 5 أحسن و0 أسوأ، والدقيقة 49/50. الضربة 0014@876.70 تغيرت من 0.87 إلى 1.16.
- **0041:**
  - الوسيط 4.62 → 1.14، وP90 15.28 → 4.88؛
  - 22 أحسن و3 أسوأ.
  - **الأسوأ:**
    - 609.50 (شحن 0.40، سحب −0.60): 0.39 → 1.76، وما زال مرسومًا إلى الجيب الذي دخلته؛
    - 1175.25: على 4 نقاط فقط؛
    - 162.49 (شحن 0.32): 3.0 → 4.2.
- **أحكام الجيوب في 0041:** 48.8% → 69.8%، 11 انقلبت إلى صحيحة و2 إلى خاطئة.
- **المستشار في 40–41:** داخل المجال المقترح 20/24 → 28/33.
- **dev:** بلا تغير صافٍ.
- **0040:** بلا تغيير، لأن تماسّاتها كلها بعد جدار.

## اختبار 0039 (مرة واحدة)
84 ضربة لصاحب المشروع، منها 61 مباشرة، و68 بمقطع أول مرصود للمضروبة. لم يُضبط عليها أي رقم.

| الشحن | n | قبل | بعد | أحسن / أسوأ |
|---|---|---|---|---|
| الكل | 68 | 5.39 | 3.49 | 31 / 11 |
| أقل من 0.5 | 15 | 3.99 | 3.87 | 4 / 6 |
| 0.5–0.8 | 26 | 5.32 | 3.48 | 12 / 3 |
| 0.8 فأكثر | 27 | 8.14 | 2.35 | 15 / 2 |

- **P90:** 14.50 → 10.29.
- **أحكام الجيوب:** 48.7% → 57.7%، 12 صحّت و5 أخطأت.
- **المستشار:** داخل المجال 11/14 → 20/24.

**الضربات الأقل من 1°:**

| المجموعة | قبل | بعد | خسرت / كسبت |
|---|---|---|---|
| 0039 | 8 | 14 | 3 / 9 |
| 0041 | 8 | 17 | 2 / 11 |
| dev | 50 | 51 | 1 / 2 |

لم ينقص عددها في أي مباراة ولا أي فئة شحن.

**الأسوأ في 0039** (8 من 11 بشحن أقل من 0.55):
- **@2982.13** (شحن 0.98، تماس مباشر، 86 نقطة مرصودة): 0.53 → 21.55.
  - الحساب من الهندسة: البعد العمودي للمضروبة عن خط البيضاء 35.8 px، ونصف وتر التداخل 19.55 px.
  - القطع عند اللمس 61.4°. بإزاحة 2.3 px يصير 64.3° (الجديد). بالقانون القديم 85.2°، وهذا يعادل إزاحة حوالي 16.5 px، أي v ≈ 2.2 px/ms × 7.5 ms. الحقيقي طابق القديم في حدود 0.53°.
  - إذن هذا التماس المباشر السريع أخذ إزاحة تكبر مع السرعة.
  - الحساسية هنا حوالي 1.3–1.6° لكل بكسل.
- **@2072.57** (شحن 0.54، تماس مباشر، قطع لمس 51.5°): 1.92 → 8.30.

**التقسيم حسب نوع التماس وزاوية القطع عند اللمس** (الوسيط، والأحسن والأسوأ بأكثر من 0.5°):

| المجموعة | النوع | القطع | n | قبل | بعد | أحسن / أسوأ | أقل من 1° |
|---|---|---|---|---|---|---|---|
| 0039 | مباشر | 0–15 | 22 | 4.78 | 3.76 | 11 / 7 | 2 → 4 |
| 0039 | مباشر | 15–45 | 17 | 5.80 | 2.20 | 13 / 3 | 1 → 5 |
| 0039 | مباشر | 45–75 | 8 | 9.45 | 5.32 | 7 / 1 | 1 → 1 |
| 0039 | بعد جدار | الكل | 21 | — | — | 0 / 0 | لم يتغير |
| 0041 | مباشر | 0–15 / 15–45 / 45–75 | 13 / 15 / 5 | 1.62 / 4.62 / 10.80 | 0.62 / 0.43 / 2.59 | 6/1، 11/2، 5/0 | |

لا توجد في أي مجموعة ضربات مباشرة بقطع لمس فوق 75°.

**الخلاصة:** الإزاحة الثابتة صحيحة لأغلب التماسّات المباشرة، لكنها ليست قانونًا لكل ضربة.

## الزمن
- **المحرك مع المستشار** (680 ضربة): 0.405 → 0.394 ث.
- **pipeline_benchmark** (0041 من 1860 ث، 600 فريم، تشغيلان متناوبان لكل بناء، والجهاز مشغول بالإعادات):
  - مرحلة التوقع: المتوسط 0.624 → 0.576 ms، وP99 1.651 → 1.573؛
  - الفريم كله: المتوسط 26.3 → 24.9، وP99 46.9 → 42.9؛
  - الـ digest تغيّر (38664a41 → cf9e837d)، وهذا متوقع.

## المطلوب منك
1. أخطاء منطقية أو هندسية في الـ diff أو في الاختبارات.
2. هل يصح الاعتماد مع خسارة 0041@609.50 الدقيقة؟ القاعدة: لا ضرر على الحالات الدقيقة.
3. ما لم يُتحقق منه ويجب ذكره لصاحب المشروع.
4. أي خطر في حالات لم تُقس:
   - سبين جانبي مع تماس مباشر؛
   - قطع سميك أقل من 15°؛
   - كرة ملاصقة؛
   - غياب قراءة الشحن.

أجب باختصار: حكم واحد (اعتماد أو رفض أو اعتماد بشرط)، ثم النقاط مرقّمة.

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-final\kA.diff

```
diff --git a/PlatoVision/PhysicsEngine.cpp b/PlatoVision/PhysicsEngine.cpp
index f05ad9d..0c8487a 100644
--- a/PlatoVision/PhysicsEngine.cpp
+++ b/PlatoVision/PhysicsEngine.cpp
@@ -141,21 +141,35 @@ namespace
     // recordings, each recording held out in turn (0.013-0.015 s in every
     // fold): mean error of the struck ball's direction 5.28 -> 3.18 deg,
     // median 4.06 -> 2.68 (tools/tests/ball_contact_notice.py,
-    // tools/LivePhysicsCalibration.md, December 4, 2026).
+    // tools/LivePhysicsCalibration.md, December 4, 2026). Almost all of
+    // those contacts came off a rail first; this holds for those only.
     constexpr float noticeDelay = 0.015f;               // seconds
     // Without a charge reading the cue ball is taken to arrive at the median
     // speed of those contacts (held out 3.96 / 3.07 deg).
     constexpr float typicalArrivalSpeed = 0.70f;        // table heights per second
-
+    // A cue ball that reaches the ball straight from the stroke, with no
+    // rail first, is turned a fixed distance past the touch at any speed
+    // (the line of centers that far along the cue's path): 2.3 px where
+    // touching balls are 40.8 px apart. Fitted on MatchLogs 0001-0038,
+    // where only 0014 has straight contacts that can be read (0008's are
+    // near-full hits), so the number is loosely pinned. Held out on 0041,
+    // 35 straight strokes with a tracked struck ball, the struck ball's
+    // first leg went from 4.62 to 1.14 deg (median; 22 better, 3 worse);
+    // in 0001-0038 5 better, none worse. Rail contacts are unchanged
+    // (December 15, 2026; docs/collab/meetings/2026-12-15-rails-contact.md).
+    constexpr float straightNoticeShift = 2.3f / 40.8f; // of the contact distance
+
+    // `shift`: how far past the touch, along the cue's path, the line of
+    // centers that sets the struck ball's direction is taken (at most half
+    // the overlap).
     cv::Point2f noticedContactNormal(
-        const PhysicsCollision& touch, cv::Point2f direction, float distance, float speed)
+        const PhysicsCollision& touch, cv::Point2f direction, float distance, float shift)
     {
         const cv::Point2f center = touch.position - touch.normal * distance;
         const float overlap = -2.0f * distance * touch.normal.dot(direction);
-        if (!(overlap > 0.0f) || !(speed > 0.0f))
+        if (!(overlap > 0.0f) || !(shift > 0.0f))
             return touch.normal;
-        const float run = (std::min)(speed * noticeDelay, overlap);
-        const auto normal = normalize(touch.position + direction * (0.5f * run) - center);
+        const auto normal = normalize(touch.position + direction * (std::min)(shift, 0.5f * overlap) - center);
         return normal == cv::Point2f{} ? touch.normal : normal;
     }
 
@@ -611,11 +625,12 @@ PhysicsResult PhysicsEngine::predict(
         result.ghostBallValid = true;
 
         // cueTravel now holds the distance the cue ball had left at the touch.
-        const float arrivalSpeed = cueTravel
-            ? ReboundCalibration::arrivalSpeed(*cueTravel, powerReferenceBounds)
-            : typicalArrivalSpeed * ReboundCalibration::tableHeight(powerReferenceBounds);
-        const cv::Point2f objectDirection = -noticedContactNormal(collision, incomingDirection,
-            contactDistance(table, cueBall.radius, target.radius), arrivalSpeed);
+        const float distance = contactDistance(table, cueBall.radius, target.radius);
+        const float shift = cueCushionContacts == 0 ? straightNoticeShift * distance
+            : 0.5f * noticeDelay * (cueTravel
+                ? ReboundCalibration::arrivalSpeed(*cueTravel, powerReferenceBounds)
+                : typicalArrivalSpeed * ReboundCalibration::tableHeight(powerReferenceBounds));
+        const cv::Point2f objectDirection = -noticedContactNormal(collision, incomingDirection, distance, shift);
 
         float transfer = incomingDirection.dot(
             objectDirection
diff --git a/tests/PhysicsTests.cpp b/tests/PhysicsTests.cpp
index 65041a7..417463b 100644
--- a/tests/PhysicsTests.cpp
+++ b/tests/PhysicsTests.cpp
@@ -76,12 +76,23 @@ namespace
     // the cue center has run speed x 0.015 s into the overlap (at most
     // through it), and the line of centers halfway along that run is the
     // struck ball's direction.
-    double cutAfterNotice(float offset, float speed)
+    double cutAfterShift(float offset, float shift)
     {
         const float diameter = 2.0f * radius;
         const float half = std::sqrt(diameter * diameter - offset * offset);
-        const float run = (std::min)(speed * 0.015f, 2.0f * half);
-        return std::atan2(offset, half - 0.5f * run) * 180.0 / CV_PI;
+        return std::atan2(offset, half - (std::min)(shift, half)) * 180.0 / CV_PI;
+    }
+
+    double cutAfterNotice(float offset, float speed)
+    {
+        return cutAfterShift(offset, 0.5f * speed * 0.015f);
+    }
+
+    // Straight from the stroke the game turns the balls a fixed distance past
+    // the touch at any speed: 2.3 px where touching balls are 40.8 px apart.
+    double cutStraightFromTheStroke(float offset)
+    {
+        return cutAfterShift(offset, 2.3f / 40.8f * 2.0f * radius);
     }
 }
 
@@ -282,11 +293,9 @@ TEST(cut_shot_sends_cue_and_object_ball_at_right_angles)
     const auto objectDirection = unit(result.objectPath[0]);
     const auto cueDirection = unit(result.cuePath[1]);
     CHECK_NEAR(objectDirection.dot(cueDirection), 0.0, 1e-4);
-    // The balls touch in a 30-degree cut. With no charge reading the cue ball
-    // is taken to arrive at the typical speed, and the object ball leaves a
-    // little wider (see struck_ball_leaves_from_where_the_game_notices_the_touch).
-    const float typicalSpeed = 0.70f * ReboundCalibration::tableHeight(table.powerReferenceBounds);
-    CHECK_NEAR(std::asin(objectDirection.x) * 180.0 / CV_PI, cutAfterNotice(radius, typicalSpeed), 0.01);
+    // The balls touch in a 30-degree cut, and the object ball leaves a little
+    // wider (see struck_ball_straight_from_the_stroke_leaves_a_fixed_shift_past_the_touch).
+    CHECK_NEAR(std::asin(objectDirection.x) * 180.0 / CV_PI, cutStraightFromTheStroke(radius), 0.01);
     CHECK(std::asin(objectDirection.x) * 180.0 / CV_PI > 31.0);
 }
 
@@ -314,41 +323,63 @@ TEST(ball_contact_happens_one_drawn_diameter_apart)
     CHECK(missed.firstCollision.type != CollisionType::Ball);
 }
 
-TEST(struck_ball_leaves_from_where_the_game_notices_the_touch)
+TEST(struck_ball_straight_from_the_stroke_leaves_a_fixed_shift_past_the_touch)
 {
-    // Tracked first contacts left wider than the touching geometry, the more
-    // so the faster the cue ball arrived. The cue center runs on into the
-    // overlap before the game turns the balls; the line of centers halfway
-    // through that run (speed x 0.015 s, at most the whole overlap) sets
-    // the struck ball's direction.
+    // Straight from the stroke, tracked first contacts left a little wider
+    // than the touching geometry, by the same 2-4 px past the touch at every
+    // speed. The overlay still draws the cue ball where the two balls touch.
     const auto table = referenceTable();
     const auto start = tableCenter(table);
     const auto target = start + cv::Point2f(radius, 300);
-    const auto bounds = table.powerReferenceBounds;
-    const float toContact = 300.0f - std::sqrt(3.0f) * radius;
-    double previous = 30.0;
-    for (const float power : {0.5f, 1.0f})
+    for (const auto power : {std::optional<float>(0.5f), std::optional<float>(1.0f), std::optional<float>()})
     {
         const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)},
             aimAlong(start, {0, 1}), power, PredictionScope::CueAndObject);
         CHECK(result.ghostBallValid);
-        // The overlay still draws the cue ball where the two balls touch.
         CHECK_NEAR(cv::norm(result.ghostBall - target), 2.0f * radius, 0.01);
-        const float speed = ReboundCalibration::arrivalSpeed(
-            *ReboundCalibration::shotTravelDistance(bounds, power) - toContact, bounds);
-        const double cut = std::asin(unit(result.objectPath[0]).x) * 180.0 / CV_PI;
-        CHECK_NEAR(cut, cutAfterNotice(radius, speed), 0.01);
-        CHECK(cut > previous + 0.5);
-        previous = cut;
+        CHECK_NEAR(std::asin(unit(result.objectPath[0]).x) * 180.0 / CV_PI, cutStraightFromTheStroke(radius), 0.01);
         // The cue ball still leaves at right angles to the struck ball.
         CHECK_NEAR(unit(result.objectPath[0]).dot(unit(result.cuePath[1])), 0.0, 1e-4);
     }
-    // Straight on, running on changes nothing.
+    // Straight on, the shift changes nothing.
     const auto straight = PhysicsEngine{}.predict(table, {ball(start, true), ball(start + cv::Point2f(0, 300))},
         aimAlong(start, {0, 1}), 1.0f, PredictionScope::CueAndObject);
     CHECK_NEAR(unit(straight.objectPath[0]).x, 0.0, 1e-5);
 }
 
+TEST(struck_ball_after_a_rail_leaves_from_where_the_game_notices_the_touch)
+{
+    // Off a rail, tracked first contacts left the wider the faster the cue
+    // ball arrived: the cue center runs on into the overlap before the game
+    // turns the balls, and the line of centers halfway through that run
+    // (speed x 0.015 s, at most the whole overlap) sets the struck ball's
+    // direction. The cue ball comes off the bottom rail into a ball 300 px
+    // up the rebound, one radius off its line.
+    const auto table = referenceTable();
+    const auto start = tableCenter(table) + cv::Point2f(0, 200);
+    const cv::Point2f down = cv::Point2f(0.15f, 1.0f) * (1.0f / std::sqrt(1.0f + 0.15f * 0.15f));
+    const auto plain = PhysicsEngine{}.predict(table, {ball(start, true)}, aimAlong(start, down),
+        std::nullopt, PredictionScope::CueBall);
+    CHECK(plain.cuePath.size() >= 2);
+    const cv::Point2f bounce = plain.cuePath[0].end, away = unit(plain.cuePath[1]);
+    const cv::Point2f target = bounce + away * 300.0f + cv::Point2f(-away.y, away.x) * radius;
+    double previous = 0.0;
+    for (const float power : {0.6f, 1.0f})
+    {
+        const auto result = PhysicsEngine{}.predict(table, {ball(start, true), ball(target)}, aimAlong(start, down),
+            power, PredictionScope::CueAndObject);
+        CHECK(result.cuePath.size() >= 2 && result.cuePath[0].endType == CollisionType::Cushion);
+        CHECK(!result.objectPath.empty());
+        if (result.objectPath.empty() || result.cuePath.size() < 2) continue;
+        const cv::Point2f in = unit(result.cuePath[1]);
+        const double cut = std::acos((std::min)(1.0f, in.dot(unit(result.objectPath[0])))) * 180.0 / CV_PI;
+        // Wider than the fixed shift straight from the stroke, and the wider the faster.
+        CHECK(cut > cutStraightFromTheStroke(radius) + 0.5);
+        CHECK(cut > previous + 0.5);
+        previous = cut;
+    }
+}
+
 TEST(arrival_speed_inverts_the_cloth_slowing)
 {
     const auto bounds = referenceTable().powerReferenceBounds;
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-final\results_dev_fresh.txt

```
struck ball first leg |angle| deg, now -> repoA  (better/worse: by more than 0.5 deg)
  dev   all      n=279  median  3.80 ->  3.70  P90 32.85 -> 32.85  better   5 worse   0  accurate(<1deg) kept 49/50
  dev   <0.5     n= 19  median  3.19 ->  3.19  P90 41.04 -> 41.04  better   1 worse   0  accurate(<1deg) kept 6/6
  dev   0.5-0.8  n=136  median  3.51 ->  3.51  P90 27.90 -> 27.90  better   2 worse   0  accurate(<1deg) kept 15/16
  dev   >=0.8    n=124  median  4.71 ->  4.49  P90 30.99 -> 30.99  better   2 worse   0  accurate(<1deg) kept 28/28
  0040  all      n= 15  median  6.66 ->  6.66  P90 16.52 -> 16.52  better   0 worse   0  accurate(<1deg) kept 3/3
  0040  0.5-0.8  n=  5  median  6.66 ->  6.66  P90 11.22 -> 11.22  better   0 worse   0  accurate(<1deg) kept 0/0
  0040  >=0.8    n= 10  median  6.23 ->  6.23  P90 16.52 -> 16.52  better   0 worse   0  accurate(<1deg) kept 3/3
  0041  all      n= 35  median  4.62 ->  1.14  P90 15.28 ->  4.88  better  22 worse   3  accurate(<1deg) kept 6/8
  0041  <0.5     n= 11  median  0.81 ->  0.94  P90  7.16 ->  4.20  better   3 worse   2  accurate(<1deg) kept 5/6
  0041  0.5-0.8  n= 13  median  4.07 ->  1.75  P90  6.61 ->  3.78  better   9 worse   1  accurate(<1deg) kept 1/2
  0041  >=0.8    n= 11  median 13.83 ->  1.14  P90 18.62 ->  6.20  better  10 worse   0  accurate(<1deg) kept 0/0
pocket verdict flips (right->wrong / wrong->right) by charge
  dev   <0.5: -0/+0 of 19   0.5-0.8: -0/+0 of 152   >=0.8: -1/+1 of 200
  0040  <0.5: -0/+0 of 0   0.5-0.8: -0/+0 of 6   >=0.8: -0/+0 of 13
  0041  <0.5: -0/+0 of 12   0.5-0.8: -0/+4 of 15   >=0.8: -2/+7 of 16
  0042  <0.5: -0/+0 of 0   0.5-0.8: -0/+0 of 0   >=0.8: -0/+0 of 0

dev 0001-0038 (371 strokes)
   now        right verdict  79.0%  drawn in 128 (went in  88)  drawn out but went in  38  of 126 pots
   repoA      right verdict  79.0%  drawn in 130 (went in  89)  drawn out but went in  37  of 126 pots
0040 (19 strokes)
   now        right verdict  57.9%  drawn in   9 (went in   5)  drawn out but went in   4  of 9 pots
   repoA      right verdict  57.9%  drawn in   9 (went in   5)  drawn out but went in   4  of 9 pots
0041 (43 strokes)
   now        right verdict  48.8%  drawn in  18 (went in  17)  drawn out but went in  21  of 38 pots
   repoA      right verdict  69.8%  drawn in  29 (went in  27)  drawn out but went in  11  of 38 pots

## advisor + pots before (now) / after (repoA), matches 40-41
matches 40-41: 62 strokes with a known struck-ball result
  drawn into a pocket -> went into that pocket: 22/27 (81%)
     green (confident): 14/17 (82%)  amber: 8/10 (80%)
  drawn out -> a ball went in anyway: 25/35 (71%)
  advisor: charge inside the advised range -> into the advised pocket: 20/24 (83%) | outside: 13/16 (81%)
   drawn in, no spin: 15/18 (83%)
   drawn in, spin: 7/9 (78%)
matches 40-41: 62 strokes with a known struck-ball result
  drawn into a pocket -> went into that pocket: 32/38 (84%)
     green (confident): 17/20 (85%)  amber: 15/18 (83%)
  drawn out -> a ball went in anyway: 15/24 (62%)
  advisor: charge inside the advised range -> into the advised pocket: 28/33 (85%) | outside: 7/9 (78%)
   drawn in, no spin: 21/24 (88%)
   drawn in, spin: 11/14 (79%)
## matches 1-38
matches 1-38: 407 strokes with a known struck-ball result
  drawn into a pocket -> went into that pocket: 88/128 (69%)
     green (confident): 68/87 (78%)  amber: 20/41 (49%)
  drawn out -> a ball went in anyway: 41/279 (15%)
  advisor: charge inside the advised range -> into the advised pocket: 76/107 (71%) | outside: 28/71 (39%)
   drawn in, no spin: 79/107 (74%)
   drawn in, spin: 9/21 (43%)
matches 1-38: 407 strokes with a known struck-ball result
  drawn into a pocket -> went into that pocket: 89/130 (68%)
     green (confident): 69/88 (78%)  amber: 20/42 (48%)
  drawn out -> a ball went in anyway: 40/277 (14%)
  advisor: charge inside the advised range -> into the advised pocket: 77/108 (71%) | outside: 28/66 (42%)
   drawn in, no spin: 80/108 (74%)
   drawn in, spin: 9/22 (41%)

## rejected: per-kind time learner (sequential, phase 0.125) vs now
struck ball first leg |angle| deg, now -> learn0.125  (better/worse: by more than 0.5 deg)
  dev   all      n=278  median  3.75 ->  3.85  P90 32.85 -> 34.50  better  27 worse  42  accurate(<1deg) kept 44/50
  dev   <0.5     n= 19  median  3.19 ->  3.25  P90 41.04 -> 40.74  better   1 worse   2  accurate(<1deg) kept 6/6
  dev   0.5-0.8  n=136  median  3.51 ->  3.57  P90 27.90 -> 32.67  better  11 worse  17  accurate(<1deg) kept 13/16
  dev   >=0.8    n=123  median  4.61 ->  4.82  P90 30.99 -> 28.97  better  15 worse  23  accurate(<1deg) kept 25/28
  0040  all      n= 15  median  6.66 ->  6.66  P90 16.52 -> 13.10  better   2 worse   2  accurate(<1deg) kept 3/3
  0040  0.5-0.8  n=  5  median  6.66 ->  6.66  P90 11.22 -> 10.77  better   0 worse   1  accurate(<1deg) kept 0/0
  0040  >=0.8    n= 10  median  6.23 ->  6.05  P90 16.52 -> 13.10  better   2 worse   1  accurate(<1deg) kept 3/3
  0041  all      n= 35  median  4.62 ->  3.00  P90 15.28 ->  6.08  better  22 worse   3  accurate(<1deg) kept 5/8
  0041  <0.5     n= 11  median  0.81 ->  1.30  P90  7.16 ->  3.19  better   3 worse   2  accurate(<1deg) kept 4/6
  0041  0.5-0.8  n= 13  median  4.07 ->  2.74  P90  6.61 ->  3.72  better   9 worse   1  accurate(<1deg) kept 1/2
  0041  >=0.8    n= 11  median 13.83 ->  3.61  P90 18.62 -> 11.18  better  10 worse   0  accurate(<1deg) kept 0/0
pocket verdict flips (right->wrong / wrong->right) by charge
  dev   <0.5: -0/+0 of 19   0.5-0.8: -2/+1 of 152   >=0.8: -3/+4 of 200
  0040  <0.5: -0/+0 of 0   0.5-0.8: -0/+0 of 6   >=0.8: -0/+1 of 13
  0041  <0.5: -0/+0 of 12   0.5-0.8: -0/+3 of 15   >=0.8: -1/+3 of 16
  0042  <0.5: -0/+0 of 0   0.5-0.8: -0/+0 of 0   >=0.8: -0/+0 of 0

## rejected: kB (rail branch 2.38 px + 5.73 ms x speed) vs now
struck ball first leg |angle| deg, now -> kB  (better/worse: by more than 0.5 deg)
  dev   all      n=277  median  3.70 ->  3.68  P90 32.70 -> 32.63  better  74 worse  62  accurate(<1deg) kept 35/50
  dev   <0.5     n= 19  median  3.19 ->  3.51  P90 41.04 -> 41.92  better   5 worse   7  accurate(<1deg) kept 4/6
  dev   0.5-0.8  n=135  median  3.50 ->  3.50  P90 27.70 -> 27.54  better  37 worse  33  accurate(<1deg) kept 12/16
  dev   >=0.8    n=123  median  4.61 ->  4.15  P90 30.99 -> 29.55  better  32 worse  22  accurate(<1deg) kept 19/28
  0040  all      n= 15  median  6.66 ->  6.06  P90 16.52 -> 16.87  better   2 worse   2  accurate(<1deg) kept 3/3
  0040  0.5-0.8  n=  5  median  6.66 ->  6.06  P90 11.22 -> 10.81  better   1 worse   1  accurate(<1deg) kept 0/0
  0040  >=0.8    n= 10  median  6.23 ->  5.93  P90 16.52 -> 16.87  better   1 worse   1  accurate(<1deg) kept 3/3
  0041  all      n= 35  median  4.62 ->  1.14  P90 15.28 ->  4.88  better  22 worse   3  accurate(<1deg) kept 6/8
  0041  <0.5     n= 11  median  0.81 ->  0.94  P90  7.16 ->  4.20  better   3 worse   2  accurate(<1deg) kept 5/6
  0041  0.5-0.8  n= 13  median  4.07 ->  1.76  P90  6.61 ->  3.78  better   9 worse   1  accurate(<1deg) kept 1/2
  0041  >=0.8    n= 11  median 13.83 ->  1.14  P90 18.62 ->  6.20  better  10 worse   0  accurate(<1deg) kept 0/0
pocket verdict flips (right->wrong / wrong->right) by charge
  dev   <0.5: -2/+0 of 19   0.5-0.8: -3/+2 of 152   >=0.8: -3/+3 of 200
  0040  <0.5: -0/+0 of 0   0.5-0.8: -0/+0 of 6   >=0.8: -0/+0 of 13
  0041  <0.5: -0/+0 of 12   0.5-0.8: -0/+4 of 15   >=0.8: -2/+7 of 16
  0042  <0.5: -0/+0 of 0   0.5-0.8: -0/+0 of 0   >=0.8: -0/+0 of 0
```

