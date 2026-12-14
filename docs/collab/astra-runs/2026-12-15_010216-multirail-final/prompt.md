[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# مراجعة نهائية: قانون الجدار، وP6 (جهد high، نفس الخيط)

**لا تقرأ ملفات المستودع.** الفرق (diff) مرفق. المطلوب مراجعة نقدية للتعديلات وقياسها قبل الرفع.

## ما قسته باستقلال (Claude) وكيف حسمته

1. **قانونك بمعاملين، أعدت ضبطه بنفسي على كل نصف** (Huber 0.06°، Nelder-Mead): أعطى النصفان الثوابت نفسها بفرق ≤0.004.
   - بدل توحيد |s_full| طرحتُ صفر القرص المقاس من قراءات الضربات بلا سبين: +0.0091 (195 ضربة، 0.0086–0.0109). يفسّر هذا عدم تماثل الكامل (+0.601/−0.579) ويعمّم على النصفي.
   - **المعتمد** (ضبط على كل 0001–0038): e 0.94659، μ 0.19471، κ_t 1.77776، κ_s 1.60717، |s| 0.80784 عند 0.5915 من الصفر.
   - حذفتُ تماسك 1.798 بلا سبين وتليينه بين 25° و27.36°. الحصة بلا سبين أصبحت 0.6761 (المقاسة 0.6768، والمدى [0.6761، 0.6773]).
2. **محرك C++ نفسه مبنيًا بثوابت كل نصف، ومقيّمًا على النصف الآخر.** اتجاه المضروبة، مقارنة مزدوجة مع master:

| الفئة | 20–38 بثوابت 1–19 | 1–19 بثوابت 20–38 |
|---|---|---|
| 3 جدران فأكثر بسبين | n=17: 16.62 → 6.36°، متوسط −8.00 [−12.79، −1.82] | n=27: 13.34 → 7.95°، −5.01 [−8.39، −0.70] |
| جدار واحد | n=71: −0.30 [−0.51، −0.10] | n=114: −0.15 [−0.31، −0.01] |
| بلا سبين | n=67: +0.04 [−0.28، +0.36] | n=109: −0.02 [−0.14، +0.14] |
| جداران | n=3: +0.46 [−3.45، +2.42] | n=5: +2.15 [−1.70، +6.00] |
| 50–80% | n=42: −0.65 [−1.43، +0.12] | n=83: −0.15 [−0.71، +0.33] |
| 80% فأكثر | n=47: −2.61 [−4.35، −0.28] | n=57: −2.14 [−4.09، −0.07] |
| ضربات دقيقة (≤2°) صارت >5° | 0 من 24 | 0 من 44 |

   - **الوصول ≤2 بكسل:** 53 → 59% و57 → 61%. **P90:** 12.1 → 8.4 و12.5 → 7.1 بكسل.
   - **الجيوب الصحيحة:** 117 → 122 من 154، و171/219 → 178/222.
   - **الوعود الخاطئة بالقوة المتوسطة:** 6 → 5 و13 → 14، أي بلا تغيير.
   - **0039** (غير أعمى، فيه ضربة واحدة بثلاثة جدران): ≤2 بكسل 76 → 76%، ومتوسط مزدوج −0.25°، والجيوب 46 → 45.
   - **الجدار الأول للمضروبة** (يستعمل القانون نفسه بلا سبين): الحصة المرسومة أقرب للمرصودة في كل فئة زاوية. مثال: عند 35–60° صارت 0.846 → 0.835، والمرصودة 0.832.
3. **نموذج العمق المقترح منك، بتحقق متقاطع على المسار الكامل مع القانون الجديد:** لم أعتمده.
   - أساء الجدار الواحد قليلًا على أحد النصفين (+0.11 إلى +0.16 بكسل).
   - الأربعة جدران تنقلب إشارتها بين النصفين (n=2 وn=6).
   - الثلاثة جدران تحسّنت على النصفين: −1.5 و−1.8 بكسل بقاطع أعلى/أسفل.
   - إزاحة خطّي الأعلى/الأسفل +2 بكسل لم تحسّن المسار أيضًا: 30 أفضل و31 أسوأ.
4. **الضربات الخمس التي فُقدت بإزاحة الخطوط** (بثوابت النصف المستقل):
   - 0025@273.19: 9.10 → 0.41°.
   - 0008: 8.27 → 4.55°. 0011: 9.66 → 4.33°.
   - ضربتا 0013 ساءتا: 10.03 → 13.53° و8.95 → 17.01°. في كلٍّ منهما خطأ عمق نحو 10.5 بكسل في الجدار الأول بشحن 0.98، كان خطأ الخروج القديم يعوّضه.
5. **P6:**
   - **السباق:** البحث التخميني غير المستعمل يُوقف ويُنتظر قبل الرسم (`SpeculativeWork.h`).
     - الاختبار فشل أولًا.
     - البصمة متساوية بين المتوازي والمتسلسل (e1d75d5f47024c8e).
     - **الزمن:** تشغيلان لكل بناء، 4000 فريم من 0038، بأولوية BelowNormal، ومجمّعة:
       - P95: 34.26 → 34.60 مللي ثانية (+1.0%)؛
       - P99: 108.1 → 104.5 (−3.3%)؛
       - المتوسط: 24.05 → 24.63 (+2.4%). الفرق كله في مرحلة table (6.8–7.0 → 7.8–7.9)، وهي لم تتغير. مراحل aim وprediction وdrawing متساوية أو أسرع.
   - **`PowerAdvisor`:** كان الكاش يقارن مؤشر التعلّم فقط، ومحتواه يتغير بـ`learn`، ولا يشمل الجيوب ولا أيّ الكرات هي البيضاء.
     - الإصلاح: عدّاد `revision()` للتعلّم، والجيوب وعلامة البيضاء في المفتاح.
     - اختباران فشلا أولًا.
6. **P4:** فحصتُ عتبة النقطة الخضراء (1° → 2°/3°/4°) على كل نصف بمعاييرك (الاحتفاظ بـ≥90% TP وخفض FP ≥25%). لم يحقق أيٌّ منها المعيارين على النصفين معًا:
   - 3°: احتفظ بـ86% و88% من TP، وخفض FP بـ29% و33%؛
   - 2°: احتفظ بـ93% و100% من TP، وخفض FP بـ14% و22%.

   تركتُها بلا تغيير.
   - **صيغتك المبسطة P = Φ(margin/σ_band):** σ من خطأ اتجاه المضروبة على نصف الضبط، لكل شحن × (سبين أو جدران).
     - على الوعود المرسومة في النصف الآخر، Brier ساء: 0.213 → 0.301 (+0.088 [+0.006، +0.176])، و0.167 → 0.194 (+0.027 [−0.020، +0.078]).
     - السبب أنها مفرطة الثقة: عند P≥0.9 كانت النسبة المتوقعة 0.97 والمرصودة 0.66 و0.79.
     - لم أعتمدها.

**الـ commits المحلية (غير مرفوعة):** bc2a4c4 (السباق)، 7f85e34 (القانون)، fa77733 (PowerAdvisor). `final.diff` مرفق.

## الأسئلة

1. هل في الفرق أو القياس أعلاه خلل منطقي أو إحصائي؟ خصوصًا:
   - هل حذف تماسك 1.798 والتليين آمن؟
   - هل تطبيق صفر القرص في قانون الجدار وحده آمن (بقية المحرك ما زال يستعمل القراءة الخام)؟
   - هل يكفي التحقق المتقاطع، مع أن الثوابت النهائية ضُبطت على الكل؟
2. هل في الكود C++ شيء ناقص عن صيغتك: J، t′، n′، s′، والتطبيع بسرعة الخروج؟
3. هل الرفع الآن مبرَّر، والجداران غير محسومين (n=3 وn=5)، وضربتا 0013 أسوأ؟
4. هل إصلاح `PowerAdvisor` كافٍ؟ وماذا عن الملف الشخصي (profile) المقارن بمؤشر لكائن ثابت، مع خطر ABA عند إعادة التحميل؟
5. لماذا تبالغ صيغة P4 في الثقة، وما الصيغة الأصح بالبيانات الموجودة دون ضبط جديد؟
6. ما التسجيل الواحد الأعلى قيمة الذي يحسم العمق والسبين النصفي معًا، بلا استهلاك كبير؟

**شكل الجواب:**
- 700 كلمة كحد أقصى.
- علّم كل جملة بأحد الوسوم: [من البيانات]، [استنتاج]، [فرضية].
- حكم واضح: رفع أو لا.

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra\final.diff

```
diff --git a/PlatoVision/LiveLearning.cpp b/PlatoVision/LiveLearning.cpp
index 613495b..1baa68d 100644
--- a/PlatoVision/LiveLearning.cpp
+++ b/PlatoVision/LiveLearning.cpp
@@ -179,6 +179,7 @@ cv::Point2f ReboundLearning::apply(cv::Point2f beforeSpin, cv::Point2f afterSpin
 
 double ReboundLearning::learn(const Contact& contact, double error)
 {
+    ++revision_;
     const double met = offset(contact);
     for (const auto& key : {fineKey(contact), coarseKey(contact)})
     {
diff --git a/PlatoVision/LiveLearning.h b/PlatoVision/LiveLearning.h
index 5ca2f38..618c54a 100644
--- a/PlatoVision/LiveLearning.h
+++ b/PlatoVision/LiveLearning.h
@@ -19,6 +19,7 @@
 
 #include <array>
 #include <chrono>
+#include <cstdint>
 #include <deque>
 #include <map>
 #include <memory>
@@ -52,7 +53,15 @@ public:
     // degrees) is `error`. Returns the correction the contact met.
     double learn(const Contact& contact, double error);
 
-    void reset() { cells_.clear(); }
+    void reset()
+    {
+        cells_.clear();
+        ++revision_;
+    }
+
+    // Changes whenever what is learned may have changed, so that work done
+    // with the corrections can tell it is out of date.
+    std::uint64_t revision() const { return revision_; }
 
     // Cells with a correction in use, and how many contacts were learned.
     int activeCells() const;
@@ -76,6 +85,7 @@ private:
     static Key coarseKey(const Contact& contact);
     const Cell* find(const Key& key) const;
     std::map<Key, Cell> cells_;
+    std::uint64_t revision_ = 0;
 };
 
 // What the display shows, copied out of the analysis thread.
diff --git a/PlatoVision/PlatoVision.vcxproj b/PlatoVision/PlatoVision.vcxproj
index 6714306..8e02c9b 100644
--- a/PlatoVision/PlatoVision.vcxproj
+++ b/PlatoVision/PlatoVision.vcxproj
@@ -182,6 +182,7 @@
     <ClInclude Include="BallPhysics.h" />
     <ClInclude Include="ShotCoverage.h" />
     <ClInclude Include="SpinIndicator.h" />
+    <ClInclude Include="SpeculativeWork.h" />
     <ClInclude Include="StreamRecorder.h" />
     <ClInclude Include="VideoReplay.h" />
     <ClInclude Include="TrajectoryPipeline.h" />
diff --git a/PlatoVision/PlatoVision.vcxproj.filters b/PlatoVision/PlatoVision.vcxproj.filters
index 55bb00e..4a7c50c 100644
--- a/PlatoVision/PlatoVision.vcxproj.filters
+++ b/PlatoVision/PlatoVision.vcxproj.filters
@@ -107,6 +107,9 @@
     <ClInclude Include="TurnIndicator.h">
       <Filter>Header Files</Filter>
     </ClInclude>
+    <ClInclude Include="SpeculativeWork.h">
+      <Filter>Header Files</Filter>
+    </ClInclude>
     <ClInclude Include="AimDetector.h">
       <Filter>Header Files</Filter>
     </ClInclude>
diff --git a/PlatoVision/PowerAdvisor.cpp b/PlatoVision/PowerAdvisor.cpp
index 2eac6e0..1292ecf 100644
--- a/PlatoVision/PowerAdvisor.cpp
+++ b/PlatoVision/PowerAdvisor.cpp
@@ -1,4 +1,5 @@
 #include "PowerAdvisor.h"
+#include "LiveLearning.h"
 
 #include <algorithm>
 #include <cmath>
@@ -123,10 +124,14 @@ const PowerAdvice& PowerAdvisor::advise(
     const ReboundLearning* learned,
     float verticalSpin)
 {
-    Inputs inputs{table.bounds, table.ballRadius, {}, aim.start, aim.direction, sideSpin, verticalSpin, profile, learned};
+    Inputs inputs{table.bounds, table.ballRadius, {}, {}, aim.start, aim.direction, sideSpin, verticalSpin, profile,
+        learned, learned ? learned->revision() : 0};
+    inputs.pockets.reserve(table.pockets.size());
+    for (const auto& pocket : table.pockets)
+        inputs.pockets.emplace_back(pocket.center.x, pocket.center.y, pocket.radius);
     inputs.balls.reserve(balls.size());
     for (const auto& ball : balls)
-        inputs.balls.push_back(ball.center);
+        inputs.balls.emplace_back(ball.center.x, ball.center.y, ball.isCueBall ? 1.0f : 0.0f);
     const auto predictAt = [&](std::optional<float> power)
     {
         return engine_.predict(table, balls, aim, power, PredictionScope::CueAndObject, profile, sideSpin, learned,
diff --git a/PlatoVision/PowerAdvisor.h b/PlatoVision/PowerAdvisor.h
index b74143b..69d3564 100644
--- a/PlatoVision/PowerAdvisor.h
+++ b/PlatoVision/PowerAdvisor.h
@@ -2,6 +2,7 @@
 
 #include "PhysicsEngine.h"
 
+#include <cstdint>
 #include <optional>
 #include <vector>
 
@@ -58,8 +59,9 @@ struct PowerAdvice
 
 // Compares the charges of the bar on the same aim and spin: where the struck
 // ball crosses each pocket's mouth, the charge with the most room from the
-// jaws and the range around it. The comparison is kept while the aim, spin
-// and balls stay the same, so pulling the charge costs one prediction.
+// jaws and the range around it. The comparison is kept while the aim, spin,
+// balls, pockets and what the live learning has learned stay the same, so
+// pulling the charge costs one prediction.
 class PowerAdvisor
 {
 public:
@@ -80,11 +82,13 @@ private:
     {
         cv::Rect2f bounds;
         float ballRadius = 0.0f;
-        std::vector<cv::Point2f> balls;
+        std::vector<cv::Vec3f> pockets;   // center and radius
+        std::vector<cv::Vec3f> balls;     // center, and 1 for the cue ball
         cv::Point2f start, direction;
         float sideSpin = 0.0f, verticalSpin = 0.0f;
         const LivePhysicsProfile* profile = nullptr;
         const ReboundLearning* learned = nullptr;
+        std::uint64_t learnedRevision = 0;
         bool operator==(const Inputs&) const = default;
     };
 
diff --git a/PlatoVision/ReboundCalibration.cpp b/PlatoVision/ReboundCalibration.cpp
index 440da6b..4ce673a 100644
--- a/PlatoVision/ReboundCalibration.cpp
+++ b/PlatoVision/ReboundCalibration.cpp
@@ -848,45 +848,44 @@ namespace ReboundCalibration
 
     namespace
     {
-        // The cue ball against a cushion, fitted (least squares, soft L1) to
-        // 683 owner rebounds of 242 strokes on rails 1-5: قيم-0026 to قيم-0036
-        // and the side/top spin clips. Each match held out in turn, the share
-        // of rebounds off by a degree or more fell from 19% (the laws before
-        // it) to 6%, on every rail order; fitted on 0026-0036 alone it took
-        // the 0001-0025 spin clips from 24% to 10%. No center-spin bias by
-        // rail or power (about -0.1 degrees).
-        constexpr float CUE_RESTITUTION = 0.9494f;
-        constexpr float CUE_FRICTION = 0.1915f;
-        // The rubbing that stops the slide changes the spin's surface speed
-        // this many times as much as it changes the ball's own speed along
-        // the rail (a solid ball would give 2.5).
-        constexpr float CUE_SPIN_COUPLING = 1.702f;
-        // Surface speed at a full dial, in units of the ball's speed; the
-        // sign makes a right dial (positive) turn the ball to its right.
-        constexpr float CUE_SPIN_PER_DIAL = -1.3772f;
+        // The cue ball against a cushion, before it meets a ball. Fitted
+        // (Huber loss on the exit angle, 0.06 degrees) to every clean rail of
+        // the owner strokes of قيم-0001..0038 (458 rails of 287 strokes), each
+        // rail from the incoming direction the tracker saw there and the spin
+        // the earlier rails left. Fitted on one half of the matches it took
+        // the other half's mean exit error on rails 1-4 from 0.10, 0.11,
+        // 0.22, 0.08 to 0.04, 0.05, 0.04, 0.04 degrees (0001-0019 -> 0020-0038)
+        // and from 0.11, 0.16, 0.23, 0.26 to 0.06, 0.06, 0.04, 0.20
+        // (0020-0038 -> 0001-0019); both halves gave the same constants
+        // within 0.004. Suggested by GPT-6.3 Astra (2026-12-15).
+        constexpr float CUE_RESTITUTION = 0.94659f;
+        constexpr float CUE_FRICTION = 0.19471f;
+        // Where the rubbing stops the slide, it changes the speed of the
+        // ball's surface this many times as much as the ball's own speed
+        // along the rail: this sets the exit (a solid ball would give 2.5).
+        // Without side spin a gripping rail keeps 0.6761 of the slope; 127
+        // center-spin first rails within 25 degrees of the normal kept 0.6768
+        // (0.6761-0.6773).
+        constexpr float CUE_GRIP_COUPLING = 1.77776f;
+        // ... and the spin the ball carries on to the next rail changes this
+        // many times as much. With one coupling for both, third rails came
+        // off 0.24 degrees from the ball (median).
+        constexpr float CUE_SPIN_COUPLING = 1.60717f;
+        // The dial reads this with no spin set (median of 195 strokes,
+        // 0.0086-0.0109); a full dial reads +0.601 to the right and -0.579 to
+        // the left, so spin is measured from here.
+        constexpr float CUE_DIAL_CENTER = 0.0091f;
+        // Surface speed at a full dial (0.5915 from the center), in units of
+        // the ball's speed: 0.8078. The sign makes a right dial (positive)
+        // turn the ball to its right.
+        constexpr float CUE_SPIN_PER_DIAL = -0.80784f / 0.5915f;
         // The dial eases out of its center noise over this much travel, as in
         // applySideSpin.
         constexpr float CUE_SPIN_EASE = 0.055f;
-        // Where the rubbing stops the slide, a ball without side spin from the
-        // dial (and a struck ball) leaves with this coupling instead: 127
-        // center-spin first rails met within 25 degrees of the normal, owner
-        // strokes of قيم-0001..0038, kept 0.6768 of the slope (0.6761-0.6773,
-        // every charge and rail), against 0.6635 from the fit above, which
-        // was carried by the spin strokes. tan(out) = C / (1 + C) / e tan(in).
-        // Sliding rebounds and spin strokes keep the fit above.
-        constexpr float CUE_STICK_COUPLING_CENTERED = 1.798f;
-        // That grip was measured up to slide / into = tan(25 degrees); it eases
-        // back to the fit above by the end of the fitted grip, slide / into =
-        // friction (1 + coupling) (27.36 degrees without spin), so the grip
-        // ends where it did and the spin the ball carries on does not jump.
-        constexpr float MEASURED_GRIP_END = 0.4663077f;
-        constexpr float FITTED_GRIP_END = CUE_FRICTION * (1.0f + CUE_SPIN_COUPLING);
 
         // The unit direction out of the rail; `speed` becomes the speed out
         // as a share of the speed in.
-        // `stickCoupling`: the coupling where the rubbing stops the slide.
-        cv::Point2f rubAgainstCushion(cv::Point2f incoming, cv::Point2f normal, float& spin, float& speed,
-            float stickCoupling)
+        cv::Point2f rubAgainstCushion(cv::Point2f incoming, cv::Point2f normal, float& spin, float& speed)
         {
             const cv::Point2f tangent(normal.y, -normal.x);
             const float along = incoming.dot(tangent);
@@ -896,22 +895,18 @@ namespace ReboundCalibration
                 return incoming;
             const float slide = along + spin;
             const float limit = CUE_FRICTION * into;
-            const float ease = std::clamp((std::abs(slide) / into - MEASURED_GRIP_END) /
-                (FITTED_GRIP_END - MEASURED_GRIP_END), 0.0f, 1.0f);
-            const float grip = stickCoupling + (CUE_SPIN_COUPLING - stickCoupling) * ease;
-            const bool stops = std::abs(slide) / (1.0f + grip) < limit;
-            const float coupling = stops ? grip : CUE_SPIN_COUPLING;
-            const float rub = stops ? -slide / (1.0f + grip) : -std::copysign(limit, slide);
+            const bool stops = std::abs(slide) / (1.0f + CUE_GRIP_COUPLING) < limit;
+            const float rub = stops ? -slide / (1.0f + CUE_GRIP_COUPLING) : -std::copysign(limit, slide);
             const cv::Point2f out = tangent * (along + rub) + normal * (CUE_RESTITUTION * into);
             speed = static_cast<float>(cv::norm(out));
-            spin = (spin + coupling * rub) / speed;
+            spin = (spin + CUE_SPIN_COUPLING * rub) / speed;
             return out * (1.0f / speed);
         }
     }
 
     CueRebound cueRebound(cv::Point2f incoming, cv::Point2f normal, float sideSpin, ReboundState& state)
     {
-        const float dial = std::isfinite(sideSpin) ? std::clamp(sideSpin, -1.0f, 1.0f) : 0.0f;
+        const float dial = std::isfinite(sideSpin) ? std::clamp(sideSpin - CUE_DIAL_CENTER, -1.0f, 1.0f) : 0.0f;
         const float weight = std::clamp(
             (std::abs(dial) - SIDE_SPIN_CENTER_NOISE) / CUE_SPIN_EASE, 0.0f, 1.0f);
         if (!state.cueSpin)
@@ -924,12 +919,9 @@ namespace ReboundCalibration
             return { incoming, incoming };
         const cv::Point2f in = incoming * (1.0f / length);
         float spin = *state.cueSpin, speed = 1.0f, speedWithoutSpin = 1.0f;
-        const float stickCoupling = CUE_STICK_COUPLING_CENTERED +
-            (CUE_SPIN_COUPLING - CUE_STICK_COUPLING_CENTERED) * weight;
-        const cv::Point2f direction = rubAgainstCushion(in, normal, spin, speed, stickCoupling);
+        const cv::Point2f direction = rubAgainstCushion(in, normal, spin, speed);
         state.cueSpin = spin;
-        const cv::Point2f withoutSpin = rubAgainstCushion(in, normal, state.cueSpinWithoutDial, speedWithoutSpin,
-            CUE_STICK_COUPLING_CENTERED);
+        const cv::Point2f withoutSpin = rubAgainstCushion(in, normal, state.cueSpinWithoutDial, speedWithoutSpin);
         return { direction, withoutSpin, speed };
     }
 
diff --git a/PlatoVision/SpeculativeWork.h b/PlatoVision/SpeculativeWork.h
new file mode 100644
index 0000000..b862f41
--- /dev/null
+++ b/PlatoVision/SpeculativeWork.h
@@ -0,0 +1,49 @@
+#pragma once
+
+#include <atomic>
+#include <future>
+#include <utility>
+
+// Work started on another thread before the caller knows whether it will use
+// the result, such as the aim search on a frame that is drawn on later. The
+// work may only read what it shares with the caller.
+template <class T>
+class SpeculativeWork
+{
+public:
+    SpeculativeWork() = default;
+    SpeculativeWork(const SpeculativeWork&) = delete;
+    SpeculativeWork& operator=(const SpeculativeWork&) = delete;
+    ~SpeculativeWork() { cancel(); }
+
+    // work(const std::atomic<bool>& stop) returns T and should return early
+    // once stop is set.
+    template <class Work>
+    void start(Work work)
+    {
+        cancel();
+        stop_ = false;
+        result_ = std::async(std::launch::async, [this, work = std::move(work)] { return work(stop_); });
+    }
+
+    bool started() const { return result_.valid(); }
+
+    // Asks the work to stop early, without waiting for it.
+    void requestStop() { stop_ = true; }
+
+    // Stops the work and waits until it has returned, so that nothing it
+    // reads may be written before then.
+    void cancel()
+    {
+        stop_ = true;
+        if (result_.valid())
+            result_.wait();
+    }
+
+    // Waits for the work and returns its result.
+    T take() { return result_.get(); }
+
+private:
+    std::atomic<bool> stop_{false};
+    std::future<T> result_;
+};
diff --git a/PlatoVision/TrajectoryPipeline.cpp b/PlatoVision/TrajectoryPipeline.cpp
index 58c6d5c..a7dfb74 100644
--- a/PlatoVision/TrajectoryPipeline.cpp
+++ b/PlatoVision/TrajectoryPipeline.cpp
@@ -4,6 +4,7 @@
 
 #include "TrajectoryPrecision.h"
 #include "ReboundCalibration.h"
+#include "SpeculativeWork.h"
 #include "TrajectoryValidator.h"
 
 #include <algorithm>
@@ -11,7 +12,6 @@
 #include <atomic>
 #include <cmath>
 #include <cstdint>
-#include <future>
 #include <span>
 
 TrajectoryPipeline::PowerBar TrajectoryPipeline::powerBar(const cv::Rect& tableRect)
@@ -525,27 +525,15 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     // While aiming, start the aim search on the last cue-ball measurement
     // before the table and balls are found: it is used only when this frame
     // measures the same table, cue center and radius, so it is the search a
-    // serial detection would run. Any earlier return stops it. Nothing writes
-    // to the frame before the prediction is drawn.
+    // serial detection would run. Any return stops it and waits for it. It
+    // reads the frame, so it has returned before anything is drawn on it.
     std::optional<AimInput> speculativeInput;
-    std::atomic<bool> stopAim{false};
-    std::future<DetectedAim> speculativeAim;
-    struct StopAim
-    {
-        std::atomic<bool>& stop;
-        std::future<DetectedAim>& aim;
-        ~StopAim()
-        {
-            stop = true;
-            if (aim.valid())
-                aim.wait();
-        }
-    } stopAimOnReturn{stopAim, speculativeAim};
+    SpeculativeWork<DetectedAim> speculativeAim;
     if (parallelAim_ && lastAimInput_ && !movingCue_ && !frame.empty() && frame.type() == CV_8UC3)
     {
         speculativeInput = lastAimInput_;
-        speculativeAim = std::async(std::launch::async, [&frame, &stopAim, input = *lastAimInput_]
-            { return AimDetector{}.detect(frame, input.table, input.center, input.radius, &stopAim); });
+        speculativeAim.start([&frame, input = *lastAimInput_](const std::atomic<bool>& stop)
+            { return AimDetector{}.detect(frame, input.table, input.center, input.radius, &stop); });
     }
 
     // Whose turn the player bar shows, read before anything is drawn on the
@@ -649,7 +637,7 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
         lastFullTime_ = *mediaTime;
     if (speculativeInput && speculativeInput->table != stats.tableRect)
     {
-        stopAim = true;
+        speculativeAim.requestStop();
         speculativeInput.reset();
     }
     lastAimInput_.reset();
@@ -813,11 +801,17 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     DetectedAim aim;
     if (speculativeInput && *speculativeInput == aimInput)
     {
-        aim = speculativeAim.get();
+        aim = speculativeAim.take();
         stats.aimReused = true;
     }
-    else if ((stopAim = true, true))
+    else
+    {
+        // The unused search stops at its next check, usually before this
+        // search ends; it must have returned before the guide is drawn.
+        speculativeAim.requestStop();
         aim = aimDetector_.detect(frame, stats.tableRect, detectedCenter, refinedCue.radius);
+        speculativeAim.cancel();
+    }
     stats.aimValid = aim.valid;
     stats.aimConfidence = aim.confidence;
     stats.aim = aim;
diff --git a/tests/PhysicsTests.cpp b/tests/PhysicsTests.cpp
index ba11994..3f020f1 100644
--- a/tests/PhysicsTests.cpp
+++ b/tests/PhysicsTests.cpp
@@ -902,15 +902,15 @@ TEST(cue_rebound_without_spin_keeps_the_measured_first_rail_share)
 
 TEST(a_ball_without_dial_spin_slides_off_the_cushion_where_the_fit_put_it)
 {
-    // The grip measured within 25 degrees of the normal eases back to the
-    // fitted law by the end of the fitted grip (27.36 degrees), so past it a
-    // rebound slides as fitted: tan(out) = (tan(in) - 0.1915) / 0.9494.
+    // The cushion grips a ball without spin up to slide / into = friction
+    // (1 + grip coupling) = 0.5409 (28.41 degrees); past it the rebound
+    // slides as fitted: tan(out) = (tan(in) - 0.19471) / 0.94659.
     const cv::Point2f right(-1, 0);
-    for (const double degrees : { 27.6, 28.0, 35.0 })
+    for (const double degrees : { 28.6, 35.0, 45.0 })
     {
         const double out = -cueRebounds({ { right, arriving(right, degrees) } }, 0.0f)[0];
         const double expected =
-            std::atan((std::tan(degrees * CV_PI / 180.0) - 0.1915) / 0.9494) * 180.0 / CV_PI;
+            std::atan((std::tan(degrees * CV_PI / 180.0) - 0.19471) / 0.94659) * 180.0 / CV_PI;
         CHECK_NEAR(out, expected, 0.01);
     }
 }
@@ -990,10 +990,49 @@ TEST(cue_rebound_carries_the_spin_from_rail_to_rail)
     CHECK_NEAR(narrow[3], -29.17, 0.6);
 }
 
+TEST(cue_rebound_leaves_a_third_rail_as_measured_with_and_without_spin)
+{
+    // Each rail from the incoming direction the tracker saw there. Where the
+    // cushion grips, the spin the ball carries on to the next rail changes
+    // 1.61 times as much as its speed along the rail, while the exit is set
+    // by 1.78: with one coupling for both, third rails came off 0.24 degrees
+    // from where the ball went (median, 58 owner third rails of
+    // قيم-0001..0038), these two by 0.23 and 0.27.
+    // قيم-0025 (2026-12-07_22-26-08, 664.17 s): left, bottom, right, the dial
+    // at its center, charge 0.98.
+    const auto plain = cueRebounds({ { { 1, 0 }, { -0.736968f, 0.675928f } },
+        { { 0, -1 }, { 0.795258f, 0.606271f } }, { { -1, 0 }, { 0.762911f, -0.646504f } } }, 0.0091f);
+    CHECK_NEAR(plain[0], -37.32, 0.1);
+    CHECK_NEAR(plain[1], -49.72, 0.1);
+    CHECK_NEAR(plain[2], -39.61, 0.1);
+    // قيم-0023 (2026-12-07_21-44-56, 958.33 s): top, left, bottom, full left
+    // spin, charge 0.83.
+    const auto spun = cueRebounds({ { { 0, 1 }, { -0.053168f, -0.998586f } },
+        { { 1, 0 }, { -0.253524f, 0.967329f } }, { { 0, -1 }, { 0.252850f, 0.967505f } } }, -0.5803f);
+    CHECK_NEAR(spun[0], -14.69, 0.1);
+    CHECK_NEAR(spun[1], -75.35, 0.1);
+    CHECK_NEAR(spun[2], -22.74, 0.1);
+}
+
+TEST(the_full_left_and_right_dials_turn_a_gripping_rebound_alike)
+{
+    // A full dial reads +0.601 to the right and -0.579 to the left (owner
+    // strokes of قيم-0001..0038), and +0.009 with no spin set: both sides lie
+    // 0.59 from the dial's center. A rebound the cushion still grips, here
+    // with running spin at 45 degrees, depends on the spin's size, so the two
+    // sides come off as each other's mirror image.
+    const cv::Point2f left(1, 0), right(-1, 0);
+    const auto in = arriving(left, -45.0);
+    const double a = cueRebounds({ { left, in } }, 0.6009f)[0];
+    const double b = cueRebounds({ { right, { -in.x, in.y } } }, -0.5793f)[0];
+    CHECK_NEAR(a, -b, 0.1);
+}
+
 TEST(cue_rebound_mirrors_with_the_table)
 {
-    // The same stroke reflected left to right, with the spin reversed, comes
-    // off every rail at the reflected angle.
+    // The same stroke reflected left to right, with the dial reflected about
+    // its center (+0.0091, where it reads with no spin set), comes off every
+    // rail at the reflected angle.
     const auto reflect = [](cv::Point2f v) { return cv::Point2f(-v.x, v.y); };
     const std::vector<Rail> path{ { { -1, 0 }, arriving({ -1, 0 }, 37.0) }, { { 0, 1 }, { -0.6f, -0.8f } },
         { { 1, 0 }, { -0.7f, 0.714f } } };
@@ -1002,7 +1041,7 @@ TEST(cue_rebound_mirrors_with_the_table)
         mirrored.push_back({ reflect(rail.normal), reflect(rail.incoming) });
     for (const float dial : { 0.0f, 0.35f, -0.6f })
     {
-        const auto a = cueRebounds(path, dial), b = cueRebounds(mirrored, -dial);
+        const auto a = cueRebounds(path, dial), b = cueRebounds(mirrored, 2.0f * 0.0091f - dial);
         for (std::size_t i = 0; i < a.size(); ++i)
             CHECK_NEAR(a[i], -b[i], 1e-3);
     }
@@ -1106,9 +1145,9 @@ TEST(cue_rebound_keeps_the_speed_the_cushion_leaves)
     // return of the speed into it and its rubbing along it.
     const cv::Point2f right(-1, 0);
     ReboundCalibration::ReboundState state;
-    CHECK_NEAR(ReboundCalibration::cueRebound(arriving(right, 45.0), right, 0.0f, state).speedShare, 0.8818, 0.001);
+    CHECK_NEAR(ReboundCalibration::cueRebound(arriving(right, 45.0), right, 0.0f, state).speedShare, 0.8788, 0.001);
     ReboundCalibration::ReboundState straight;
-    CHECK_NEAR(ReboundCalibration::cueRebound(arriving(right, 0.0), right, 0.0f, straight).speedShare, 0.9494, 0.001);
+    CHECK_NEAR(ReboundCalibration::cueRebound(arriving(right, 0.0), right, 0.0f, straight).speedShare, 0.94659, 0.001);
 }
 
 TEST(a_rail_leaves_the_distance_of_the_speed_it_keeps)
diff --git a/tests/PowerAdvisorTests.cpp b/tests/PowerAdvisorTests.cpp
index 6db9d0e..54223c4 100644
--- a/tests/PowerAdvisorTests.cpp
+++ b/tests/PowerAdvisorTests.cpp
@@ -1,5 +1,6 @@
 #include "Test.h"
 #include "TestTable.h"
+#include "LiveLearning.h"
 #include "PowerAdvisor.h"
 #include "TableGeometry.h"
 
@@ -207,6 +208,74 @@ TEST(power_advice_follows_a_new_aim)
     CHECK(!changed.valid || changed.pocket != topRight || changed.adjustAim);
 }
 
+namespace
+{
+    // The charges compared by one advisor that was asked before and by one
+    // that was not: the same entry for every charge.
+    bool sameAdvice(const PowerAdvice& kept, const PowerAdvice& direct)
+    {
+        if (kept.valid != direct.valid || kept.samples.size() != direct.samples.size() ||
+            kept.pocket != direct.pocket || kept.current.offset != direct.current.offset)
+            return false;
+        for (std::size_t i = 0; i < kept.samples.size(); ++i)
+            if (kept.samples[i].entry.offset != direct.samples[i].entry.offset ||
+                kept.samples[i].entry.pocket != direct.samples[i].entry.pocket)
+                return false;
+        return true;
+    }
+
+    bool anyEntryMoved(const std::vector<PowerSample>& a, const std::vector<PowerSample>& b)
+    {
+        for (std::size_t i = 0; i < (std::min)(a.size(), b.size()); ++i)
+            if (a[i].entry.offset != b[i].entry.offset)
+                return true;
+        return false;
+    }
+}
+
+TEST(power_advice_follows_the_pockets_of_the_table)
+{
+    // The same balls, aim and charge, and the same rails, with the top-right
+    // pocket found 30 px along the top rail: the advice is worked out for
+    // the pockets now found, not kept from the earlier ones.
+    const auto table = referenceTable();
+    auto pockets = referencePockets();
+    pockets[topRight].center.x -= 30.0f;
+    const auto moved = TableGeometry{}.build(referenceRect(), pockets, radius);
+    CHECK(moved.bounds == table.bounds);
+    const auto shot = straightPot(260.0f, 150.0f);
+    PowerAdvisor advisor, fresh;
+    const auto before = advisor.advise(table, shot.balls, shot.aim, 0.5f).samples;
+    const auto& kept = advisor.advise(moved, shot.balls, shot.aim, 0.5f);
+    const auto& direct = fresh.advise(moved, shot.balls, shot.aim, 0.5f);
+    CHECK(anyEntryMoved(before, direct.samples));
+    CHECK(sameAdvice(kept, direct));
+}
+
+TEST(power_advice_follows_what_the_live_learning_has_learned)
+{
+    // Straight onto the left rail and back into a struck ball cut about 45
+    // degrees towards the top-right pocket. Once the learning turns that
+    // rail's rebounds by 0.83 degrees the struck ball goes elsewhere, and the
+    // advice for the same aim and charge is worked out again.
+    const auto table = referenceTable();
+    const cv::Point2f way = unit({-1.0f, 1.0f});
+    const cv::Point2f object = table.pockets[topRight].center + way * 300.0f;
+    const cv::Point2f cue(300.0f, object.y + 2.0f * radius * way.y);
+    const std::vector<DetectedBall> balls{ball(cue, true), ball(object)};
+    const auto aim = aimAlong(cue, {-1.0f, 0.0f});
+    ReboundLearning learning;
+    PowerAdvisor advisor, fresh;
+    const auto before = advisor.advise(table, balls, aim, 0.9f, nullptr, 0.0f, &learning).samples;
+    const ReboundLearning::Contact contact{0, {1, 0}, 0.0, ReboundLearning::Spin::None};
+    for (int i = 0; i < 20; ++i)
+        learning.learn(contact, 1.0);
+    const auto& kept = advisor.advise(table, balls, aim, 0.9f, nullptr, 0.0f, &learning);
+    const auto& direct = fresh.advise(table, balls, aim, 0.9f, nullptr, 0.0f, &learning);
+    CHECK(anyEntryMoved(before, direct.samples));
+    CHECK(sameAdvice(kept, direct));
+}
+
 TEST(power_advice_without_a_struck_ball_is_not_valid)
 {
     const auto table = referenceTable();
diff --git a/tests/VisionTests.cpp b/tests/VisionTests.cpp
index f958d64..c3f0587 100644
--- a/tests/VisionTests.cpp
+++ b/tests/VisionTests.cpp
@@ -5,12 +5,16 @@
 #include "BallDetector.h"
 #include "PocketDetector.h"
 #include "ReboundCalibration.h"
+#include "SpeculativeWork.h"
 #include "TableGeometry.h"
 #include "TrajectoryPipeline.h"
 #include "TrajectoryPrecision.h"
 #include "TextOverlay.h"
 
 #include <algorithm>
+#include <atomic>
+#include <chrono>
+#include <thread>
 
 namespace
 {
@@ -375,6 +379,34 @@ TEST(parallel_aim_draws_the_same_preview_as_serial_aim)
     CHECK(reused == 3);
 }
 
+TEST(cancelled_speculative_work_has_stopped_reading_when_cancel_returns)
+{
+    // The aim search that the pipeline starts before it knows the cue ball
+    // reads the frame the preview is drawn on. A search that is not used is
+    // cancelled, and it notices that only at its next check, so cancel must
+    // wait for it: drawing while it still reads is a data race.
+    std::atomic<bool> reading{false}, returned{false};
+    {
+        SpeculativeWork<int> work;
+        work.start([&](const std::atomic<bool>& stop)
+        {
+            reading = true;
+            while (!stop.load())
+                std::this_thread::yield();
+            std::this_thread::sleep_for(std::chrono::milliseconds(30));
+            returned = true;
+            return 1;
+        });
+        while (!reading.load())
+            std::this_thread::yield();
+        work.cancel();
+        CHECK(returned.load());
+    }
+    SpeculativeWork<int> used;
+    used.start([](const std::atomic<bool>&) { return 7; });
+    CHECK(used.take() == 7);
+}
+
 TEST(pipeline_handles_frames_without_a_table)
 {
     cv::Mat frame(800, 400, CV_8UC3, cv::Scalar(20, 20, 20));
```

