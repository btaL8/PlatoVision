[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# مراجعة نهائية لنسخة الأسبوع (نفس المهمة)

المرفق `final.diff` هو كل الفرق منذ master `149b31e`. راجعه كما هو. لا تستكشف المستودع إلا لملف مذكور في الفرق. أريد أخطاء تمنع الاعتماد أو تسبب سلوكًا خاطئًا في اللعب الحي، مرتبة بالخطورة، مع السطر وسيناريو الفشل. لا أريد اقتراحات بحث جديدة.

## ما طُبّق من ملاحظاتك السابقة
- البوابة: أول قراءة بلا شارة تخفي المساعدات فورًا (أُلغيت مهلة القراءة الواحدة). `coveredBadge` محدود بخمس ثوانٍ منذ آخر شارة كاملة.
- لم أضف فحص الشارة على الصورة الحية في خيط العرض: النصف الأيسر هو صورة الإطار المحلَّل نفسه، والقرار من الإطار نفسه. النصف الأيمن لا خطوط فيه، فقط لوحة القيم، وتتأخر إطار تحليل واحدًا. اعترض إن كان هذا غير كافٍ.
- إشارة الحساسية: 12 لعبة فعلية، أحجام منفصلة للخط (0.02 درجة، 0.0036 شحن، 0.2 بكسل، ضمن 5 درجات، العتبة 0.65)، والشحن ينزلق عند السحب الكامل أيضًا. `current.chance` يستعمل نفس الألعاب (قيس أدناه). `samples` و`checked_` بقيا على أحجامهما.
- الثوابت: ضُبطت معًا على 294 ضربة بخطأ منعّم (48 انزلاقًا لكل ضربة)، والإثبات بخمس طيات حسب المباراة.

## القياس (خطأ اتجاه الكرة المضروبة بالدرجات، قديم ← جديد)
- خارج العينة بطيات المباريات، 294 ضربة: الخطأ المنعّم 2.806 ← 2.597، الفرق −0.209 [‏−0.387، −0.062]. الوسيط 1.00 ← 0.89، فوق 10 درجات: 30 ← 27.
- المحرك الفعلي على 335 ضربة تطوير (داخل العينة): الوسيط 0.97 ← 0.76، المئين 90: 6.33 ← 4.02، فوق 5: 38 ← 26، فوق 10: 22 ← 14. المباشر لم يتغير. 3 جدران فأكثر: 2.29 ← 1.39.
- مباراة جديدة مستقلة (0050، 16 ضربة): الوسيط 0.86 ← 0.74، المتوسط 2.37 ← 2.26، حتى درجتين 13 ← 12، فوق 5: 3 ← 2.
- المباراة المحجوزة (83 ضربة): الوسيط 0.32 ← 0.29، المئين 90: 3.25 ← 1.80، حتى درجتين 69 ← 73، فوق 10: 3 ← 2، كرة أخرى 1 ← 3. جدار واحد (21): الوسيط 2.01 ← 1.06، حتى درجتين 10 ← 14.
- إشارة الحساسية على المحجوزة (لم تُستعمل في اختيارها): علّمت 5 من 6 ضربات خاطئة، و3 من 73 جيدة. على 0050: 1 من 3 خاطئة، و2 من 12 جيدة.
- البوابة على 9 تسجيلات: ظهور أثناء حلقة لاعب آخر 0 ثانية في سبعة، و0.3 و2.2 ثانية في اثنين (الثانية إشعار هاتف فوق شارتي). التأخير عند بداية الدور نحو 0.16 ثانية. لا اختفاء قصير داخل الدور إلا شاشات دردشة في 0031.

## أسئلة محددة
1. هل في `TurnGate` أو `LiveView::compose` أو ربطهما في `main.cpp` سباق أو حالة تُظهر المساعدات في دور غيري، أو تخفيها في دوري بلا سبب؟
2. هل تثبيت حافة المؤشر (`DIAL_EDGE`) صحيح عند ميل رأسي وجانبي معًا، وعند قراءة خاطئة كبيرة (مثلًا 0.9)؟
3. هل في الحساسية خطأ: الشحن فوق 0.9805، أو `steady` بدون شحن مقروء، أو تثبيت `holds/holdsAgain`؟
4. هل الأرقام أعلاه تكفي للاعتماد، وما الصياغة الصادقة لحدودها؟

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-16c\astra\final.diff

```
diff --git a/PlatoVision/GameSimulation.cpp b/PlatoVision/GameSimulation.cpp
index 2696008..bb126f8 100644
--- a/PlatoVision/GameSimulation.cpp
+++ b/PlatoVision/GameSimulation.cpp
@@ -7,18 +7,23 @@
 
 namespace
 {
-    // Pixels on the reference table, per step of 1/90 s. Fitted on the cue
-    // ball's tracks (305 owner strokes) with the launch of each stroke free;
-    // fitting on 0001-0038 or on 0040-0047 alone gives the same numbers to
-    // the digits that matter (restitution 0.9464 and 0.9469, friction 0.1942
-    // and 0.1944, couplings 1.789/1.626 and 1.787/1.624).
-    constexpr double RESTITUTION = 0.94643;
-    constexpr double FRICTION = 0.19424;
-    constexpr double GRIP = 1.79618;             // what stops the surface sliding, against the ball's own turn
-    constexpr double SPIN_GRIP = 1.6261;         // what the rubbing takes from the side spin
-    constexpr double SIDE_SPIN_PER_DIAL = -1.37227;
-    constexpr double DIAL_ZERO = 0.0105;
+    // Pixels on the reference table, per step of 1/90 s. First fitted on the
+    // cue ball's tracks with the launch of each stroke free, which hid a
+    // launch 0.15 % too fast. Fitted since on where the struck balls of 294
+    // owner strokes went, each played 48 times with its readings off by what
+    // they are off, so that no single step decides. Matches left out of the
+    // fit gained: 1.00 to 0.89 degrees, 3.52 to 2.55 after three rails
+    // (docs/collab/meetings/2026-12-16-week-release.md).
+    constexpr double RESTITUTION = 0.94665;
+    constexpr double FRICTION = 0.19589;
+    constexpr double GRIP = 1.78118;             // what stops the surface sliding, against the ball's own turn
+    constexpr double SPIN_GRIP = 1.59985;        // what the rubbing takes from the side spin
+    constexpr double SIDE_SPIN_PER_DIAL = -1.36612;
+    constexpr double DIAL_ZERO = 0.0105, DIAL_LEVEL = -0.0068;  // the marker in the middle reads this
     constexpr double DIAL_NOISE = 0.025, DIAL_EASE = 0.055;
+    // The marker stops this far from the middle. Read from 0.585 to 0.597 in
+    // 111 of 121 strokes with spin; none between 0.46 and 0.585.
+    constexpr double DIAL_EDGE = 0.590, DIAL_NEAR_EDGE = 0.57;
     constexpr double BALL_RESTITUTION = 0.992;
     // Centers at the touch. The game's own ring stands this far from the ball
     // aimed at (47 strokes), and the struck balls of 53 straight strokes leave
@@ -112,7 +117,7 @@ namespace
 float GameSimulation::launchStep(float charge)
 {
     const double p = std::clamp(static_cast<double>(charge), 0.0, 1.0);
-    return static_cast<float>((std::max)(0.0, -0.991 + 26.883 * p + 0.528 * p * (1.0 - p)));
+    return static_cast<float>((std::max)(0.0, -0.991 + 26.856 * p + 0.581 * p * (1.0 - p)));
 }
 
 bool GameSimulation::covers(const TableModel& table, std::optional<float> charge)
@@ -189,10 +194,12 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
 
     const double launch = launchStep(charge) * scale * (stroke.straight ? 1.0 + STRAIGHT_GAIN : 1.0);
     cue.step = way * launch;
-    const double dial = std::clamp(static_cast<double>(std::isfinite(sideSpin) ? sideSpin : 0.0f), -1.0, 1.0) - DIAL_ZERO;
+    const double vertical = std::isfinite(verticalSpin) ? std::clamp(static_cast<double>(verticalSpin), -1.0, 1.0) : 0.0;
+    double dial = std::clamp(static_cast<double>(std::isfinite(sideSpin) ? sideSpin : 0.0f), -1.0, 1.0) - DIAL_ZERO;
+    if (const double out = std::hypot(dial, vertical - DIAL_LEVEL); out > DIAL_NEAR_EDGE)
+        dial *= DIAL_EDGE / out;
     cue.side = SIDE_SPIN_PER_DIAL * dial * launch *
         std::clamp((std::abs(dial) - DIAL_NOISE) / DIAL_EASE, 0.0, 1.0);
-    const double vertical = std::isfinite(verticalSpin) ? std::clamp(static_cast<double>(verticalSpin), -1.0, 1.0) : 0.0;
     if (std::abs(vertical) > DIAL_NOISE + DIAL_EASE)
         cue.push = cue.step * vertical;
     cue.drawn = way;
diff --git a/PlatoVision/LiveView.cpp b/PlatoVision/LiveView.cpp
new file mode 100644
index 0000000..8925217
--- /dev/null
+++ b/PlatoVision/LiveView.cpp
@@ -0,0 +1,121 @@
+#include "LiveView.h"
+
+#include <opencv2/imgproc.hpp>
+
+#include <algorithm>
+#include <cmath>
+#include <cstdio>
+#include <string>
+#include <utility>
+#include <vector>
+
+namespace
+{
+    // The live values over the top of one half of the window: the shot, its last
+    // rail against the law and what play has taught, and the learning so far. With
+    // lines played in the game's own steps nothing is learned: the rail as
+    // measured, and the chance of the pot at the charge now held.
+    void drawLivePanel(cv::Mat& half, const LiveLearningView& view, bool gameSteps, const PowerAdvice& advice)
+    {
+        const double scale = half.cols / 720.0;
+        const int line = std::max(14, cvRound(30 * scale));
+        const auto percent = [](double v) { return std::to_string(std::lround(100.0 * v)) + "%"; };
+        const auto fixed = [](double v, int digits)
+            {
+                char text[32];
+                std::snprintf(text, sizeof text, "%+.*f", digits, v);
+                return std::string(text);
+            };
+        const auto plain = [](double v, int digits)
+            {
+                char text[32];
+                std::snprintf(text, sizeof text, "%.*f", digits, v);
+                return std::string(text);
+            };
+
+        std::vector<std::pair<std::string, cv::Scalar>> rows;
+        const cv::Scalar white(255, 255, 255), green(120, 230, 120), amber(80, 200, 255), grey(190, 190, 190);
+        rows.push_back({(view.moving ? "Shot " + std::to_string(view.shot) + " moving" : std::string("Aiming"))
+            + "  Power " + (view.power ? percent(*view.power) : std::string("--"))
+            + "  Spin " + fixed(view.spin, 2), white});
+        if (view.moving || view.shot > 0)
+            rows.push_back({"Speed " + plain(view.speed, 2) + " H/s  Travel " + plain(view.travelled, 2)
+                + " H  Rails " + std::to_string(view.contactsThisShot) + (view.afterBall ? "  ball hit" : "")
+                + "  Turn " + turnName(view.turn), white});
+        if (view.lastContact)
+        {
+            const auto& c = *view.lastContact;
+            rows.push_back({"Rail " + std::to_string(c.index + 1) + " " + c.rail + "  in " + plain(c.angleIn, 1)
+                + "  out " + fixed(c.measured, 1) + "  speed kept " + percent(c.speedKept), white});
+            if (gameSteps)
+                ;
+            else if (view.turn != TurnOwner::Mine)
+                rows.push_back({std::string("turn ") + turnName(view.turn) + ": not learned", grey});
+            else if (c.afterBall)
+                rows.push_back({"after a ball: not learned", grey});
+            else if (c.firstRailMissed)
+                rows.push_back({"first rail not seen: not learned", grey});
+            else
+                rows.push_back({"law " + fixed(c.law, 1) + " (" + fixed(c.measured - c.law, 1) + ")  learned "
+                    + fixed(c.learned, 1) + " (" + fixed(c.measured - c.learned, 1) + ")",
+                    std::abs(c.measured - c.learned) <= std::abs(c.measured - c.law) ? green : amber});
+        }
+        if (gameSteps)
+        {
+            if (!view.moving && advice.valid && advice.current.chance >= 0.0f)
+                rows.push_back({"Pot chance " + percent(advice.current.chance)
+                    + (advice.best ? "  best charge " + percent(*advice.best) : std::string()),
+                    advice.current.chance >= PowerAdvisor::confidentChance ? green : amber});
+            if (!view.moving && advice.valid)
+                rows.push_back({"Line holds " + percent(advice.steady), advice.steady >= PowerAdvisor::holds ? green : amber});
+            rows.push_back({"Lines: the game's own steps", grey});
+        }
+        else
+            rows.push_back({view.learnedContacts == 0 ? std::string("Learning: waiting for clean rail contacts")
+            : "Learning " + std::to_string(view.learnedContacts) + " rails: law " + plain(view.lawError, 2)
+                + " -> learned " + plain(view.learnedError, 2) + " deg, " + std::to_string(view.activeCells) + " cells",
+            view.learnedError <= view.lawError ? green : amber});
+
+        const int height = line * static_cast<int>(rows.size()) + line / 2;
+        cv::Mat band = half(cv::Rect(0, 0, half.cols, std::min(height, half.rows)));
+        band *= 0.35;
+        const double font = 0.62 * scale;
+        const int thickness = std::max(1, cvRound(1.6 * scale));
+        for (std::size_t i = 0; i < rows.size(); ++i)
+            cv::putText(half, rows[i].first, {cvRound(10 * scale), line * static_cast<int>(i + 1)},
+                cv::FONT_HERSHEY_SIMPLEX, font, rows[i].second, thickness, cv::LINE_AA);
+    }
+}
+
+cv::Mat LiveView::compose(const cv::Mat& live, const cv::Mat& analyzed, std::uint64_t analyzedSequence, cv::Size half,
+    const LiveHelp* help)
+{
+    // Both halves are scaled to the height the window shows before they are
+    // joined, instead of joining two full phone frames (2160 x 2460) and
+    // leaving the window to shrink them: on an idle laptop a displayed frame
+    // took 19.3 ms that way and 15.7 ms this way, with imshow itself 4.0 ms ->
+    // 0.3 ms. In live play the display ran near 27 FPS against analysis near
+    // 38. INTER_AREA keeps one-pixel overlay lines visible; the analyzed half
+    // is scaled once per result.
+    cv::Mat scaledLive;
+    cv::resize(live, scaledLive, half, 0, 0, cv::INTER_AREA);
+    cv::Mat view;
+    if (!help)
+    {
+        cv::hconcat(scaledLive, scaledLive, view);
+        return view;
+    }
+    const bool linesMatch = analyzed.size() == live.size();
+    if (linesMatch && (analyzedSequence != scaledAnalysis_ || scaledLines_.size() != half))
+    {
+        cv::resize(analyzed, scaledLines_, half, 0, 0, cv::INTER_AREA);
+        scaledAnalysis_ = analyzedSequence;
+    }
+    cv::hconcat(linesMatch ? scaledLines_ : scaledLive, scaledLive, view);
+    auto left = view(cv::Rect(0, 0, half.width, half.height));
+    auto right = view(cv::Rect(half.width, 0, half.width, half.height));
+    drawLivePanel(left, help->learning, help->gameSteps, help->advice);
+    drawLivePanel(right, help->learning, help->gameSteps, help->advice);
+    cv::line(view, {half.width, 0}, {half.width, view.rows - 1}, {40, 40, 40}, 2);
+    return view;
+}
diff --git a/PlatoVision/LiveView.h b/PlatoVision/LiveView.h
new file mode 100644
index 0000000..1b432f1
--- /dev/null
+++ b/PlatoVision/LiveView.h
@@ -0,0 +1,32 @@
+#pragma once
+
+#include "LiveLearning.h"
+
+#include <opencv2/core.hpp>
+
+#include <cstdint>
+
+// What the window adds to the game besides the lines: the live values.
+struct LiveHelp
+{
+    const LiveLearningView& learning;
+    bool gameSteps = false;
+    const PowerAdvice& advice;
+};
+
+// The live window's image: the analyzed frame with the drawn lines on the
+// left, the live frame with nothing drawn on it on the right, the live values
+// over both. Without help, outside the owner's turn (TurnGate), both halves
+// are the live frame and nothing else.
+class LiveView
+{
+public:
+    // `analyzed` is the frame of `analyzedSequence`, drawn on; empty before
+    // the first one. Neither frame is drawn on here: the analysis reads them.
+    cv::Mat compose(const cv::Mat& live, const cv::Mat& analyzed, std::uint64_t analyzedSequence, cv::Size half,
+        const LiveHelp* help);
+
+private:
+    cv::Mat scaledLines_;
+    std::uint64_t scaledAnalysis_ = 0;
+};
diff --git a/PlatoVision/PlatoVision.vcxproj b/PlatoVision/PlatoVision.vcxproj
index 1ab9ac7..91f143c 100644
--- a/PlatoVision/PlatoVision.vcxproj
+++ b/PlatoVision/PlatoVision.vcxproj
@@ -169,6 +169,7 @@
     <ClCompile Include="TableGeometry.cpp" />
     <ClCompile Include="TextOverlay.cpp" />
     <ClCompile Include="TurnIndicator.cpp" />
+    <ClCompile Include="LiveView.cpp" />
   </ItemGroup>
   <ItemGroup>
     <ClInclude Include="AimDetector.h" />
@@ -198,6 +199,7 @@
     <ClInclude Include="TableGeometry.h" />
     <ClInclude Include="TextOverlay.h" />
     <ClInclude Include="TurnIndicator.h" />
+    <ClInclude Include="LiveView.h" />
   </ItemGroup>
   <Import Project="$(VCTargetsPath)\Microsoft.Cpp.targets" />
   <ImportGroup Label="ExtensionTargets">
diff --git a/PlatoVision/PlatoVision.vcxproj.filters b/PlatoVision/PlatoVision.vcxproj.filters
index 40d9802..0568d6f 100644
--- a/PlatoVision/PlatoVision.vcxproj.filters
+++ b/PlatoVision/PlatoVision.vcxproj.filters
@@ -36,6 +36,9 @@
     <ClCompile Include="TurnIndicator.cpp">
       <Filter>Source Files</Filter>
     </ClCompile>
+    <ClCompile Include="LiveView.cpp">
+      <Filter>Source Files</Filter>
+    </ClCompile>
     <ClCompile Include="AimDetector.cpp">
       <Filter>Source Files</Filter>
     </ClCompile>
@@ -116,6 +119,9 @@
     <ClInclude Include="TurnIndicator.h">
       <Filter>Header Files</Filter>
     </ClInclude>
+    <ClInclude Include="LiveView.h">
+      <Filter>Header Files</Filter>
+    </ClInclude>
     <ClInclude Include="SpeculativeWork.h">
       <Filter>Header Files</Filter>
     </ClInclude>
diff --git a/PlatoVision/PowerAdvisor.cpp b/PlatoVision/PowerAdvisor.cpp
index 6e46768..9f811ff 100644
--- a/PlatoVision/PowerAdvisor.cpp
+++ b/PlatoVision/PowerAdvisor.cpp
@@ -17,11 +17,18 @@ namespace
     constexpr float spinReading = 0.15f;
 
     // How far the readings before a stroke are from the stroke played: the aim
-    // in degrees, the charge between the rows of the bar, a ball's center in
-    // pixels of the reference table (246 tracked strokes; one sigma).
+    // in degrees, a ball's center in pixels of the reference table (246
+    // tracked strokes; one sigma).
     constexpr double aimSlip = 0.045;
-    constexpr float chargeSlip = 0.0012f, ballSlip = 0.35f;
+    constexpr float ballSlip = 0.35f;
     constexpr float fingerSlip = 0.01f;     // how far off a charge is pulled; not measured
+    // The same for the line now drawn, where these sizes tell the lines that
+    // went wrong from those that held best (294 owner strokes, the sizes and
+    // PowerAdvisor::holds chosen on matches left out of the count). The charge
+    // also stands for what the launch differs at the same charge, so it slips
+    // at a full pull too.
+    constexpr double lineAimSlip = 0.02;
+    constexpr float lineChargeSlip = 0.0036f, lineBallSlip = 0.2f;
     // Six ways of being off, each played both ways, in sigmas: normal
     // quantiles, shuffled so that no two readings slip together.
     struct Slip { float aim, charge, x, y; };
@@ -32,7 +39,7 @@ namespace
     // what a slip of either does.
     constexpr std::array<float, 5> sampleSlips{0.0f, 1.28f, -0.52f, 0.52f, -1.28f};
     constexpr int reachOfChance = 2;    // samples on either side of a charge
-    constexpr double sameLineDegrees = 3.0;
+    constexpr double sameLineDegrees = 5.0;
 
     cv::Point2f turned(cv::Point2f way, double degrees)
     {
@@ -255,7 +262,8 @@ const PowerAdvice& PowerAdvisor::advise(
     advice_.steady = 1.0f;
     if (gameSteps && !now.objectPath.empty())
     {
-        // The charge now held, with every reading a little off.
+        // The charge now held, or the full pull the line is drawn for before
+        // the bar is pulled, with every reading a little off.
         const int struck = static_cast<int>(std::min_element(balls.begin(), balls.end(), [&](const auto& a, const auto& b)
             {
                 const auto from = now.objectPath.front().start;
@@ -268,11 +276,9 @@ const PowerAdvice& PowerAdvisor::advise(
             for (const float side : {1.0f, -1.0f})
             {
                 placed[struck].center = balls[struck].center +
-                    cv::Point2f(slip.x, slip.y) * (side * ballSlip * table.ballRadius / 20.4f);
-                auto charge = current;
-                if (charge && *charge < 0.975f)
-                    *charge += side * slip.charge * chargeSlip;
-                const auto slipped = predictAt(charge, side * slip.aim * aimSlip, placed);
+                    cv::Point2f(slip.x, slip.y) * (side * lineBallSlip * table.ballRadius / 20.4f);
+                const auto slipped = predictAt(current.value_or(fullCharge) + side * slip.charge * lineChargeSlip,
+                    side * slip.aim * lineAimSlip, placed);
                 const auto entry = pocketEntry(slipped, table);
                 in += entry.entered && entry.pocket == pocket;
                 along += !slipped.objectPath.empty() &&
diff --git a/PlatoVision/PowerAdvisor.h b/PlatoVision/PowerAdvisor.h
index 7cad50d..1f188b4 100644
--- a/PlatoVision/PowerAdvisor.h
+++ b/PlatoVision/PowerAdvisor.h
@@ -64,10 +64,11 @@ struct PowerAdvice
     float low = 0.0f, high = 0.0f; // the charges around `best` that still mostly go in
     bool adjustAim = false;       // no charge puts the struck ball in a pocket
     bool lowConfidence = false;   // the best charge is not a confident entry
-    // The share of slightly different aims, charges and ball positions, as far
-    // off as the readings are, that send the struck ball within 3 degrees of
-    // the drawn line. Of 283 owner strokes the line was over 10 degrees off in
-    // 12 of 61 under 0.8 and in 12 of 222 above.
+    // The share of slightly different aims, charges and ball positions that
+    // send the struck ball within 5 degrees of the drawn line. Under
+    // PowerAdvisor::holds the stroke is sensitive: a launch a few tenths of a
+    // percent apart, which nothing on the screen shows, can turn the struck
+    // ball at another step and send it elsewhere.
     float steady = 1.0f;
 };
 
@@ -84,6 +85,10 @@ public:
     static constexpr float step = 0.0125f;        // compared charges: from 4 steps up, and the full pull
     static constexpr float fullCharge = 0.9805f;  // where the bar ends
     static constexpr float confidentChance = 0.6f;
+    // PowerAdvice::steady of a line that holds, and of one that holds again
+    // once it did not. Of 294 owner strokes 18 of the 23 drawn over 10 degrees
+    // off were under it, and 19 of the 213 within 2 degrees.
+    static constexpr float holds = 0.65f, holdsAgain = 0.73f;
 
     const PowerAdvice& advise(
         const TableModel& table,
diff --git a/PlatoVision/TableGeometry.cpp b/PlatoVision/TableGeometry.cpp
index c871a07..6724d10 100644
--- a/PlatoVision/TableGeometry.cpp
+++ b/PlatoVision/TableGeometry.cpp
@@ -9,13 +9,14 @@ namespace
 {
     // The felt of every recorded game, and the lines on it where the game
     // turns a ball's center: between the step ends of tracked cue balls that
-    // turned and those that went on (305 owner strokes). The felt is read a
+    // turned and those that went on, fitted with the constants of
+    // GameSimulation.cpp to centers read from the balls' rims. The felt is read a
     // pixel off on some frames; a pixel moves which step turns a ball, so a
     // reading this close is the same table.
     void placeGameLines(TableModel& model, const cv::Rect& felt)
     {
         constexpr float X = 190.0f, Y = 638.0f, W = 698.0f, H = 1360.0f;
-        constexpr float LEFT = 226.45f, RIGHT = 851.05f, TOP = 672.0f, BOTTOM = 1958.2f;
+        constexpr float LEFT = 226.61f, RIGHT = 851.12f, TOP = 672.1f, BOTTOM = 1958.31f;
         const float w = static_cast<float>(felt.width), h = static_cast<float>(felt.height);
         if (std::abs(h / w - H / W) > 0.05f * H / W)
             return;
diff --git a/PlatoVision/TrajectoryPipeline.cpp b/PlatoVision/TrajectoryPipeline.cpp
index 82222bd..9b01df5 100644
--- a/PlatoVision/TrajectoryPipeline.cpp
+++ b/PlatoVision/TrajectoryPipeline.cpp
@@ -582,7 +582,9 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     // depends on it; the aim and the drawn guide never do.
     if (mediaTime)
     {
-        stats.turn = readTurnBadge(frame).owner;
+        const auto reading = readTurnBadge(frame);
+        stats.turn = reading.owner;
+        stats.turnBox = reading.box;
         if (calibration_)
             calibration_->observeTurn(std::chrono::duration<double>(*mediaTime).count(), stats.turn);
     }
@@ -960,7 +962,7 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     stats.aimSteady = aim.stick.valid || cv::norm(aim.end - aim.start) >= 15.0f * refinedCue.radius ||
         (aim.error > 0.0f && aim.error <= 0.1f);
     // Once faint, the struck ball's line turns full only when it clearly holds.
-    struckHolds_ = !stats.powerAdvice.valid || stats.powerAdvice.steady >= (struckHolds_ ? 0.8f : 0.9f);
+    struckHolds_ = !stats.powerAdvice.valid || stats.powerAdvice.steady >= (struckHolds_ ? PowerAdvisor::holds : PowerAdvisor::holdsAgain);
     stats.struckHolds = struckHolds_;
     stats.predictionValid = drawPrediction(frame, stats.tableRect, predictionTable, prediction, stats.aimSteady,
         struckHolds_);
diff --git a/PlatoVision/TrajectoryPipeline.h b/PlatoVision/TrajectoryPipeline.h
index 1b8c2a5..6180b92 100644
--- a/PlatoVision/TrajectoryPipeline.h
+++ b/PlatoVision/TrajectoryPipeline.h
@@ -74,6 +74,7 @@ struct LiveAnalysisStats
     // is read on every frame with a media time and never changes the aim or
     // the drawn guide.
     TurnOwner turn = TurnOwner::Unknown;
+    cv::Rect turnBox{};         // the badge or ring it was read from
     TimedCueMotion motion;
     // The detected aim and the drawn prediction, for offline checks.
     DetectedAim aim;
diff --git a/PlatoVision/TurnIndicator.cpp b/PlatoVision/TurnIndicator.cpp
index f14f9e2..b1182a1 100644
--- a/PlatoVision/TurnIndicator.cpp
+++ b/PlatoVision/TurnIndicator.cpp
@@ -181,3 +181,36 @@ TurnHistory::Verdict TurnHistory::verdict(double until) const
         verdict.owner = TurnOwner::Other;
     return verdict;
 }
+
+bool TurnGate::coveredBadge(double timestamp, const TurnReading& reading) const
+{
+    const int slack = (std::max)(4, badge_.width / 25);
+    return mine_ && reading.owner == TurnOwner::Other && timestamp - last_ <= coveredSeconds &&
+        reading.box.height < badge_.height && std::abs(reading.box.x - badge_.x) <= slack &&
+        std::abs(reading.box.br().x - badge_.br().x) <= slack && std::abs(reading.box.br().y - badge_.br().y) <= slack;
+}
+
+bool TurnGate::observe(double timestamp, const TurnReading& reading)
+{
+    if (!std::isfinite(timestamp))
+        return mine_;
+    // A clock that went back belongs to another stream or replay.
+    if (started_ && timestamp < time_)
+        *this = {};
+    started_ = true;
+    time_ = timestamp;
+    if (reading.owner == TurnOwner::Mine)
+    {
+        badge_ = reading.box;
+        last_ = timestamp;
+        if (seen_++ == 0)
+            since_ = timestamp;
+        mine_ = mine_ || (seen_ >= settleReadings && timestamp - since_ >= settleSeconds);
+    }
+    else if (!coveredBadge(timestamp, reading))
+    {
+        seen_ = 0;
+        mine_ = false;
+    }
+    return mine_;
+}
diff --git a/PlatoVision/TurnIndicator.h b/PlatoVision/TurnIndicator.h
index f306046..4188113 100644
--- a/PlatoVision/TurnIndicator.h
+++ b/PlatoVision/TurnIndicator.h
@@ -14,7 +14,8 @@
 // teammate sits next to the owner on the same side.
 //
 // Read from every frame, before anything is drawn on it. Nothing here feeds
-// the aim or the drawn guide; only what is learned from a shot depends on it.
+// the aim or the drawn guide: what is learned from a shot depends on it, and
+// whether the window shows the helps at all (TurnGate).
 
 #include <opencv2/core.hpp>
 
@@ -66,3 +67,35 @@ public:
 private:
     std::deque<std::pair<double, TurnOwner>> readings_;
 };
+
+// Whether the helps are shown: on the device owner's own turn only. They come
+// once the badge stood for `settleSeconds` (قيم-0031 showed it for two frames
+// while the turn passed) and go with the first reading without it: the phone
+// sends nothing while nothing moves, so a help kept for one more reading could
+// stay. That costs no flicker: of 295,000 live frames of the owner's turn in 24
+// matches one stood alone without the badge, and all other gaps were windows of
+// the game's over the bar, a second and longer.
+class TurnGate
+{
+public:
+    static constexpr double settleSeconds = 0.15;
+    static constexpr int settleReadings = 3;
+    static constexpr double coveredSeconds = 5.0;
+
+    // One analyzed frame, in capture order. True while the turn is the owner's.
+    bool observe(double timestamp, const TurnReading& reading);
+    bool mine() const { return mine_; }
+
+private:
+    // A phone notice over the ring leaves the badge's word where it stood
+    // (قيم-0040, 2.2 s), read as another player's ring.
+    bool coveredBadge(double timestamp, const TurnReading& reading) const;
+
+    bool mine_ = false;
+    bool started_ = false;
+    int seen_ = 0;              // readings in a row with the badge
+    double time_ = 0.0;         // the newest reading
+    double since_ = 0.0;        // the first of this row
+    double last_ = 0.0;         // the newest whole badge, and where it was
+    cv::Rect badge_{};
+};
diff --git a/PlatoVision/main.cpp b/PlatoVision/main.cpp
index 85bfd8b..520f902 100644
--- a/PlatoVision/main.cpp
+++ b/PlatoVision/main.cpp
@@ -20,6 +20,8 @@
 #include <opencv2/opencv.hpp>
 #include "TrajectoryPipeline.h"
 #include "LiveLearning.h"
+#include "LiveView.h"
+#include "TurnIndicator.h"
 #include "TrajectoryValidator.h"
 #include "TrajectoryErrorAnalyzer.h"
 #include "LivePhysicsCalibrator.h"
@@ -120,81 +122,6 @@ static int readTimedScrcpyPacket(AVIOContext* input, AVPacket* packet,
     }
 }
 
-// The live values over the top of one half of the window: the shot, its last
-// rail against the law and what play has taught, and the learning so far. With
-// lines played in the game's own steps nothing is learned: the rail as
-// measured, and the chance of the pot at the charge now held.
-static void drawLivePanel(cv::Mat& half, const LiveLearningView& view, bool gameSteps, const PowerAdvice& advice)
-{
-    const double scale = half.cols / 720.0;
-    const int line = std::max(14, cvRound(30 * scale));
-    const auto percent = [](double v) { return std::to_string(std::lround(100.0 * v)) + "%"; };
-    const auto fixed = [](double v, int digits)
-        {
-            char text[32];
-            std::snprintf(text, sizeof text, "%+.*f", digits, v);
-            return std::string(text);
-        };
-    const auto plain = [](double v, int digits)
-        {
-            char text[32];
-            std::snprintf(text, sizeof text, "%.*f", digits, v);
-            return std::string(text);
-        };
-
-    std::vector<std::pair<std::string, cv::Scalar>> rows;
-    const cv::Scalar white(255, 255, 255), green(120, 230, 120), amber(80, 200, 255), grey(190, 190, 190);
-    rows.push_back({(view.moving ? "Shot " + std::to_string(view.shot) + " moving" : std::string("Aiming"))
-        + "  Power " + (view.power ? percent(*view.power) : std::string("--"))
-        + "  Spin " + fixed(view.spin, 2), white});
-    if (view.moving || view.shot > 0)
-        rows.push_back({"Speed " + plain(view.speed, 2) + " H/s  Travel " + plain(view.travelled, 2)
-            + " H  Rails " + std::to_string(view.contactsThisShot) + (view.afterBall ? "  ball hit" : "")
-            + "  Turn " + turnName(view.turn), white});
-    if (view.lastContact)
-    {
-        const auto& c = *view.lastContact;
-        rows.push_back({"Rail " + std::to_string(c.index + 1) + " " + c.rail + "  in " + plain(c.angleIn, 1)
-            + "  out " + fixed(c.measured, 1) + "  speed kept " + percent(c.speedKept), white});
-        if (gameSteps)
-            ;
-        else if (view.turn != TurnOwner::Mine)
-            rows.push_back({std::string("turn ") + turnName(view.turn) + ": not learned", grey});
-        else if (c.afterBall)
-            rows.push_back({"after a ball: not learned", grey});
-        else if (c.firstRailMissed)
-            rows.push_back({"first rail not seen: not learned", grey});
-        else
-            rows.push_back({"law " + fixed(c.law, 1) + " (" + fixed(c.measured - c.law, 1) + ")  learned "
-                + fixed(c.learned, 1) + " (" + fixed(c.measured - c.learned, 1) + ")",
-                std::abs(c.measured - c.learned) <= std::abs(c.measured - c.law) ? green : amber});
-    }
-    if (gameSteps)
-    {
-        if (!view.moving && advice.valid && advice.current.chance >= 0.0f)
-            rows.push_back({"Pot chance " + percent(advice.current.chance)
-                + (advice.best ? "  best charge " + percent(*advice.best) : std::string()),
-                advice.current.chance >= PowerAdvisor::confidentChance ? green : amber});
-        if (!view.moving && advice.valid)
-            rows.push_back({"Line holds " + percent(advice.steady), advice.steady >= 0.8f ? green : amber});
-        rows.push_back({"Lines: the game's own steps", grey});
-    }
-    else
-        rows.push_back({view.learnedContacts == 0 ? std::string("Learning: waiting for clean rail contacts")
-        : "Learning " + std::to_string(view.learnedContacts) + " rails: law " + plain(view.lawError, 2)
-            + " -> learned " + plain(view.learnedError, 2) + " deg, " + std::to_string(view.activeCells) + " cells",
-        view.learnedError <= view.lawError ? green : amber});
-
-    const int height = line * static_cast<int>(rows.size()) + line / 2;
-    cv::Mat band = half(cv::Rect(0, 0, half.cols, std::min(height, half.rows)));
-    band *= 0.35;
-    const double font = 0.62 * scale;
-    const int thickness = std::max(1, cvRound(1.6 * scale));
-    for (std::size_t i = 0; i < rows.size(); ++i)
-        cv::putText(half, rows[i].first, {cvRound(10 * scale), line * static_cast<int>(i + 1)},
-            cv::FONT_HERSHEY_SIMPLEX, font, rows[i].second, thickness, cv::LINE_AA);
-}
-
 // The size of one half of the window's image area for a frame of `frame`
 // size: the window's current height (790 before it is shown or when it
 // reports none), never larger than the frame, at the frame's aspect.
@@ -217,11 +144,11 @@ static cv::Size displayHalfSize(const char* window, cv::Size frame)
 
 // Independent capture, analysis and UI.
 static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutput = nullptr,
-    const char* recordingPath = nullptr)
+    const char* recordingPath = nullptr, bool myTurnOnly = true)
 {
     using Clock = std::chrono::steady_clock;
-    // One window: the analyzed frame with the drawn lines on the left, the
-    // live frame with nothing drawn on the right, the live values over both.
+    // One window (LiveView.h). The helps are hidden, not skipped, outside the
+    // owner's turn: every frame is analyzed, logged and recorded the same.
     constexpr const char* window = "PlatoVision";
     constexpr const char* url = "tcp://127.0.0.1:27184";
 
@@ -231,6 +158,7 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
         std::uint64_t sequence = 0;
         Clock::time_point received{};
         std::optional<std::chrono::microseconds> mediaTime;
+        bool myTurn = false;    // of an analyzed frame
     };
 
     // Keep timestamps for training even if analysis misses an image. Capture
@@ -576,6 +504,7 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
         cv::resizeWindow(window, 700, 790);
         cv::moveWindow(window, 30, 40);
         std::cout << "Left: lines and live values. Right: the clean game and live values."
+            << (myTurnOnly ? "\nHelps show on your own turn only (T: every turn)." : "\nHelps show on every turn (T: your own turn only).")
             << "\nLines are played in the game's own steps on the recorded table shape; on another shape every clean rail contact teaches the next rebound (R forgets it).\n";
 
         std::unique_ptr<LivePhysicsCalibrator> calibration;
@@ -621,6 +550,7 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
                     LiveShotLearner learner;
                     trajectoryPipeline.setReboundLearning(&learner.rebounds());
                     std::uint64_t lastSequence = 0;
+                    TurnGate turnGate;
                     std::ofstream timing;
                     std::vector<CaptureStamp> stamps;
                     std::uint64_t lastFlush = 0;
@@ -673,6 +603,12 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
                             learner.reset();
                         auto stats = trajectoryPipeline.process(output, source.received, source.mediaTime);
                         learner.observe(stats, source.mediaTime);
+                        // A stream without capture times is not read for the turn.
+                        const TurnReading turn = source.mediaTime ? TurnReading{stats.turn, 0, stats.turnBox}
+                            : readTurnBadge(source.image);
+                        const bool myTurn = turnGate.observe(std::chrono::duration<double>(
+                            source.mediaTime ? std::chrono::duration<double>(*source.mediaTime)
+                            : std::chrono::duration<double>(source.received.time_since_epoch())).count(), turn);
                         double ms = std::chrono::duration<double, std::milli>(
                             Clock::now() - start).count();
 
@@ -721,6 +657,7 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
                             annotated.sequence = source.sequence;
                             annotated.received = source.received;
                             annotated.mediaTime = source.mediaTime;
+                            annotated.myTurn = myTurn;
                             latestStats = stats;
                             latestLearning = learner.view();
                             if (stats.motion.contact)
@@ -747,8 +684,7 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
         std::uint64_t shownLive = 0, shownAnalysis = 0;
         std::optional<double> shownContact;
         std::uint64_t displayCount = 0;
-        cv::Mat scaledLines;
-        std::uint64_t scaledAnalysis = 0;
+        LiveView view;
         std::uint64_t lastDecoded = 0, lastAnalyzed = 0, lastDisplayed = 0;
         std::uint64_t lastPublishedSequence = 0, lastChanged = 0;
         std::optional<std::chrono::microseconds> previousMediaTime;
@@ -779,31 +715,9 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
             // analysis reads.
             if ((live.sequence != shownLive || result.sequence != shownAnalysis) && !live.image.empty())
             {
-                // Both halves are scaled to the height the window shows before
-                // they are joined, instead of joining two full phone frames
-                // (2160 x 2460) and leaving the window to shrink them: on an
-                // idle laptop a displayed frame took 19.3 ms that way and
-                // 15.7 ms this way, with imshow itself 4.0 ms -> 0.3 ms. In
-                // live play the display ran near 27 FPS against analysis near
-                // 38. INTER_AREA keeps one-pixel overlay lines visible; the
-                // analyzed half is scaled once per result.
-                const cv::Size half = displayHalfSize(window, live.image.size());
-                const bool linesMatch = result.image.size() == live.image.size();
-                if (!linesMatch || result.sequence != scaledAnalysis || scaledLines.size() != half)
-                {
-                    cv::resize(linesMatch ? result.image : live.image, scaledLines, half, 0, 0, cv::INTER_AREA);
-                    scaledAnalysis = linesMatch ? result.sequence : 0;
-                }
-                cv::Mat scaledLive;
-                cv::resize(live.image, scaledLive, half, 0, 0, cv::INTER_AREA);
-                cv::Mat view;
-                cv::hconcat(scaledLines, scaledLive, view);
-                auto left = view(cv::Rect(0, 0, half.width, half.height));
-                auto right = view(cv::Rect(half.width, 0, half.width, half.height));
-                drawLivePanel(left, learning, stats.gameSteps, stats.powerAdvice);
-                drawLivePanel(right, learning, stats.gameSteps, stats.powerAdvice);
-                cv::line(view, {half.width, 0}, {half.width, view.rows - 1}, {40, 40, 40}, 2);
-                cv::imshow(window, view);
+                const LiveHelp help{learning, stats.gameSteps, stats.powerAdvice};
+                cv::imshow(window, view.compose(live.image, result.image, result.sequence,
+                    displayHalfSize(window, live.image.size()), !myTurnOnly || result.myTurn ? &help : nullptr));
                 if (live.sequence != shownLive)
                     ++displayCount;
                 shownLive = live.sequence;
@@ -920,6 +834,12 @@ static int runThreadedLivePreview(bool timedScrcpy, const char* calibrationOutpu
                 std::cout << "Match " << matchInRun++ << " of this run ended; its folder is written "
                     "when PlatoVision closes.\n";
             }
+            if (key == 't' || key == 'T')
+            {
+                myTurnOnly = !myTurnOnly;
+                shownLive = shownAnalysis = 0;  // redraw now, also while the phone sends nothing new
+                std::cout << (myTurnOnly ? "Helps on my turn only.\n" : "Helps on every turn.\n");
+            }
             if (key == 'r' || key == 'R')
             {
                 resetLearning = true;
@@ -966,6 +886,7 @@ static void printUsage()
         "  PlatoVision --scrcpy-timed          live preview using scrcpy capture timestamps\n"
         "  PlatoVision --scrcpy-timed --live-calibrate <directory>\n"
         "  Add --record <file.mp4> to a live mode to save the received video without re-encoding.\n"
+        "  Add --all-turns to a live mode to show the helps on every turn, not only your own (key T).\n"
         "  PlatoVision --validate-trajectories predicted.csv observed.csv"
         " [max_endpoint_error_px max_direction_error_deg]\n"
         "  PlatoVision --analyze-cue-replays replay.csv [--live-profile path]\n"
@@ -1052,6 +973,7 @@ int main(int argc, char* argv[])
     bool timed = false, valid = true;
     const char* calibrationOutput = nullptr;
     const char* recordingPath = nullptr;
+    bool myTurnOnly = true;
     for (int i = 1; i < argc; ++i)
     {
         const std::string_view option = argv[i];
@@ -1061,12 +983,14 @@ int main(int argc, char* argv[])
             calibrationOutput = argv[++i];
         else if (option == "--record" && i + 1 < argc)
             recordingPath = argv[++i];
+        else if (option == "--all-turns")
+            myTurnOnly = false;
         else
             valid = false;
     }
     // Calibration needs the capture timestamps.
     if (valid && (timed || !calibrationOutput))
-        return runThreadedLivePreview(timed, calibrationOutput, recordingPath);
+        return runThreadedLivePreview(timed, calibrationOutput, recordingPath, myTurnOnly);
 
     printUsage();
     return command == "--help" || command == "-h" ? 0 : 2;
diff --git a/tests/GameSimulationTests.cpp b/tests/GameSimulationTests.cpp
index ce6e1ff..db861d3 100644
--- a/tests/GameSimulationTests.cpp
+++ b/tests/GameSimulationTests.cpp
@@ -13,17 +13,6 @@
 
 namespace
 {
-    TableModel recordedTable(cv::Rect felt = {190, 638, 698, 1360})
-    {
-        const float s = felt.height / 1360.0f, x = static_cast<float>(felt.x) - 190.0f * s, y = felt.y - 638.0f * s;
-        std::vector<DetectedPocket> pockets;
-        for (const auto& p : std::vector<cv::Vec3f>{{199.43f, 644.34f, 40.83f}, {878.00f, 644.35f, 40.84f},
-                {199.45f, 1988.26f, 40.78f}, {878.03f, 1988.29f, 40.86f}, {180.65f, 1316.22f, 34.76f},
-                {896.82f, 1316.15f, 34.85f}})
-            pockets.push_back({{x + p[0] * s, y + p[1] * s}, p[2] * s, 1.0f});
-        return TableGeometry{}.build(felt, pockets, 20.4f * s);
-    }
-
     DetectedBall ballAt(float x, float y, bool cue = false, float radius = 20.4f)
     {
         DetectedBall ball;
@@ -84,10 +73,10 @@ TEST(game_three_rails_with_side_spin_follow_the_tracked_ball)
         cv::Point2f left;
     };
     const std::vector<Recorded> strokes{
-        {"0019 762.42 s", {354.87f, 1864.10f}, {-135.73f, 27.61f}, {708.5f, 1689.5f}, 0.9805f, -0.5788f, -0.0047f,
+        {"0019 762.42 s", {355.64f, 1864.46f}, {-0.97980f, 0.19998f}, {707.98f, 1689.02f}, 0.9805f, -0.5788f, -0.0047f,
             {{209.1f, 1894.0f}, {383.8f, 1950.8f}, {556.2f, 1876.0f}, {718.4f, 1805.4f}, {823.6f, 1728.0f}, {747.5f, 1684.4f}},
             {-0.8911f, 0.4539f}},
-        {"0040 267.00 s", {662.89f, 1285.28f}, {193.79f, 252.04f}, {694.5f, 1034.5f}, 0.9805f, 0.6011f, -0.0079f,
+        {"0040 267.00 s", {662.65f, 1285.36f}, {0.60993f, 0.79246f}, {693.93f, 1035.58f}, 0.9805f, 0.6011f, -0.0079f,
             {{803.0f, 1609.7f}, {615.3f, 1868.7f}, {278.7f, 1659.6f}, {313.2f, 1492.0f}, {556.9f, 1208.8f}, {666.9f, 1080.4f}},
             {0.4232f, -0.9060f}},
         {"0024 673.70 s", {469.17f, 1589.98f}, {387.01f, 192.35f}, {448.5f, 1522.5f}, 0.7134f, 0.6007f, -0.0079f,
@@ -188,13 +177,13 @@ TEST(game_pocket_mouths_are_as_wide_as_the_tracked_balls_found_them)
 {
     struct Crossing { cv::Point2f at, way; bool in; };
     const std::vector<Crossing> crossings{
-        {{226.4f, 701.9f}, {-0.39f, -0.92f}, true},     // 58 px down the left rail from the top left pocket
-        {{851.0f, 700.8f}, {0.44f, -0.90f}, true},      // 56 px
-        {{226.4f, 711.0f}, {-0.16f, -0.987f}, true},    // 67 px, steep along the rail
-        {{851.0f, 716.0f}, {0.67f, -0.74f}, false},     // 72 px
-        {{226.4f, 1281.0f}, {-0.966f, 0.26f}, true},    // the side pocket, 35 px before its center
-        {{226.4f, 1362.2f}, {-0.997f, 0.08f}, false},   // 46 px after it
-        {{851.0f, 1356.3f}, {1.0f, 0.0f}, false}};      // 40 px after it, square on
+        {{226.56f, 701.9f}, {-0.39f, -0.92f}, true},     // 58 px down the left rail from the top left pocket
+        {{851.07f, 700.8f}, {0.44f, -0.90f}, true},      // 56 px
+        {{226.56f, 711.0f}, {-0.16f, -0.987f}, true},    // 67 px, steep along the rail
+        {{851.07f, 716.0f}, {0.67f, -0.74f}, false},     // 72 px
+        {{226.56f, 1281.0f}, {-0.966f, 0.26f}, true},    // the side pocket, 35 px before its center
+        {{226.56f, 1362.2f}, {-0.997f, 0.08f}, false},   // 46 px after it
+        {{851.07f, 1356.3f}, {1.0f, 0.0f}, false}};      // 40 px after it, square on
     for (const auto& c : crossings)
     {
         const cv::Point2f way = c.way * (1.0f / static_cast<float>(cv::norm(c.way)));
@@ -255,6 +244,31 @@ TEST(game_path_stops_at_a_third_ball)
     CHECK_NEAR(r.objectPath.back().end.y, 1230.0, 18.0);
 }
 
+// The dial's marker at its edge is one spin, however it is read: 105 of 121
+// owner strokes with side spin, read from 0.585 to 0.597 from the middle.
+TEST(game_dial_at_its_edge_gives_one_spin)
+{
+    const auto table = recordedTable();
+    for (const float sign : {1.0f, -1.0f})
+    {
+        // The same stroke to either side of the table.
+        const auto across = [&](float x) { return 538.86f + sign * (x - 538.86f); };
+        const std::vector<DetectedBall> balls{ballAt(across(662.89f), 1285.28f, true), ballAt(across(250.0f), 1034.5f)};
+        const auto end = [&](float side, float up)
+        {
+            return GameSimulation::play(table, balls, 0, {sign * 0.6095f, 0.7928f}, 0.9805f, 0.0105f + sign * side,
+                up - 0.0068f, 4).cue.events.back().position;
+        };
+        const cv::Point2f edge = end(0.590f, 0.0f);
+        for (const float read : {0.585f, 0.597f})
+            CHECK_NEAR(cv::norm(end(read, 0.0f) - edge), 0.0, 0.01);
+        // Short of the edge the marker counts as read, and off the level only
+        // the level part of it is side spin.
+        CHECK(cv::norm(end(0.55f, 0.0f) - edge) > 1.0);
+        CHECK(cv::norm(end(0.50f, 0.313f) - edge) > 1.0);
+    }
+}
+
 TEST(game_lines_hold_when_the_felt_is_read_a_pixel_off)
 {
     const auto a = recordedTable().gameLines, b = recordedTable({191, 637, 697, 1361}).gameLines;
diff --git a/tests/LiveViewTests.cpp b/tests/LiveViewTests.cpp
new file mode 100644
index 0000000..f10eb63
--- /dev/null
+++ b/tests/LiveViewTests.cpp
@@ -0,0 +1,82 @@
+#include "Test.h"
+
+#include "LiveView.h"
+
+#include <opencv2/imgproc.hpp>
+
+namespace
+{
+    cv::Mat game(int seed)
+    {
+        cv::Mat frame(2460, 1080, CV_8UC3);
+        cv::RNG noise(seed);
+        noise.fill(frame, cv::RNG::UNIFORM, 0, 255);
+        cv::GaussianBlur(frame, frame, {15, 15}, 0.0);
+        return frame;
+    }
+
+    bool same(const cv::Mat& a, const cv::Mat& b)
+    {
+        return a.size() == b.size() && a.type() == b.type() && cv::norm(a, b, cv::NORM_INF) == 0.0;
+    }
+}
+
+TEST(outside_my_turn_the_window_is_the_game_and_nothing_else)
+{
+    const cv::Mat live = game(1);
+    cv::Mat analyzed = game(2);
+    cv::line(analyzed, {200, 900}, {800, 1500}, {255, 255, 255}, 6);
+    const cv::Size half(347, 790);
+    cv::Mat plain;
+    cv::resize(live, plain, half, 0, 0, cv::INTER_AREA);
+
+    LiveView view;
+    const LiveLearningView learning;
+    const PowerAdvice advice;
+    const LiveHelp help{learning, true, advice};
+    for (int i = 0; i < 2; ++i)
+    {
+        // With help: the lines on the left, the values over both halves.
+        const cv::Mat helped = view.compose(live, analyzed, 7, half, &help);
+        CHECK(helped.size() == cv::Size(2 * half.width, half.height));
+        CHECK(!same(helped(cv::Rect({0, 0}, half)), plain));
+        CHECK(!same(helped(cv::Rect({half.width, 0}, half)), plain));
+
+        // Without: the same game twice, to the pixel.
+        const cv::Mat clean = view.compose(live, analyzed, 7, half, nullptr);
+        CHECK(same(clean(cv::Rect({0, 0}, half)), plain));
+        CHECK(same(clean(cv::Rect({half.width, 0}, half)), plain));
+    }
+}
+
+TEST(the_window_draws_on_neither_frame_it_is_given)
+{
+    const cv::Mat live = game(1), analyzed = game(2);
+    const cv::Mat liveBefore = live.clone(), analyzedBefore = analyzed.clone();
+    LiveView view;
+    const LiveLearningView learning;
+    const PowerAdvice advice;
+    const LiveHelp help{learning, true, advice};
+    view.compose(live, analyzed, 1, live.size(), &help);
+    view.compose(live, analyzed, 1, live.size(), nullptr);
+    CHECK(same(live, liveBefore));
+    CHECK(same(analyzed, analyzedBefore));
+}
+
+TEST(the_window_shows_the_newest_analyzed_frame)
+{
+    const cv::Mat live = game(1), first = game(2), second = game(3);
+    const cv::Size half(347, 790);
+    LiveView view;
+    const LiveLearningView learning;
+    const PowerAdvice advice;
+    const LiveHelp help{learning, true, advice};
+    const cv::Rect table(0, 400, half.width - 4, 300);     // left of the line between the halves
+    const cv::Mat a = view.compose(live, first, 1, half, &help)(table).clone();
+    const cv::Mat b = view.compose(live, second, 2, half, &help)(table).clone();
+    CHECK(!same(a, b));
+    // Before the first analysis the live frame stands in.
+    cv::Mat plain;
+    cv::resize(live, plain, half, 0, 0, cv::INTER_AREA);
+    CHECK(same(LiveView().compose(live, cv::Mat(), 0, half, &help)(table), plain(table)));
+}
diff --git a/tests/PowerAdvisorTests.cpp b/tests/PowerAdvisorTests.cpp
index 60b5381..27088b0 100644
--- a/tests/PowerAdvisorTests.cpp
+++ b/tests/PowerAdvisorTests.cpp
@@ -289,10 +289,27 @@ TEST(power_advice_tells_a_line_that_holds_from_one_the_next_step_turns)
         least = (std::min)(least, advice.steady);
         withoutPocket = withoutPocket || advice.adjustAim;
     }
-    CHECK(least < 0.8f);
+    CHECK(least < PowerAdvisor::holds);
     CHECK(withoutPocket);
 }
 
+// قيم-0048, stroke 15: full pull, two rails. A launch 0.3 % apart sends the
+// struck ball another way; the line drawn was 7 degrees off.
+// قيم-0015, 599.59 s: full pull, side spin, three rails, and nothing moves it.
+TEST(power_advice_marks_a_full_pull_that_hangs_on_one_step)
+{
+    const auto table = recordedTable();
+    PowerAdvisor advisor;
+    const cv::Point2f sensitive(578.82f, 876.68f), safe(234.28f, 791.89f);
+    CHECK(advisor.advise(table, {ball(sensitive, true), ball({843.3f, 1117.78f}), ball({429.8f, 1186.8f}),
+        ball({602.06f, 1001.55f}), ball({627.06f, 751.1f}), ball({374.02f, 1616.49f}), ball({675.3f, 703.57f}),
+        ball({230.67f, 974.43f}), ball({787.01f, 1370.42f})}, aimAlong(sensitive, {-0.823915f, -0.566714f}),
+        PowerAdvisor::fullCharge, nullptr, 0.0091f, nullptr, -0.0063f).steady < PowerAdvisor::holds);
+    CHECK(advisor.advise(table, {ball(safe, true), ball({515.89f, 907.38f})},
+        aimAlong(safe, {0.998381f, -0.056875f}), PowerAdvisor::fullCharge, nullptr, -0.5803f, nullptr, -0.0047f).steady
+        >= PowerAdvisor::holdsAgain);
+}
+
 TEST(power_advice_after_a_rail_holds_when_the_aim_and_the_charge_slip)
 {
     const auto table = referenceTable();
diff --git a/tests/TestTable.h b/tests/TestTable.h
index ccf21fd..36b03f3 100644
--- a/tests/TestTable.h
+++ b/tests/TestTable.h
@@ -1,5 +1,6 @@
 #pragma once
 
+#include "TableGeometry.h"
 #include "PocketDetector.h"
 
 #include <opencv2/opencv.hpp>
@@ -95,3 +96,15 @@ namespace testing
         return scene;
     }
 }
+
+// The felt and pockets of every recorded game.
+inline TableModel recordedTable(cv::Rect felt = {190, 638, 698, 1360})
+{
+    const float s = felt.height / 1360.0f, x = static_cast<float>(felt.x) - 190.0f * s, y = felt.y - 638.0f * s;
+    std::vector<DetectedPocket> pockets;
+    for (const auto& p : std::vector<cv::Vec3f>{{199.43f, 644.34f, 40.83f}, {878.00f, 644.35f, 40.84f},
+            {199.45f, 1988.26f, 40.78f}, {878.03f, 1988.29f, 40.86f}, {180.65f, 1316.22f, 34.76f},
+            {896.82f, 1316.15f, 34.85f}})
+        pockets.push_back({{x + p[0] * s, y + p[1] * s}, p[2] * s, 1.0f});
+    return TableGeometry{}.build(felt, pockets, 20.4f * s);
+}
diff --git a/tests/TurnIndicatorTests.cpp b/tests/TurnIndicatorTests.cpp
index 9eb09c5..530a6df 100644
--- a/tests/TurnIndicatorTests.cpp
+++ b/tests/TurnIndicatorTests.cpp
@@ -431,3 +431,106 @@ TEST(live_learning_learns_only_from_the_owners_shots)
     CHECK(contactsLearned(TurnOwner::Other) == 0);
     CHECK(contactsLearned(TurnOwner::Unknown) == 0);
 }
+
+namespace
+{
+    // The badge of a 1v1 match and the opponent's ring, as read from recorded frames.
+    const TurnReading myBadge{TurnOwner::Mine, 13400, {628, 130, 195, 168}};
+    const TurnReading otherRing{TurnOwner::Other, 4200, {290, 130, 118, 118}};
+    const TurnReading noRing{};
+
+    // Frames every 25 ms, as live analysis gives them. The last answer.
+    bool feed(TurnGate& gate, double& time, int frames, const TurnReading& reading)
+    {
+        bool shown = false;
+        for (int i = 0; i < frames; ++i)
+            shown = gate.observe(time += 0.025, reading);
+        return shown;
+    }
+}
+
+TEST(help_shows_on_my_turn_only)
+{
+    TurnGate gate;
+    double time = 10.0;
+    CHECK(!gate.mine());
+    CHECK(!feed(gate, time, 40, noRing));
+    CHECK(!feed(gate, time, 40, otherRing));
+    CHECK(feed(gate, time, 40, myBadge));
+    CHECK(gate.mine());
+    CHECK(!feed(gate, time, 3, otherRing));
+    CHECK(!gate.mine());
+}
+
+TEST(help_stays_away_until_my_turn_is_sure)
+{
+    // قيم-0031 at 409.69 s: two frames of the badge while the turn passed.
+    TurnGate gate;
+    double time = 10.0;
+    feed(gate, time, 20, otherRing);
+    CHECK(!feed(gate, time, 2, myBadge));
+    CHECK(!feed(gate, time, 20, otherRing));
+    // And it comes within a fifth of a second once the badge stands.
+    CHECK(feed(gate, time, 8, myBadge));
+}
+
+TEST(help_goes_with_the_first_reading_without_my_badge)
+{
+    // The phone sends nothing while nothing moves: a help kept for one more
+    // reading could stay for as long as the other player thinks.
+    for (const auto& reading : {otherRing, noRing})
+    {
+        TurnGate gate;
+        double time = 10.0;
+        CHECK(feed(gate, time, 40, myBadge));
+        CHECK(!feed(gate, time, 1, reading));
+        CHECK(!gate.mine());
+        // And it has to settle again.
+        CHECK(!feed(gate, time, 2, myBadge));
+        CHECK(feed(gate, time, 8, myBadge));
+    }
+}
+
+TEST(help_hides_at_once_when_the_stream_stood_still_and_the_turn_passed)
+{
+    // The phone sends no frames while nothing moves: what stood before says
+    // nothing about the first frame after.
+    TurnGate gate;
+    double time = 10.0;
+    feed(gate, time, 40, myBadge);
+    time += 3.0;
+    CHECK(!feed(gate, time, 1, otherRing));
+    feed(gate, time, 40, myBadge);
+    time += 3.0;
+    CHECK(feed(gate, time, 1, myBadge));
+}
+
+TEST(a_phone_notice_over_the_ring_leaves_my_turn)
+{
+    // قيم-0040 at 421.8 s: a notice covered the ring for 2.2 s and left the
+    // badge's word under it, read as another player's ring.
+    TurnGate gate;
+    double time = 10.0;
+    feed(gate, time, 40, myBadge);
+    const TurnReading word{TurnOwner::Other, 9000, {628, 238, 195, 60}};
+    CHECK(feed(gate, time, 90, word));
+    CHECK(feed(gate, time, 10, myBadge));
+    CHECK(!feed(gate, time, 3, otherRing));
+    // The same part is nobody's turn where my badge was not seen before it.
+    TurnGate fresh;
+    CHECK(!feed(fresh, time, 90, word));
+    // Nor for longer than a notice stays.
+    TurnGate stuck;
+    CHECK(feed(stuck, time, 40, myBadge));
+    CHECK(!feed(stuck, time, 400, word));
+}
+
+TEST(a_clock_that_goes_back_starts_the_turn_anew)
+{
+    TurnGate gate;
+    double time = 10.0;
+    feed(gate, time, 40, myBadge);
+    time = 1.0;
+    CHECK(!feed(gate, time, 1, myBadge));
+    CHECK(feed(gate, time, 40, myBadge));
+}
diff --git a/tools/Start-LivePhysicsCalibration.ps1 b/tools/Start-LivePhysicsCalibration.ps1
index bcd396e..4d16e9a 100644
--- a/tools/Start-LivePhysicsCalibration.ps1
+++ b/tools/Start-LivePhysicsCalibration.ps1
@@ -2,7 +2,9 @@ param(
     [string]$Python = "python.exe",
     [string]$Engine = "x64\Release\PlatoVision.exe",
     # Also save the phone video to recordings\<date>_<time>.mp4.
-    [switch]$Record
+    [switch]$Record,
+    # Show the helps on every turn, not only on your own.
+    [switch]$AllTurns
 )
 
 $ErrorActionPreference = "Stop"
@@ -65,6 +67,9 @@ try {
             $recording = Join-Path "recordings" ("{0:yyyy-MM-dd_HH-mm-ss}.mp4" -f (Get-Date))
             $engineArguments += @("--record", $recording)
         }
+        if ($AllTurns) {
+            $engineArguments += "--all-turns"
+        }
         & $enginePath @engineArguments
         $engineResult = $LASTEXITCODE
     }
diff --git a/tools/shot_diagnosis.py b/tools/shot_diagnosis.py
index 3c9fade..46a3a03 100644
--- a/tools/shot_diagnosis.py
+++ b/tools/shot_diagnosis.py
@@ -44,7 +44,7 @@ AIMS = (0.0, 0.03, -0.03, 0.06, -0.06, 0.1, -0.1, 0.15, -0.15, 0.2, -0.2, 0.3, -
 CHARGES = (0.0, 0.15, -0.15, 0.3, -0.3, 0.5, -0.5, 0.8, -0.8, 1.2, -1.2, 2.0, -2.0)
 POCKETS = [(199.43, 644.34), (878.00, 644.35), (199.45, 1988.26), (878.03, 1988.29), (180.65, 1316.22), (896.82, 1316.15)]
 FELT = (190, 638, 698, 1360)
-LINES = (226.45, 851.05, 672.0, 1958.2)   # left, right, top, bottom
+LINES = (226.61, 851.12, 672.1, 1958.31)  # left, right, top, bottom
 KINDS = {0: "start", 1: "ball", 2: "wall", 3: "pocket", 4: "rest", 5: "bend"}
 CUTS = ("كاملة <15°", "متوسطة 15-45°", "رفيعة 45-65°", "رفيعة جدًا >65°", ml.UNKNOWN)
 CAUSES = {
@@ -395,14 +395,14 @@ def measure(line, seen):
 # ---- the engine ----
 
 def launch_speed(p):
-    return -0.991 + 26.883 * p + 0.528 * p * (1.0 - p)      # GameSimulation::launchStep
+    return -0.991 + 26.856 * p + 0.581 * p * (1.0 - p)      # GameSimulation::launchStep
 
 
 def moved_charge(p, percent):
     """The charge whose launch speed is `percent` more."""
     if percent == 0.0:
         return p
-    return p + launch_speed(p) * percent / 100.0 / (26.883 + 0.528 * (1.0 - 2.0 * p))
+    return p + launch_speed(p) * percent / 100.0 / (26.856 + 0.581 * (1.0 - 2.0 * p))
 
 
 def parse_legs(text):
```

