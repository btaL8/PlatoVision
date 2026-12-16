[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# Final review of the change that follows your analysis of 0049

You are in the same thread. Read-only. Please answer in Arabic. Everything needed is attached: do not explore the
repository beyond the files named here (PlatoVision/PreciseAim.cpp/.h, TrajectoryPipeline.cpp `readPrecisely` and
`placeBall`, tools/shot_diagnosis.py), and do not run heavy commands.

## What was decided after your analysis
- Agreed with you: the aim reading is the first cause; no law constant (friction, restitution, speed) is touched.
- Done as you proposed: a weighted sub-pixel fusion of ring, guide line and stick. Measured first: the game draws the
  ring at its true sub-pixel place (ring at the right rail reads x = 851.02-851.10 in every match), the guide line's
  ends are snapped to whole pixels (up to 0.4 deg on a short guide), the stick has the exact angle.
  sigma: ring 11.5/L deg, guide 24/L deg, stick hypot(0.025, 9/span) deg; a reading more than 3.5 sigma off is dropped.
- Where we differed: you allowed 0.4 px for the centers. Measured on direct strokes, better centers and the touch
  distance the ring itself shows (38.957 px from the ball aimed at, 47 strokes; the scan of matches before 0048 is
  flat-best at 38.8-38.96) bring the median from 0.40 to 0.26 deg. So centers are read from the balls' dark rims and
  the touch distance is now 38.957 (was 39.112 swept, 39.16 at a step's end).
- Constants estimated separately in independent groups of matches agree: cue center y offset 0.171 (matches <20),
  0.169 (20-39), 0.172 (40-47), 0.062±0.057 (48-49); x not different from 0.
- Found while checking "another ball": felt beside the ring, felt between the stick and a ball, and shading in the
  cushion were read as balls (0049 #6, 0048 #15 and others). Three geometric rules remove them.
- Rejected after measuring: refit of the speed law; charge from the stick's tip (same information); shifting the
  top/bottom lines 0.17 px (no change); drawing the medoid of 25 runs within the reading errors (no gain).
- Diagnosis tool: lost track is "not measured" instead of "another ball", interpolated quantiles, the last two
  readings count, readings after the touch dropped, the engine plays from the ball center the line was drawn with,
  0039 is skipped before its file is opened.

## What I want from you
1. Errors in the new C++ (attached diff): geometry, signs, robustness (what happens on another phone's table size,
   a ball under the guide, a wrong ring, a slowly turned aim, ball-in-hand), lifetime/ordering, holding rules.
2. Is the evidence enough to adopt? Weak points of the comparison, in-sample risk, what must be said as unverified.
   0048 alone: median 1.59 -> 1.92 deg and <=2 deg 5 -> 4 of 8 while the other ball goes 1 -> 0.
3. Cases where the change can make live play worse.
4. Errors in the diagnosis diff.
5. What you would do next for the strokes left (step edges from 0.15-0.2 % launch-speed scatter, 3+ rails).
Rank findings by severity with file and line. Say clearly: adopt, adopt after fixes, or reject.

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-16b\astra2\engine.diff

```
diff --git a/CMakeLists.txt b/CMakeLists.txt
index b8fbbe6..d551b48 100644
--- a/CMakeLists.txt
+++ b/CMakeLists.txt
@@ -28,6 +28,7 @@ set(PLATOVISION_SOURCES
     PlatoVision/PhysicsEngine.cpp
     PlatoVision/PocketDetector.cpp
     PlatoVision/PowerAdvisor.cpp
+    PlatoVision/PreciseAim.cpp
     PlatoVision/ReboundCalibration.cpp
     PlatoVision/ShotCoverage.cpp
     PlatoVision/SpinIndicator.cpp
@@ -141,7 +142,8 @@ if(PLATOVISION_BUILD_TESTS)
     add_executable(platovision_tests tests/main.cpp tests/PhysicsTests.cpp tests/VisionTests.cpp
         tests/SpinIndicatorTests.cpp tests/LiveRecorderTests.cpp
         tests/ShotCoverageTests.cpp tests/BallPhysicsTests.cpp tests/MatchLogTests.cpp
-        tests/TurnIndicatorTests.cpp tests/PowerAdvisorTests.cpp tests/GameSimulationTests.cpp)
+        tests/TurnIndicatorTests.cpp tests/PowerAdvisorTests.cpp tests/GameSimulationTests.cpp
+        tests/PreciseAimTests.cpp)
     target_link_libraries(platovision_tests PRIVATE platovision_core)
     add_test(NAME platovision_tests COMMAND platovision_tests)
 
diff --git a/PlatoVision/AimDetector.h b/PlatoVision/AimDetector.h
index 246ac47..997f980 100644
--- a/PlatoVision/AimDetector.h
+++ b/PlatoVision/AimDetector.h
@@ -46,6 +46,10 @@ struct DetectedAim
 
     // The cue stick that steadied `direction`; invalid when the guide alone set it.
     CueStickAxis stick;
+
+    // What `direction` is expected to miss by, in degrees, when it was read to
+    // a fraction of a pixel (PreciseAim.h); 0 when it was not.
+    float error = 0.0f;
 };
 
 class AimDetector
diff --git a/PlatoVision/GameSimulation.cpp b/PlatoVision/GameSimulation.cpp
index 7a8542f..2696008 100644
--- a/PlatoVision/GameSimulation.cpp
+++ b/PlatoVision/GameSimulation.cpp
@@ -20,8 +20,10 @@ namespace
     constexpr double DIAL_ZERO = 0.0105;
     constexpr double DIAL_NOISE = 0.025, DIAL_EASE = 0.055;
     constexpr double BALL_RESTITUTION = 0.992;
-    constexpr double TOUCH_SWEPT = 39.112;       // centers at the touch, straight from the stroke
-    constexpr double TOUCH_STEP = 39.16;         // centers closer than this at a step's end
+    // Centers at the touch. The game's own ring stands this far from the ball
+    // aimed at (47 strokes), and the struck balls of 53 straight strokes leave
+    // closest to their tracks at 38.8-38.96.
+    constexpr double TOUCH = 38.957;
     constexpr double STRAIGHT_GAIN = 0.00771;    // a stroke whose first event is a ball starts this much faster
     // Follow and draw push the ball along the stroke's line at every step, on
     // the same line after a rail: the path bends. From 15 strokes only.
@@ -136,7 +138,7 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
         for (const auto& pocket : table.pockets)
         {
             const double mouth = (isSide(pocket) ? SIDE_MOUTH : CORNER_MOUTH) * scale;
-            if (std::abs(cv::Point2d(pocket.center).dot(line.normal) - line.offset) < 2.0 * TOUCH_STEP * scale)
+            if (std::abs(cv::Point2d(pocket.center).dot(line.normal) - line.offset) < 2.0 * TOUCH * scale)
                 line.mouths.emplace_back((upright ? pocket.center.y : pocket.center.x) - mouth,
                     (upright ? pocket.center.y : pocket.center.x) + mouth);
         }
@@ -156,7 +158,7 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
         {
             const double behind = line.offset - at.dot(line.normal) - RESTS_BEHIND * scale;
             const double along = line.normal.x != 0.0 ? at.y : at.x;
-            if (behind > 0.0 && behind <= 0.5 * TOUCH_STEP * scale && onCushion(line, along))
+            if (behind > 0.0 && behind <= 0.5 * TOUCH * scale && onCushion(line, along))
                 at += line.normal * behind;
         }
         return at;
@@ -182,7 +184,7 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
     }
     for (std::size_t i = 0; i < balls.size(); ++i)
         if (static_cast<int>(i) != cueIndex && balls[i].radius > 0.0f)
-            if (const auto touch = reach(cue.at, way * (2.0 * (field.width + field.height)), resting[i], TOUCH_SWEPT * scale))
+            if (const auto touch = reach(cue.at, way * (2.0 * (field.width + field.height)), resting[i], TOUCH * scale))
                 stroke.straight = stroke.straight || *touch * 2.0 * (field.width + field.height) < toRail;
 
     const double launch = launchStep(charge) * scale * (stroke.straight ? 1.0 + STRAIGHT_GAIN : 1.0);
@@ -282,14 +284,14 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
                 if (static_cast<int>(i) != cueIndex && static_cast<int>(i) != struck && balls[i].radius > 0.0f)
                 {
                     const cv::Point2d line = resting[i] - ball->at;
-                    const double reachable = room + TOUCH_STEP * scale;
+                    const double reachable = room + TOUCH * scale;
                     if (std::abs(line.x) < reachable && std::abs(line.y) < reachable)
-                        room = (std::min)(room, cv::norm(line) - TOUCH_STEP * scale);
+                        room = (std::min)(room, cv::norm(line) - TOUCH * scale);
                 }
             least = (std::min)(least, room / cv::norm(ball->step));
         }
         if (struck >= 0 && (cue.moving || object.moving))
-            least = (std::min)(least, (cv::norm(object.at - cue.at) - TOUCH_STEP * scale) /
+            least = (std::min)(least, (cv::norm(object.at - cue.at) - TOUCH * scale) /
                 ((cue.moving ? cv::norm(cue.step) : 0.0) + (object.moving ? cv::norm(object.step) : 0.0)));
         return static_cast<int>(std::floor((std::max)(0.0, least)));
     };
@@ -311,7 +313,7 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
                 std::optional<std::pair<double, int>> first;
                 for (int i = 0; i < static_cast<int>(balls.size()); ++i)
                     if (i != cueIndex && balls[i].radius > 0.0f)
-                        if (const auto share = reach(cue.at, cue.step, resting[i], TOUCH_SWEPT * scale))
+                        if (const auto share = reach(cue.at, cue.step, resting[i], TOUCH * scale))
                             if (!first || *share < first->first)
                                 first = std::pair{*share, i};
                 if (first && (!pocket || first->first < pocket->first))
@@ -343,7 +345,7 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
         if (cue.moving && struck < 0)
         {
             int nearest = -1;
-            double least = TOUCH_STEP * scale;
+            double least = TOUCH * scale;
             for (int i = 0; i < static_cast<int>(balls.size()); ++i)
                 if (i != cueIndex && balls[i].radius > 0.0f)
                 {
@@ -363,12 +365,12 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
                     {
                         const cv::Point2d line = resting[i] - ball->at;
                         const double gap = cv::norm(line);
-                        if (gap < TOUCH_STEP * scale && line.dot(ball->step) > 0.0)
+                        if (gap < TOUCH * scale && line.dot(ball->step) > 0.0)
                             finish(*ball, CollisionType::Ball, -unit(line), i, step);
                     }
             // The two can meet again, off a rail.
             const cv::Point2d line = object.at - cue.at;
-            if (!cue.done && !object.done && cv::norm(line) < TOUCH_STEP * scale &&
+            if (!cue.done && !object.done && cv::norm(line) < TOUCH * scale &&
                 (cue.step - object.step).dot(line) > 0.0 && step > stroke.cue.events.back().step + 1)
             {
                 finish(cue, CollisionType::Ball, -unit(line), struck, step);
@@ -390,7 +392,7 @@ GameSimulation::Stroke GameSimulation::play(const TableModel& table, const std::
                 {
                     // A pocket's mouth: into the pocket, or the path ends
                     // there. What the jaws do with the ball is not known.
-                    const cv::Point2d on = unit(ball->step) * (4.0 * TOUCH_STEP * scale);
+                    const cv::Point2d on = unit(ball->step) * (4.0 * TOUCH * scale);
                     int into = -1;
                     for (int i = 0; i < static_cast<int>(table.pockets.size()) && into < 0; ++i)
                         if (reach(ball->at, on, table.pockets[i].center, (isSide(table.pockets[i]) ? SIDE_REACH : CORNER_REACH) * scale))
diff --git a/PlatoVision/PlatoVision.vcxproj b/PlatoVision/PlatoVision.vcxproj
index b02235a..1ab9ac7 100644
--- a/PlatoVision/PlatoVision.vcxproj
+++ b/PlatoVision/PlatoVision.vcxproj
@@ -153,6 +153,7 @@
     <ClCompile Include="VideoReplay.cpp" />
     <ClCompile Include="TrajectoryPipeline.cpp" />
     <ClCompile Include="GameSimulation.cpp" />
+    <ClCompile Include="PreciseAim.cpp" />
     <ClCompile Include="StrokePredictions.cpp" />
     <ClCompile Include="PhysicsEngine.cpp" />
     <ClCompile Include="AimDetector.cpp" />
@@ -189,6 +190,7 @@
     <ClInclude Include="VideoReplay.h" />
     <ClInclude Include="TrajectoryPipeline.h" />
     <ClInclude Include="GameSimulation.h" />
+    <ClInclude Include="PreciseAim.h" />
     <ClInclude Include="StrokePredictions.h" />
     <ClInclude Include="PhysicsEngine.h" />
     <ClInclude Include="PocketDetector.h" />
diff --git a/PlatoVision/PlatoVision.vcxproj.filters b/PlatoVision/PlatoVision.vcxproj.filters
index 61df10c..40d9802 100644
--- a/PlatoVision/PlatoVision.vcxproj.filters
+++ b/PlatoVision/PlatoVision.vcxproj.filters
@@ -87,6 +87,9 @@
     <ClCompile Include="GameSimulation.cpp">
       <Filter>Source Files</Filter>
     </ClCompile>
+    <ClCompile Include="PreciseAim.cpp">
+      <Filter>Source Files</Filter>
+    </ClCompile>
     <ClCompile Include="StrokePredictions.cpp">
       <Filter>Source Files</Filter>
     </ClCompile>
@@ -152,6 +155,9 @@
     <ClInclude Include="GameSimulation.h">
       <Filter>Header Files</Filter>
     </ClInclude>
+    <ClInclude Include="PreciseAim.h">
+      <Filter>Header Files</Filter>
+    </ClInclude>
     <ClInclude Include="StrokePredictions.h">
       <Filter>Header Files</Filter>
     </ClInclude>
diff --git a/PlatoVision/PreciseAim.cpp b/PlatoVision/PreciseAim.cpp
new file mode 100644
index 0000000..9c2575e
--- /dev/null
+++ b/PlatoVision/PreciseAim.cpp
@@ -0,0 +1,575 @@
+#include "PreciseAim.h"
+
+#include <algorithm>
+#include <array>
+#include <cmath>
+#include <limits>
+#include <vector>
+
+namespace
+{
+    constexpr double PI = CV_PI;
+    constexpr double DRAWN = 20.4;              // the radius all distances below were measured at
+    constexpr double NOT_READ = std::numeric_limits<double>::quiet_NaN();
+
+    // What the rim's darkest circle sits off the center the game uses: against
+    // the aim lines of 220 strokes for the cue ball, and against the ring that
+    // touches them (always 38.96 px apart) for 47 object balls.
+    const cv::Point2d CUE_RIM(0.0, -0.163), OBJECT_RIM(0.197, 0.0);
+    // The stick's two edges are shaded differently: its axis reads this much
+    // clockwise of the shot (120 strokes, 0.004 standard error).
+    constexpr double STICK_TURN = 0.027;
+    // Expected errors in degrees, for lengths in pixels.
+    constexpr double RING_ERROR = 11.5, GUIDE_ERROR = 24.0, STICK_FLOOR = 0.025, STICK_ERROR = 9.0;
+    constexpr double DISAGREE = 3.5;
+
+    struct Color { float b, g, r; };
+
+    // Between the four pixels around (x, y); black outside the frame.
+    inline Color sample(const cv::Mat& bgr, double x, double y)
+    {
+        if (!(x >= 0.0 && y >= 0.0 && x < bgr.cols - 1 && y < bgr.rows - 1))
+            return {};
+        const int x0 = static_cast<int>(x), y0 = static_cast<int>(y);
+        const float fx = static_cast<float>(x - x0), fy = static_cast<float>(y - y0);
+        const float w11 = fx * fy, w10 = fy - w11, w01 = fx - w11, w00 = 1.0f - fx - w10;
+        const uchar* top = bgr.data + bgr.step[0] * y0 + 3 * static_cast<std::size_t>(x0);
+        const uchar* bottom = top + bgr.step[0];
+        return {top[0] * w00 + top[3] * w01 + bottom[0] * w10 + bottom[3] * w11,
+            top[1] * w00 + top[4] * w01 + bottom[1] * w10 + bottom[4] * w11,
+            top[2] * w00 + top[5] * w01 + bottom[2] * w10 + bottom[5] * w11};
+    }
+
+    double lowest(const Color& c) { return (std::min)({c.b, c.g, c.r}); }
+    double highest(const Color& c) { return (std::max)({c.b, c.g, c.r}); }
+    double felt(const Color& c) { return c.g - (std::max)(c.b, c.r); }
+
+    double median(std::vector<double> values)
+    {
+        if (values.empty())
+            return 0.0;
+        const auto middle = values.begin() + static_cast<std::ptrdiff_t>(values.size() / 2);
+        std::nth_element(values.begin(), middle, values.end());
+        return *middle;
+    }
+
+    double turn(double angle) { return std::remainder(angle, 2.0 * PI); }
+
+    struct Circle
+    {
+        cv::Point2d shift{};
+        double radius = 0.0, spread = 0.0;
+        int count = 0;
+    };
+
+    // The circle through edge distances seen from a point near its center, one
+    // per direction; distances that leave it are dropped.
+    std::optional<Circle> circleThrough(const std::vector<double>& distance, const std::vector<cv::Point2d>& ray,
+        int needed, double floor)
+    {
+        std::vector<std::uint8_t> used(distance.size());
+        for (std::size_t i = 0; i < distance.size(); ++i)
+            used[i] = std::isfinite(distance[i]);
+        Circle circle;
+        for (int pass = 0; pass < 4; ++pass)
+        {
+            cv::Matx33d a = cv::Matx33d::zeros();
+            cv::Vec3d b(0, 0, 0);
+            int count = 0;
+            for (std::size_t i = 0; i < distance.size(); ++i)
+            {
+                if (!used[i])
+                    continue;
+                const cv::Vec3d row(ray[i].x, ray[i].y, 1.0);
+                a += row * row.t();
+                b += row * distance[i];
+                ++count;
+            }
+            if (count < needed || std::abs(cv::determinant(a)) < 1e-6)
+                return std::nullopt;
+            const cv::Vec3d fit = a.inv() * b;
+            double squares = 0.0;
+            for (std::size_t i = 0; i < distance.size(); ++i)
+                if (used[i])
+                    squares += std::pow(distance[i] - (ray[i].x * fit[0] + ray[i].y * fit[1] + fit[2]), 2);
+            circle = {{fit[0], fit[1]}, fit[2], std::sqrt(squares / count), count};
+            const double limit = (std::max)(floor, 2.5 * circle.spread);
+            for (std::size_t i = 0; i < distance.size(); ++i)
+                used[i] = used[i] && std::abs(distance[i] - (ray[i].x * fit[0] + ray[i].y * fit[1] + fit[2])) < limit;
+        }
+        return circle;
+    }
+
+    std::vector<cv::Point2d> rays(int count)
+    {
+        std::vector<cv::Point2d> result(count);
+        for (int i = 0; i < count; ++i)
+            result[i] = {std::cos(2.0 * PI * i / count), std::sin(2.0 * PI * i / count)};
+        return result;
+    }
+
+    struct Line
+    {
+        cv::Point2d point{}, way{};
+        double length = 0.0;        // from the cue ball's center to where its white ends
+        double read = 0.0;          // what of it was fitted
+    };
+
+    // A straight line y = slope * x + offset through points, close to least
+    // squares for the many and deaf to the few that stray.
+    void fitLine(const std::vector<double>& x, const std::vector<double>& y, double soft, double& slope, double& offset,
+        double& spread)
+    {
+        slope = offset = 0.0;
+        std::vector<double> weight(x.size(), 1.0);
+        for (int pass = 0; pass < 8; ++pass)
+        {
+            double w = 0, sx = 0, sy = 0, xx = 0, xy = 0;
+            for (std::size_t i = 0; i < x.size(); ++i)
+            {
+                w += weight[i];
+                sx += weight[i] * x[i];
+                sy += weight[i] * y[i];
+                xx += weight[i] * x[i] * x[i];
+                xy += weight[i] * x[i] * y[i];
+            }
+            const double d = w * xx - sx * sx;
+            if (std::abs(d) < 1e-9)
+                return;
+            slope = (w * xy - sx * sy) / d;
+            offset = (sy - slope * sx) / w;
+            double squares = 0.0;
+            for (std::size_t i = 0; i < x.size(); ++i)
+            {
+                const double off = y[i] - slope * x[i] - offset;
+                squares += off * off;
+                weight[i] = 1.0 / (1.0 + (off / soft) * (off / soft));
+            }
+            spread = std::sqrt(squares / static_cast<double>(x.size()));
+        }
+    }
+
+    // The middle of the guide's white across the line, row by row, then the
+    // line through them.
+    bool refine(const cv::Mat& bgr, Line& line, double scale)
+    {
+        const double from = 1.3 * DRAWN * scale, to = line.length;
+        for (int pass = 0; pass < 2; ++pass)
+        {
+            const cv::Point2d across(-line.way.y, line.way.x);
+            const double stride = (std::max)(1.0, (to - from) / 260.0);
+            std::vector<double> along, off;
+            constexpr int HALF = 12;            // half pixels
+            std::array<double, 2 * HALF + 1> row{};
+            for (double s = from; s < to; s += stride)
+            {
+                const cv::Point2d base = line.point + line.way * s;
+                for (int i = -HALF; i <= HALF; ++i)
+                    row[i + HALF] = lowest(sample(bgr, base.x + across.x * 0.5 * i * scale, base.y + across.y * 0.5 * i * scale));
+                const int reach = pass == 0 ? 8 : 5;
+                int peak = HALF - reach;
+                for (int i = HALF - reach; i <= HALF + reach; ++i)
+                    if (row[i] > row[peak])
+                        peak = i;
+                if (row[peak] < 150.0)
+                    continue;
+                const double level = 0.6 * row[peak];
+                int a = peak, b = peak;
+                while (a > 0 && row[a - 1] > level)
+                    --a;
+                while (b < 2 * HALF && row[b + 1] > level)
+                    ++b;
+                if (a == 0 || b == 2 * HALF)
+                    continue;
+                const double left = a - (row[a] - level) / (std::max)(1e-6, row[a] - row[a - 1]);
+                const double right = b + (row[b] - level) / (std::max)(1e-6, row[b] - row[b + 1]);
+                const double width = 0.5 * (right - left);
+                if (width < 2.0 || width > 7.0)
+                    continue;
+                along.push_back(s);
+                off.push_back((0.5 * (left + right) - HALF) * 0.5 * scale);
+            }
+            if (along.size() < 20 || along.back() - along.front() < 25.0 * scale)
+                return false;
+            double slope = 0.0, offset = 0.0, spread = 0.0;
+            fitLine(along, off, 0.35 * scale, slope, offset, spread);
+            line.read = along.back() - along.front();
+            line.point += across * offset;
+            line.way = line.way + across * slope;
+            line.way *= 1.0 / cv::norm(line.way);
+        }
+        return true;
+    }
+
+    // Walk the guide from the ball until its white ends.
+    std::optional<double> whiteEnd(const cv::Mat& bgr, const Line& line, double scale, bool wide)
+    {
+        const cv::Point2d across(-line.way.y, line.way.x);
+        double end = 0.0;
+        for (double s = 1.18 * DRAWN * scale; s < 1500.0 * scale; s += 1.0)
+        {
+            const cv::Point2d base = line.point + line.way * s;
+            bool white = false;
+            for (int i = -2; i <= 2 && !white; ++i)
+            {
+                const double off = (wide ? 2.0 : 1.0) * i * scale;
+                white = lowest(sample(bgr, base.x + across.x * off, base.y + across.y * off)) > 170.0;
+            }
+            if (white)
+                end = s;
+            else if (end == 0.0 ? s > 2.2 * DRAWN * scale : s - end > 8.0 * scale)
+                break;
+        }
+        return end > 0.0 ? std::optional<double>(end) : std::nullopt;
+    }
+
+    // The ghost ball's ring: a white circle of radius 17.5 px on a 20.4 px
+    // ball. `guide` is the direction its guide comes from.
+    std::optional<std::pair<cv::Point2d, double>> ringAt(const cv::Mat& bgr, cv::Point2d center, double scale, double guide)
+    {
+        constexpr int RAYS = 90, STEPS = 46;    // 13-22 px, a fifth of a pixel apart
+        static const auto ray = rays(RAYS);
+        std::vector<double> distance(RAYS);
+        std::array<double, STEPS> row{};
+        std::optional<Circle> circle;
+        for (int pass = 0; pass < 4; ++pass)
+        {
+            for (int i = 0; i < RAYS; ++i)
+            {
+                distance[i] = NOT_READ;
+                if (std::abs(turn(2.0 * PI * i / RAYS - guide)) < 0.35)
+                    continue;
+                int peak = 0;
+                for (int k = 0; k < STEPS; ++k)
+                {
+                    const double r = (13.0 + 0.2 * k) * scale;
+                    row[k] = lowest(sample(bgr, center.x + ray[i].x * r, center.y + ray[i].y * r));
+                    if (row[k] > row[peak])
+                        peak = k;
+                }
+                if (row[peak] < 140.0 || peak < 2 || peak > STEPS - 3)
+                    continue;
+                const double level = 0.6 * row[peak];
+                int a = peak, b = peak;
+                while (a > 0 && row[a - 1] > level)
+                    --a;
+                while (b < STEPS - 1 && row[b + 1] > level)
+                    ++b;
+                if (a == 0 || b == STEPS - 1)
+                    continue;
+                const double in = a - (row[a] - level) / (row[a] - row[a - 1]);
+                const double out = b + (row[b] - level) / (row[b] - row[b + 1]);
+                distance[i] = (13.0 + 0.1 * (in + out)) * scale;
+            }
+            circle = circleThrough(distance, ray, RAYS / 2, 0.3 * scale);
+            if (!circle || cv::norm(circle->shift) > 6.0 * scale)
+                return std::nullopt;
+            center += circle->shift;
+            if (cv::norm(circle->shift) < 0.02)
+                break;
+        }
+        if (circle->spread >= 0.2 * scale || std::abs(circle->radius - 17.5 * scale) >= 0.4 * scale)
+            return std::nullopt;
+        return std::pair{center, circle->spread};
+    }
+
+    struct Stick
+    {
+        cv::Point2d way{};
+        double span = 0.0;
+    };
+
+    // The axis of the drawn stick behind the ball, from its two edges on the
+    // felt. The stick is the longest straight run there: a ball behind the cue
+    // ball neither hides it nor is taken for it (قيم-0049 #25).
+    std::optional<Stick> stickBehind(const cv::Mat& bgr, cv::Point2d center, cv::Point2d way, double scale)
+    {
+        constexpr int HALF = 32;                // half pixels: 16 px to each side
+        std::array<double, 2 * HALF + 1> row{};
+        double span = 0.0;
+        for (int pass = 0; pass < 2; ++pass)
+        {
+            // Every other row turns the rows onto the stick; then all are read.
+            const double stride = (pass == 0 ? 6.0 : 3.0) * scale;
+            const int needed = pass == 0 ? 8 : 12;
+            const cv::Point2d across(-way.y, way.x);
+            std::vector<double> along, off;
+            for (double s = 45.0 * scale; s < 700.0 * scale; s += stride)
+            {
+                const cv::Point2d base = center - way * s;
+                if (base.x < 0 || base.y < 0 || base.x >= bgr.cols || base.y >= bgr.rows)
+                    break;
+                for (int i = -HALF; i <= HALF; ++i)
+                    row[i + HALF] = felt(sample(bgr, base.x + across.x * 0.5 * i * scale, base.y + across.y * 0.5 * i * scale));
+                int dark = HALF - 16;
+                for (int i = HALF - 16; i <= HALF + 16; ++i)
+                    if (row[i] < row[dark])
+                        dark = i;
+                if (row[dark] > 8.0)
+                    continue;
+                int a = dark, b = dark;
+                while (a > 0 && row[a - 1] < 25.0)
+                    --a;
+                while (b < 2 * HALF && row[b + 1] < 25.0)
+                    ++b;
+                if (a < 5 || b > 2 * HALF - 5)
+                    continue;
+                const double left = median({row[a - 5], row[a - 4], row[a - 3], row[a - 2]});
+                const double right = median({row[b + 2], row[b + 3], row[b + 4], row[b + 5]});
+                if ((std::min)(left, right) < 30.0)
+                    continue;
+                a = b = dark;
+                while (a > 0 && row[a - 1] < 0.5 * left)
+                    --a;
+                while (b < 2 * HALF && row[b + 1] < 0.5 * right)
+                    ++b;
+                if (a == 0 || b == 2 * HALF)
+                    continue;
+                const double low = a - (0.5 * left - row[a]) / (row[a - 1] - row[a]);
+                const double high = b + (0.5 * right - row[b]) / (row[b + 1] - row[b]);
+                const double width = 0.5 * (high - low);
+                if (width <= 9.0 || width >= 24.0)
+                    continue;
+                along.push_back(s);
+                off.push_back((0.5 * (low + high) - HALF) * 0.5 * scale);
+            }
+            const int count = static_cast<int>(along.size());
+            if (count < needed)
+                return std::nullopt;
+            // The line most rows lie on, among lines through pairs of them.
+            constexpr int PICKS = 18;
+            int most = 0;
+            double slope = 0.0, offset = 0.0;
+            const auto near = [&](int i, double m, double c) { return std::abs(off[i] - m * along[i] - c) < 0.5 * scale; };
+            for (int p = 0; p < PICKS; ++p)
+                for (int q = p + 1; q < PICKS; ++q)
+                {
+                    const int i = p * (count - 1) / (PICKS - 1), j = q * (count - 1) / (PICKS - 1);
+                    if (along[j] - along[i] < 20.0 * scale)
+                        continue;
+                    const double m = (off[j] - off[i]) / (along[j] - along[i]), c = off[i] - m * along[i];
+                    if (std::abs(m) > 0.09)
+                        continue;
+                    int on = 0;
+                    for (int k = 0; k < count; ++k)
+                        on += near(k, m, c);
+                    if (on > most)
+                    {
+                        most = on;
+                        slope = m;
+                        offset = c;
+                    }
+                }
+            if (most < needed)
+                return std::nullopt;
+            std::vector<double> x, y;
+            for (int k = 0; k < count; ++k)
+                if (near(k, slope, offset))
+                {
+                    x.push_back(along[k]);
+                    y.push_back(off[k]);
+                }
+            double spread = 0.0;
+            fitLine(x, y, 0.15 * scale, slope, offset, spread);
+            if (spread >= 0.3 * scale)
+                return std::nullopt;
+            span = x.back() - x.front();
+            // Along the stick runs against the shot.
+            center += across * offset;
+            way = way - across * slope;
+            way *= 1.0 / cv::norm(way);
+        }
+        const double t = -STICK_TURN * PI / 180.0;
+        return Stick{{way.x * std::cos(t) - way.y * std::sin(t), way.x * std::sin(t) + way.y * std::cos(t)}, span};
+    }
+}
+
+std::optional<cv::Point2f> PreciseAim::ballCenter(const cv::Mat& bgr, cv::Point2f around, float radius, bool cueBall,
+    std::span<const CoveredArc> covered)
+{
+    if (bgr.empty() || bgr.type() != CV_8UC3 || !(radius > 0.0f) || !std::isfinite(around.x) || !std::isfinite(around.y))
+        return std::nullopt;
+    constexpr int RAYS = 120, STEPS = 66;       // 14-27 px, a fifth of a pixel apart
+    constexpr int FELT = 10;                    // the last two pixels, on the felt
+    static const auto ray = rays(RAYS);
+    const double scale = radius / DRAWN;
+    cv::Point2d center(around);
+    std::vector<double> distance(RAYS);
+    std::array<double, STEPS> dark{}, green{};
+    std::optional<Circle> circle;
+    for (int pass = 0; pass < 5; ++pass)
+    {
+        for (int i = 0; i < RAYS; ++i)
+        {
+            distance[i] = NOT_READ;
+            const double angle = 2.0 * PI * i / RAYS;
+            if (std::any_of(covered.begin(), covered.end(), [&](const CoveredArc& arc)
+                { return std::abs(turn(angle - arc.angle)) < arc.halfWidth; }))
+                continue;
+            for (int k = 0; k < STEPS; ++k)
+            {
+                const double r = (14.0 + 0.2 * k) * scale;
+                const auto color = sample(bgr, center.x + ray[i].x * r, center.y + ray[i].y * r);
+                dark[k] = cueBall ? lowest(color) : highest(color);
+                green[k] = felt(color);
+            }
+            int from = 1, to = STEPS - 6;       // to 26 px
+            if (!cueBall)
+            {
+                // Under the half-way point from the felt to the rim.
+                std::array<double, FELT> end{};
+                std::copy(green.end() - FELT, green.end(), end.begin());
+                std::sort(end.begin(), end.end());
+                const double level = 0.5 * end[FELT / 2];
+                if (level < 15.0 || end.front() < 1.2 * level)
+                    continue;
+                int edge = STEPS - 1;
+                while (edge >= 0 && green[edge] >= level)
+                    --edge;
+                if (edge < 0 || edge >= STEPS - 1)
+                    continue;
+                from = (std::max)(1, edge - 16);
+                to = (std::min)(STEPS - 2, edge + 4);
+            }
+            int low = from;
+            for (int k = from; k <= to; ++k)
+                if (dark[k] < dark[low])
+                    low = k;
+            if (low <= 1 || low >= STEPS - 2)
+                continue;
+            const double bend = dark[low - 1] - 2.0 * dark[low] + dark[low + 1];
+            const double shift = bend > 1e-3 ? 0.5 * (dark[low - 1] - dark[low + 1]) / bend : 0.0;
+            distance[i] = (14.0 + 0.2 * (low + std::clamp(shift, -0.5, 0.5))) * scale;
+        }
+        circle = circleThrough(distance, ray, cueBall ? RAYS * 2 / 5 : RAYS / 3, 0.25 * scale);
+        if (!circle)
+            return std::nullopt;
+        center += circle->shift;
+        if (cv::norm(center - cv::Point2d(around)) > 5.0 * scale)
+            return std::nullopt;
+        if (cv::norm(circle->shift) < 0.03)
+            break;
+    }
+    const double usual = (cueBall ? 19.89 : 19.61) * scale;
+    if (circle->spread > 0.45 * scale || std::abs(circle->radius - usual) > 0.6 * scale)
+        return std::nullopt;
+    return cv::Point2f(center - (cueBall ? CUE_RIM : OBJECT_RIM) * scale);
+}
+
+std::optional<PreciseAim::Reading> PreciseAim::read(const cv::Mat& bgr, cv::Point2f center, float radius,
+    cv::Point2f direction)
+{
+    const double length = cv::norm(direction);
+    if (bgr.empty() || bgr.type() != CV_8UC3 || !(radius > 0.0f) || !(length > 0.0) ||
+        !std::isfinite(center.x) || !std::isfinite(center.y))
+        return std::nullopt;
+    const double scale = radius / DRAWN;
+    const cv::Point2d from(center);
+    Line line{from, cv::Point2d(direction) * (1.0 / length)};
+    const cv::Point2d first = line.way;
+    Reading result;
+
+    struct Source { cv::Point2d way; double error; };
+    std::vector<Source> sources;
+
+    // The aim may start a little off: the walk, the line it gives, and the
+    // walk again along that.
+    bool guided = false;
+    double end = 0.0;
+    for (int pass = 0; pass < 3; ++pass)
+    {
+        const auto walked = whiteEnd(bgr, line, scale, pass == 0);
+        if (!walked)
+            break;
+        const bool further = std::abs(*walked - end) > 2.0 * scale;
+        line.length = end = *walked;
+        if (pass > 0 && !further)
+            break;
+        guided = refine(bgr, line, scale);
+        if (!guided)
+            break;
+    }
+    if (end > 0.0 && line.way.dot(first) > std::cos(3.0 * PI / 180.0))
+    {
+        const double back = std::atan2(-line.way.y, -line.way.x);
+        std::optional<std::pair<cv::Point2d, double>> ring;
+        // The walk stops at the ring's near wall or runs on through a wall.
+        for (const double past : {16.0, 19.0, 13.0, -19.0, -16.0})
+        {
+            const auto found = ringAt(bgr, line.point + line.way * (end + past * scale), scale, back);
+            if (found && (!ring || found->second < ring->second))
+                ring = found;
+            if (ring && ring->second < 0.08 * scale)
+                break;
+        }
+        if (ring)
+        {
+            const cv::Point2d way = ring->first - from;
+            const double reach = cv::norm(way);
+            if (reach > 2.0 * radius && way.dot(first) > 0.0)
+            {
+                sources.push_back({way * (1.0 / reach), RING_ERROR * scale / reach});
+                result.ring = cv::Point2f(ring->first);
+            }
+        }
+        if (guided)
+            sources.push_back({line.way, GUIDE_ERROR * scale / (std::max)(60.0 * scale, line.read)});
+    }
+    if (const auto stick = stickBehind(bgr, from, sources.empty() ? first : sources.front().way, scale);
+        stick && stick->span >= 60.0 * scale)
+    {
+        sources.push_back({stick->way, std::hypot(STICK_FLOOR, STICK_ERROR * scale / stick->span)});
+        result.stickSpan = static_cast<float>(stick->span);
+    }
+    if (sources.empty())
+        return std::nullopt;
+
+    while (true)
+    {
+        double weights = 0.0;
+        cv::Point2d sum{};
+        for (const auto& source : sources)
+        {
+            const double weight = 1.0 / (source.error * source.error);
+            weights += weight;
+            sum += source.way * weight;
+        }
+        sum *= 1.0 / cv::norm(sum);
+        auto worst = sources.begin();
+        double off = 0.0;
+        for (auto source = sources.begin(); source != sources.end(); ++source)
+        {
+            const double miss = std::abs(std::asin(std::clamp(sum.cross(source->way), -1.0, 1.0))) * 180.0 / PI / source->error;
+            if (miss > off)
+            {
+                off = miss;
+                worst = source;
+            }
+        }
+        if (sources.size() == 1 || off < DISAGREE)
+        {
+            result.direction = cv::Point2f(sum);
+            result.error = static_cast<float>(1.0 / std::sqrt(weights));
+            return result;
+        }
+        sources.erase(worst);
+    }
+}
+
+bool PreciseAim::isArtifactBeside(cv::Point2f ball, float confidence, cv::Point2f stands, float radius)
+{
+    return confidence <= 0.5f && cv::norm(ball - stands) < 1.75f * radius;
+}
+
+bool PreciseAim::isArtifactInRail(cv::Point2f ball, const cv::Rect2f& lines, float toPocket, float radius)
+{
+    const float beyond = (std::max)({lines.x - ball.x, ball.x - (lines.x + lines.width),
+        lines.y - ball.y, ball.y - (lines.y + lines.height)});
+    return !lines.empty() && beyond > 0.4f * radius && toPocket > 3.0f * radius;
+}
+
+bool PreciseAim::agree(const Reading& a, const Reading& b)
+{
+    const double between = std::abs(std::atan2(a.direction.cross(b.direction), a.direction.dot(b.direction))) * 180.0 / PI;
+    return between <= 3.0 * std::hypot(a.error, b.error);
+}
diff --git a/PlatoVision/PreciseAim.h b/PlatoVision/PreciseAim.h
new file mode 100644
index 0000000..7e0a374
--- /dev/null
+++ b/PlatoVision/PreciseAim.h
@@ -0,0 +1,64 @@
+#pragma once
+
+#include <opencv2/core.hpp>
+
+#include <optional>
+#include <span>
+
+// The aim and the balls' centers as the game draws them, to a fraction of a
+// pixel. The game draws three things on the shot line:
+//   - the ring at the end of the guide, placed to 0.04 px: aimed at the right
+//     rail its center reads 851.02-851.10 in every match;
+//   - the cue stick behind the ball, turned to the exact angle;
+//   - the guide line itself, perfectly straight but with both ends snapped to
+//     whole pixels, so a short guide points up to 0.4 degrees off the shot.
+// Each is read on its own and weighted by what it was found to miss by. On
+// 263 owner strokes of 39 matches the direction the cue ball then rolled in
+// was missed by 0.018 degrees (median; 0.07 at the 90th percentile) against
+// 0.034 and 0.10 for the guide and stick as AimDetector reads them
+// (docs/collab/meetings/2026-12-16-precise-aim.md).
+//
+// Every `radius` is TableGeometry::drawnBallRadius.
+namespace PreciseAim
+{
+    // Part of a ball's outline that something else is drawn over.
+    struct CoveredArc
+    {
+        float angle = 0.0f;         // its middle, seen from the ball's center, radians
+        float halfWidth = 0.0f;
+    };
+
+    // The center of a resting ball, from the darkest place of its rim on every
+    // side; none when the rim is not clear.
+    std::optional<cv::Point2f> ballCenter(const cv::Mat& bgr, cv::Point2f around, float radius, bool cueBall,
+        std::span<const CoveredArc> covered = {});
+
+    struct Reading
+    {
+        cv::Point2f direction{};
+        float error = 0.0f;                     // expected, one standard deviation, degrees
+        std::optional<cv::Point2f> ring;        // the ghost ball's center
+        float stickSpan = 0.0f;                 // 0 where the stick was not read
+    };
+
+    // `center` is the cue ball's ballCenter and `direction` an aim within a
+    // degree or so. None when neither ring, guide nor stick was read.
+    std::optional<Reading> read(const cv::Mat& bgr, cv::Point2f center, float radius, cv::Point2f direction);
+
+    // True for a ball found where another one, or the ghost ball's ring, already
+    // `stands`: no two centers can be nearer than the 38.96 px of a touch.
+    // On 699 frames of 39 matches the real balls were found 36.8 px or more from
+    // the ring and 38.2 px from each other, apart from one 5 px off in a
+    // pack; what was found at 0-4 and 30-35 px was felt. `confidence` is
+    // DetectedBall's: the share of the disk that is not green.
+    bool isArtifactBeside(cv::Point2f ball, float confidence, cv::Point2f stands, float radius);
+
+    // True for a ball found with its center inside the cushion, `lines` being
+    // the farthest a center goes and `toPocket` its distance from the nearest
+    // pocket's center: a ball may stand between the jaws. Asked only where no
+    // rim was read.
+    bool isArtifactInRail(cv::Point2f ball, const cv::Rect2f& lines, float toPocket, float radius);
+
+    // True when two readings can be of the same aim.
+    bool agree(const Reading& a, const Reading& b);
+}
diff --git a/PlatoVision/TrajectoryPipeline.cpp b/PlatoVision/TrajectoryPipeline.cpp
index 4509bbc..f6b1e8e 100644
--- a/PlatoVision/TrajectoryPipeline.cpp
+++ b/PlatoVision/TrajectoryPipeline.cpp
@@ -12,6 +12,7 @@
 #include <atomic>
 #include <cmath>
 #include <cstdint>
+#include <limits>
 #include <span>
 
 TrajectoryPipeline::PowerBar TrajectoryPipeline::powerBar(const cv::Rect& tableRect)
@@ -594,6 +595,8 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     {
         previewDial_ = {};
         dialTable_ = stats.tableRect;
+        preciseHold_.reset();
+        placedBalls_.clear();
     }
     if (stats.tableRect.empty())
     {
@@ -656,6 +659,8 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
             {
                 previewDial_ = {};
                 restingCue_.reset();
+                preciseHold_.reset();
+                placedBalls_.clear();
                 motionTracker_ = std::move(tracker);
                 movingCue_ = cue;
                 lastTrackTime_ = *mediaTime;
@@ -820,6 +825,8 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
         {
             restingCue_.reset();
             steadyAim_.reset();
+            preciseHold_.reset();
+            placedBalls_.clear();
             previewDial_ = {};
             if (stats.motion.velocity)
             {
@@ -933,12 +940,11 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     }
     stats.previewSideSpin = sideSpin;
     stats.previewVerticalSpin = verticalSpin;
-    // The engine starts the cue ball from the center of its outline.
+    // The engine starts the cue ball from the center of its outline, and takes
+    // the aim and every ball's center where the game draws them.
     auto engineCue = refinedCue;
     engineCue.center = resting ? resting->outline : foundOutline;
-    for (auto& ball : balls)
-        if (ball.isCueBall)
-            ball.center = engineCue.center;
+    readPrecisely(frame, detectedAim, aim, balls, engineCue, table, sampleTime, power.has_value());
     auto prediction = predictCue(stats.tableRect, predictionTable, balls, engineCue, aim,
         power, sampleTime, profile.get(), sideSpin, verticalSpin);
     if (calibration_ && mediaTime)
@@ -951,7 +957,8 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     clock.mark(PipelineStage::Prediction);
     // On recorded games a guide of 15 radii or more is read to 0.1 degree at
     // the 90th percentile, like the stick; shorter guides alone drift more.
-    stats.aimSteady = aim.stick.valid || cv::norm(aim.end - aim.start) >= 15.0f * refinedCue.radius;
+    stats.aimSteady = aim.stick.valid || cv::norm(aim.end - aim.start) >= 15.0f * refinedCue.radius ||
+        (aim.error > 0.0f && aim.error <= 0.1f);
     // Once faint, the struck ball's line turns full only when it clearly holds.
     struckHolds_ = !stats.powerAdvice.valid || stats.powerAdvice.steady >= (struckHolds_ ? 0.8f : 0.9f);
     stats.struckHolds = struckHolds_;
@@ -964,6 +971,156 @@ LiveAnalysisStats TrajectoryPipeline::process(cv::Mat& frame, Clock::time_point
     return stats;
 }
 
+TrajectoryPipeline::PlacedBall TrajectoryPipeline::placeBall(const cv::Mat& frame, cv::Point2f found, float radius, bool cueBall,
+    Clock::time_point time, std::span<const PreciseAim::CoveredArc> covered, int& readsLeft)
+{
+    // The detector finds a resting ball at whole or half pixels, up to two
+    // pixels apart from frame to frame. Once balls have moved all are read anew.
+    auto known = std::find_if(placedBalls_.begin(), placedBalls_.end(), [&](const PlacedBall& ball)
+        { return ball.cueBall == cueBall && cv::norm(ball.found - found) <= 0.15f * radius; });
+    const bool isNew = known == placedBalls_.end();
+    if (isNew)
+    {
+        placedBalls_.push_back({found, std::nullopt, time, time, cueBall});
+        known = std::prev(placedBalls_.end());
+    }
+    known->seen = time;
+    const auto again = known->center ? std::chrono::milliseconds(1000) : std::chrono::milliseconds(400);
+    if ((isNew || time - known->read >= again) && readsLeft > 0)
+    {
+        --readsLeft;
+        known->read = time;
+        // What is drawn over the rim now may not have been before: an earlier
+        // center is kept when this frame shows none.
+        if (const auto center = PreciseAim::ballCenter(frame, found, radius, cueBall, covered))
+        {
+            const bool same = known->center && cv::norm(*known->center - *center) <= 0.02f * radius;
+            known->reads = same ? (std::min)(known->reads + 1, 8) : 1;
+            known->center = same ? *known->center + (*center - *known->center) / static_cast<float>(known->reads) : *center;
+        }
+    }
+    else if (isNew)
+        known->read = time - again;
+    return *known;
+}
+
+void TrajectoryPipeline::readPrecisely(const cv::Mat& frame, const DetectedAim& detected, DetectedAim& aim,
+    std::vector<DetectedBall>& balls, DetectedBall& cue, const TableModel& table, Clock::time_point time, bool charged)
+{
+    if (frame.type() != CV_8UC3)
+        return;
+    const float radius = table.ballRadius;
+    std::erase_if(placedBalls_, [&](const PlacedBall& ball)
+        { return time < ball.seen || time - ball.seen > std::chrono::milliseconds(1500); });
+    int readsLeft = 3;
+    const DetectedAim& hint = detected.valid ? detected : aim;
+    const PreciseAim::CoveredArc guide{std::atan2(hint.direction.y, hint.direction.x), 0.3f};
+    cue.center = placeBall(frame, cue.center, radius, true, time, {&guide, 1}, readsLeft).center.value_or(cue.center);
+
+    if (preciseHold_ && (cv::norm(preciseHold_->center - cue.center) > 0.05f * radius || time < preciseHold_->looked))
+        preciseHold_.reset();
+    // An aim well read stays while it is charged; ten looks a second suffice.
+    const bool known = preciseHold_ && charged && preciseHold_->reading.error <= 0.05f &&
+        time - preciseHold_->looked < std::chrono::milliseconds(100) &&
+        std::abs(TrajectoryValidator::signedDirectionError(preciseHold_->reading.direction, hint.direction)) <= 1.0;
+    std::optional<PreciseAim::Reading> reading;
+    std::optional<cv::Point2f> ring;
+    if (known)
+    {
+        reading = preciseHold_->reading;
+        ring = preciseHold_->ring;
+    }
+    else
+    {
+        reading = PreciseAim::read(frame, cue.center, radius, hint.direction);
+        if (reading)
+            ring = reading->ring;
+    }
+    if (preciseHold_ && !known)
+    {
+        preciseHold_->looked = time;
+        preciseHold_->ring = ring;
+        // The aim stays while it is charged; without a charge the player may
+        // be turning it slowly.
+        const auto held = time - preciseHold_->time;
+        const auto& best = preciseHold_->reading;
+        if (reading && held <= (charged ? std::chrono::milliseconds(15000) : std::chrono::milliseconds(1000)) &&
+            best.error < 0.8f * reading->error && PreciseAim::agree(best, *reading))
+        {
+            reading = best;
+            preciseHold_->agreed = time;
+        }
+        // Nothing is drawn for the moment between the release and the stroke.
+        else if (!reading && time - preciseHold_->agreed <= std::chrono::milliseconds(600) &&
+            std::abs(TrajectoryValidator::signedDirectionError(best.direction, aim.direction)) <= 2.0)
+            reading = best;
+        else if (reading)
+            preciseHold_ = PreciseHold{cue.center, *reading, time, time, time, ring};
+    }
+    else if (reading && !known)
+        preciseHold_ = PreciseHold{cue.center, *reading, time, time, time, ring};
+
+    const float length = static_cast<float>(cv::norm(aim.end - aim.start));
+    if (reading)
+    {
+        aim.direction = reading->direction;
+        aim.angle = static_cast<float>(std::atan2(aim.direction.y, aim.direction.x) * 180.0 / CV_PI);
+        aim.error = reading->error;
+    }
+    aim.start = cue.center;
+    aim.end = aim.start + aim.direction * length;
+
+    if (ring)
+        std::erase_if(balls, [&](const DetectedBall& ball)
+            { return !ball.isCueBall && PreciseAim::isArtifactBeside(ball.center, ball.confidence, *ring, radius); });
+    std::vector<cv::Point2f> placed;
+    std::vector<std::uint8_t> clear(balls.size());
+    for (std::size_t i = 0; i < balls.size(); ++i)
+    {
+        auto& ball = balls[i];
+        if (ball.isCueBall)
+        {
+            ball.center = cue.center;
+            continue;
+        }
+        // The ghost ball's ring touches the ball aimed at, and that ball's own
+        // guide leaves it on the far side.
+        std::array<PreciseAim::CoveredArc, 2> covered;
+        std::size_t arcs = 0;
+        if (ring && cv::norm(*ring - ball.center) < 3.0f * radius)
+        {
+            const cv::Point2f toRing = *ring - ball.center;
+            const float angle = std::atan2(toRing.y, toRing.x);
+            covered = {{{angle, 0.75f}, {angle + static_cast<float>(CV_PI), 0.5f}}};
+            arcs = 2;
+        }
+        if (const auto center = placeBall(frame, ball.center, radius, false, time, {covered.data(), arcs}, readsLeft).center)
+        {
+            ball.center = *center;
+            placed.push_back(*center);
+            clear[i] = true;
+        }
+    }
+    // Felt between the stick and a ball, or the stick on the cushion, is found
+    // as a ball with no rim of its own (قيم-0048 #15, and eight strokes of
+    // قيم-0004..0020).
+    std::size_t kept = 0;
+    for (std::size_t i = 0; i < balls.size(); ++i)
+    {
+        const auto& ball = balls[i];
+        float toPocket = (std::numeric_limits<float>::max)();
+        for (const auto& pocket : table.pockets)
+            toPocket = (std::min)(toPocket, static_cast<float>(cv::norm(ball.center - pocket.center)));
+        const bool artifact = !ball.isCueBall && !clear[i] &&
+            (PreciseAim::isArtifactInRail(ball.center, table.bounds, toPocket, radius) ||
+             std::any_of(placed.begin(), placed.end(), [&](cv::Point2f stands)
+                { return PreciseAim::isArtifactBeside(ball.center, ball.confidence, stands, radius); }));
+        if (!artifact)
+            balls[kept++] = balls[i];
+    }
+    balls.resize(kept);
+}
+
 PhysicsResult TrajectoryPipeline::predictCue(
     const cv::Rect& tableRect,
     const TableModel& table,
@@ -992,8 +1149,9 @@ PhysicsResult TrajectoryPipeline::predictCue(
         return current;
 
     // A stick-steadied aim moves under 0.02 degrees per frame at the 90th
-    // percentile on recorded games, so averaging it only adds lag.
-    if (aim.stick.valid)
+    // percentile on recorded games, so averaging it only adds lag. So does
+    // averaging one read to a fraction of a pixel.
+    if (aim.stick.valid || aim.error > 0.0f)
         return current;
 
     // This is the rounded 95th percentile of adjacent static-guide changes on
diff --git a/PlatoVision/TrajectoryPipeline.h b/PlatoVision/TrajectoryPipeline.h
index 2f158f3..34a5069 100644
--- a/PlatoVision/TrajectoryPipeline.h
+++ b/PlatoVision/TrajectoryPipeline.h
@@ -3,6 +3,7 @@
 #include "PhysicsEngine.h"
 #include "PowerAdvisor.h"
 #include "MotionTracker.h"
+#include "PreciseAim.h"
 #include "SpinIndicator.h"
 #include "TurnIndicator.h"
 
@@ -214,6 +215,38 @@ private:
         std::optional<float> power;
     };
     std::optional<SteadyAim> steadyAim_;
+    // Resting balls' centers as PreciseAim::ballCenter reads them, by the spot
+    // the ball detector finds each at. A resting ball is read again only once
+    // a second, and at most three are read on one frame.
+    struct PlacedBall
+    {
+        cv::Point2f found;
+        std::optional<cv::Point2f> center;
+        Clock::time_point read, seen;
+        bool cueBall = false;
+        int reads = 0;                  // readings `center` is the mean of
+    };
+    PlacedBall placeBall(const cv::Mat& frame, cv::Point2f found, float radius, bool cueBall,
+        Clock::time_point time, std::span<const PreciseAim::CoveredArc> covered, int& readsLeft);
+    std::vector<PlacedBall> placedBalls_;
+    // The closest reading of the aim now held. While the charge is pulled the
+    // stick draws back off the felt and after the release the guide goes, so
+    // a later frame often reads the same aim worse.
+    struct PreciseHold
+    {
+        cv::Point2f center;
+        PreciseAim::Reading reading;
+        Clock::time_point time;
+        // When a reading last agreed with it; when one was last tried, and
+        // the ring that showed.
+        Clock::time_point agreed;
+        Clock::time_point looked;
+        std::optional<cv::Point2f> ring;
+    };
+    std::optional<PreciseHold> preciseHold_;
+    void readPrecisely(const cv::Mat& frame, const DetectedAim& detected, DetectedAim& aim,
+        std::vector<DetectedBall>& balls, DetectedBall& cue, const TableModel& table, Clock::time_point time,
+        bool charged);
     std::chrono::microseconds lastTrackTime_{}, lastFullTime_{};
     std::optional<Sample> previous_;
     SpinIndicatorHistory previewDial_;
diff --git a/tests/PreciseAimTests.cpp b/tests/PreciseAimTests.cpp
new file mode 100644
index 0000000..5746ef6
--- /dev/null
+++ b/tests/PreciseAimTests.cpp
@@ -0,0 +1,202 @@
+#include "PreciseAim.h"
+#include "Test.h"
+
+#include <opencv2/imgproc.hpp>
+
+#include <cmath>
+
+namespace
+{
+    constexpr float R = 20.4f;
+    constexpr int SHIFT = 8;
+
+    cv::Point fixed(cv::Point2f p) { return {cvRound(p.x * 256), cvRound(p.y * 256)}; }
+
+    cv::Point2f way(float degrees)
+    {
+        const float a = degrees * static_cast<float>(CV_PI / 180.0);
+        return {std::cos(a), std::sin(a)};
+    }
+
+    double degreesBetween(cv::Point2f a, cv::Point2f b)
+    {
+        return std::abs(std::atan2(a.cross(b), a.dot(b))) * 180.0 / CV_PI;
+    }
+
+    struct Drawing
+    {
+        cv::Mat frame{cv::Size(800, 1440), CV_8UC3, cv::Scalar(60, 150, 70)};
+
+        // A disc to a fraction of a pixel, dark at the rim: darkest 19.6-19.9 px
+        // from the center, as in the game. OpenCV fills a smoothed disc most of
+        // a pixel wider than asked.
+        void ball(cv::Point2f center, cv::Scalar face)
+        {
+            cv::circle(frame, fixed(center), cvRound(19.4f * 256), cv::Scalar(25, 30, 28), cv::FILLED, cv::LINE_AA, SHIFT);
+            cv::circle(frame, fixed(center), cvRound(18.2f * 256), face, cv::FILLED, cv::LINE_AA, SHIFT);
+        }
+
+        void band(cv::Point2f a, cv::Point2f b, float width, cv::Scalar color)
+        {
+            const cv::Point2f d = (b - a) * static_cast<float>(1.0 / cv::norm(b - a)), n(-d.y, d.x);
+            const std::vector<cv::Point> corners{fixed(a + n * (width / 2)), fixed(b + n * (width / 2)),
+                fixed(b - n * (width / 2)), fixed(a - n * (width / 2))};
+            cv::fillConvexPoly(frame, corners, color, cv::LINE_AA, SHIFT);
+        }
+
+        // The game's guide: a straight white line, its ends on whole pixels.
+        void guide(cv::Point2f from, cv::Point2f to)
+        {
+            const cv::Point2f a(std::round(from.x), std::round(from.y)), b(std::round(to.x), std::round(to.y));
+            const cv::Point2f d = (b - a) * static_cast<float>(1.0 / cv::norm(b - a));
+            band(a + d * 21.0f, b - d * 18.0f, 7.0f, cv::Scalar(20, 40, 20));
+            band(a + d * 21.0f, b - d * 18.0f, 4.0f, cv::Scalar(235, 250, 250));
+        }
+
+        void ring(cv::Point2f center)
+        {
+            cv::circle(frame, fixed(center), cvRound(17.5f * 256), cv::Scalar(20, 40, 20), 7, cv::LINE_AA, SHIFT);
+            cv::circle(frame, fixed(center), cvRound(17.5f * 256), cv::Scalar(235, 250, 250), 4, cv::LINE_AA, SHIFT);
+        }
+
+        void stick(cv::Point2f cue, cv::Point2f shot, float near, float far)
+        {
+            band(cue - shot * near, cue - shot * far, 16.0f, cv::Scalar(20, 30, 35));
+            band(cue - shot * near, cue - shot * far, 13.0f, cv::Scalar(120, 170, 215));
+        }
+    };
+}
+
+TEST(a_ball_center_is_read_to_a_fraction_of_a_pixel)
+{
+    for (const cv::Point2f center : {cv::Point2f(400.0f, 700.0f), {400.37f, 700.81f}, {251.5f, 933.24f}})
+    {
+        Drawing white;
+        white.ball(center, cv::Scalar(225, 240, 245));
+        const auto cue = PreciseAim::ballCenter(white.frame, center + cv::Point2f(1.6f, -1.2f), R, true);
+        CHECK(cue.has_value());
+        CHECK_NEAR(cv::norm(*cue - center), 0.0, 0.3);
+
+        Drawing colored;
+        colored.ball(center, cv::Scalar(40, 60, 200));
+        const auto object = PreciseAim::ballCenter(colored.frame, center + cv::Point2f(-1.4f, 1.5f), R, false);
+        CHECK(object.has_value());
+        CHECK_NEAR(cv::norm(*object - center), 0.0, 0.3);
+    }
+}
+
+// A ball in a pack, or under the guide's ring, shows only part of its rim.
+TEST(a_ball_center_needs_enough_of_its_rim)
+{
+    const cv::Point2f center(400.37f, 700.81f);
+    Drawing pair;
+    pair.ball(center, cv::Scalar(40, 60, 200));
+    pair.ball(center + cv::Point2f(40.9f, 0.0f), cv::Scalar(200, 60, 40));
+    const auto beside = PreciseAim::ballCenter(pair.frame, center, R, false);
+    CHECK(beside.has_value());
+    CHECK_NEAR(cv::norm(*beside - center), 0.0, 0.35);
+
+    Drawing pack;
+    for (int i = 0; i < 6; ++i)
+        pack.ball(center + way(60.0f * i) * 40.9f, cv::Scalar(40, 60, 200));
+    pack.ball(center, cv::Scalar(200, 60, 40));
+    CHECK(!PreciseAim::ballCenter(pack.frame, center, R, false).has_value());
+    CHECK(!PreciseAim::ballCenter(Drawing{}.frame, center, R, false).has_value());
+    CHECK(!PreciseAim::ballCenter(Drawing{}.frame, center, R, true).has_value());
+}
+
+// قيم-0049 #25: 158 px of guide, its ends on whole pixels, pointed 0.27
+// degrees off a stroke whose ring and stick both gave it to 0.02.
+TEST(the_ring_gives_the_aim_a_short_guide_cannot)
+{
+    for (const float degrees : {-128.7f, -63.1f, 11.3f, 87.6f})
+    {
+        const cv::Point2f cue(400.43f, 700.62f), shot = way(degrees);
+        Drawing scene;
+        scene.guide(cue, cue + shot * 158.0f);
+        scene.ring(cue + shot * 158.0f);
+        scene.ball(cue, cv::Scalar(225, 240, 245));
+        const auto reading = PreciseAim::read(scene.frame, cue, R, way(degrees + 0.5f));
+        CHECK(reading.has_value());
+        CHECK(reading->ring.has_value());
+        CHECK_NEAR(cv::norm(*reading->ring - (cue + shot * 158.0f)), 0.0, 0.1);
+        CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.08);
+        CHECK(reading->error < 0.09f);
+    }
+}
+
+TEST(a_ball_behind_the_cue_ball_does_not_hide_the_stick)
+{
+    const cv::Point2f cue(400.43f, 500.62f), shot = way(-89.6f);
+    Drawing scene;
+    scene.stick(cue, shot, 285.0f, 800.0f);
+    scene.ball(cue, cv::Scalar(225, 240, 245));
+    scene.ball(cue - shot * 54.0f, cv::Scalar(40, 90, 40));
+    const auto reading = PreciseAim::read(scene.frame, cue, R, way(-90.1f));
+    CHECK(reading.has_value());
+    CHECK(!reading->ring.has_value());
+    CHECK(reading->stickSpan > 350.0f);
+    CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.06);
+}
+
+// The old search took a guide to end at a gap or well before its ring; the
+// walk goes on to the ring even from an aim most of a degree off.
+TEST(a_long_guide_is_followed_to_its_ring)
+{
+    const cv::Point2f cue(90.43f, 1300.62f), shot = way(-61.37f);
+    Drawing scene;
+    scene.guide(cue, cue + shot * 1210.0f);
+    scene.ring(cue + shot * 1210.0f);
+    scene.ball(cue, cv::Scalar(225, 240, 245));
+    const auto reading = PreciseAim::read(scene.frame, cue, R, way(-61.37f + 0.4f));
+    CHECK(reading.has_value());
+    CHECK(reading->ring.has_value());
+    CHECK_NEAR(degreesBetween(reading->direction, shot), 0.0, 0.015);
+}
+
+TEST(nothing_drawn_gives_no_precise_aim)
+{
+    Drawing scene;
+    scene.ball({400.43f, 700.62f}, cv::Scalar(225, 240, 245));
+    CHECK(!PreciseAim::read(scene.frame, {400.43f, 700.62f}, R, way(20.0f)).has_value());
+    CHECK(!PreciseAim::read(cv::Mat{}, {400.43f, 700.62f}, R, way(20.0f)).has_value());
+}
+
+// قيم-0049 #6: felt beside the ring at the right rail was found as a ball, and
+// the line turned on it for the last 0.3 s of the charge.
+TEST(felt_beside_the_ring_or_a_ball_is_not_a_ball)
+{
+    const cv::Point2f ring(851.04f, 1119.9f);
+    CHECK(PreciseAim::isArtifactBeside({829.5f, 1146.5f}, 0.2f, ring, R));
+    CHECK(PreciseAim::isArtifactBeside({851.5f, 1120.5f}, 0.11f, ring, R));
+    // قيم-0048 #15: felt between the stick and a ball at the right rail.
+    CHECK(PreciseAim::isArtifactBeside({857.05f, 1088.5f}, 0.21f, {843.2f, 1117.9f}, R));
+    // The ball aimed at, a green one too, stands 38.96 px from the ring.
+    CHECK(!PreciseAim::isArtifactBeside({851.04f, 1082.0f}, 0.12f, ring, R));
+    // A ball of a pack, found 5 px off (قيم-0041, 230.61 s).
+    CHECK(!PreciseAim::isArtifactBeside({441.5f, 321.5f}, 0.95f, {460.3f, 350.9f}, R));
+}
+
+// قيم-0048 #15 again, once found at (869.5, 1094.5): no ball's center can be
+// inside the cushion, except between the jaws of a pocket.
+TEST(what_is_found_inside_the_cushion_is_not_a_ball)
+{
+    const cv::Rect2f lines(226.45f, 672.0f, 624.6f, 1286.2f);
+    CHECK(PreciseAim::isArtifactInRail({869.5f, 1094.5f}, lines, 223.0f, R));
+    CHECK(PreciseAim::isArtifactInRail({367.5f, 1975.5f}, lines, 168.0f, R));
+    CHECK(!PreciseAim::isArtifactInRail({855.5f, 1346.5f}, lines, 51.0f, R));
+    CHECK(!PreciseAim::isArtifactInRail({835.5f, 655.5f}, lines, 44.0f, R));
+    CHECK(!PreciseAim::isArtifactInRail({851.5f, 900.0f}, lines, 256.0f, R));
+}
+
+TEST(precise_aims_agree_within_their_errors)
+{
+    PreciseAim::Reading a, b;
+    a.direction = way(30.0f);
+    a.error = 0.02f;
+    b.direction = way(30.2f);
+    b.error = 0.1f;
+    CHECK(PreciseAim::agree(a, b));
+    b.error = 0.02f;
+    CHECK(!PreciseAim::agree(a, b));
+}
diff --git a/tests/VisionTests.cpp b/tests/VisionTests.cpp
index ef7e543..43160cd 100644
--- a/tests/VisionTests.cpp
+++ b/tests/VisionTests.cpp
@@ -481,6 +481,59 @@ TEST(cue_stick_axis_lies_on_the_aim)
     }
 }
 
+// قيم-0049: a short guide's ends are on whole pixels and turn it; the ghost
+// ball's ring is placed to a twentieth of one. The line starts along the ring,
+// and stays there when a later frame shows less.
+TEST(the_drawn_line_follows_the_ghost_ring_and_holds)
+{
+    const cv::Point2f cue(540.4f, 1100.7f);
+    auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {8.0f, 0.4f});
+    auto ringless = scene.frame.clone();
+    // The middle of its white is 17.5 px from the center in the game.
+    drawGhostRing(scene.frame, cue + scene.aim * (8.87f * scene.radius),
+        0.986f * TableGeometry::drawnBallRadius(referenceRect()));
+    const auto start = TrajectoryPipeline::Clock::now();
+    TrajectoryPipeline pipeline;
+    const auto drawn = [&](cv::Mat& frame, int milliseconds)
+    {
+        const auto stats = pipeline.process(frame, start + std::chrono::milliseconds(milliseconds),
+            std::chrono::milliseconds(milliseconds));
+        CHECK(stats.predictionValid);
+        const auto& path = stats.prediction.cuePath;
+        return path.empty() ? 180.0 : angleBetween(path.front().end - path.front().start, scene.aim);
+    };
+    CHECK_NEAR(drawn(scene.frame, 0), 0.0, 0.1);
+    CHECK_NEAR(drawn(ringless, 30), 0.0, 0.1);
+}
+
+// Let go of, the stroke hides guide, ring and stick until the ball moves, up
+// to 0.37 s later. The line then stays on the aim as it was read, also when its
+// best reading, with the stick still on the felt, was long before that.
+TEST(the_read_aim_holds_from_its_best_reading_to_the_stroke)
+{
+    const cv::Point2f cue(540.4f, 1100.7f);
+    auto scene = renderScene(cue, 17.0f, {300, 1900}, true, {16.0f, 0.15f});
+    auto withStick = renderScene(cue, 17.0f, {300, 1900}, true, {16.0f, 0.15f, true});
+    for (auto* frame : {&scene.frame, &withStick.frame})
+        drawGhostRing(*frame, cue + scene.aim * (16.87f * scene.radius),
+            0.986f * TableGeometry::drawnBallRadius(referenceRect()));
+    const auto bare = renderScene(cue, 17.0f, {300, 1900}, false).frame;
+    const auto start = TrajectoryPipeline::Clock::now();
+    TrajectoryPipeline pipeline;
+    double off = 0.0;
+    for (int milliseconds = 0; milliseconds <= 1200; milliseconds += 50)
+    {
+        auto frame = (milliseconds <= 100 ? withStick.frame : milliseconds <= 900 ? scene.frame : bare).clone();
+        const auto stats = pipeline.process(frame, start + std::chrono::milliseconds(milliseconds),
+            std::chrono::milliseconds(milliseconds));
+        CHECK(stats.predictionValid);
+        const auto& path = stats.prediction.cuePath;
+        if (!path.empty())
+            off = (std::max)(off, angleBetween(path.front().end - path.front().start, scene.aim));
+    }
+    CHECK_NEAR(off, 0.0, 0.05);
+}
+
 // The dancing preview in the recorded games came from short guides: a pixel
 // of edge error turns a guide a few radii long by most of a degree. The long
 // cue stick behind the ball must hold the aim on the shot line.
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-16b\astra2\diagnosis.diff

```
diff --git a/tools/shot_diagnosis.py b/tools/shot_diagnosis.py
index 9ff8e6e..46764ed 100644
--- a/tools/shot_diagnosis.py
+++ b/tools/shot_diagnosis.py
@@ -10,9 +10,10 @@ For every owner stroke («دورك» badge settled) of the matches in MatchLogs:
 The first point where a ball leaves its line is found frame by frame, with its size and place. Its cause is
 looked for by playing the stroke again with the aim and the charge a little off: a change as small as the
 readings' own error that puts the line on the balls says the stroke was sensitive (most often on the edge of a
-step of the game, which this does not prove); a larger one names the aim or the charge; none means the laws or
-the contact. The balls stand where the tracks saw them at rest before the stroke, not where the live detector
-did; a ball lost within 110 px of a pocket counts as potted.
+step of the game, which this does not prove); a larger one names the aim or the charge; none leaves the balls'
+centers, the spin, the laws and the contact, which are not told apart. The struck ball stands where the line
+was drawn from, the others where the tracks saw them at rest before the stroke; a ball lost within 110 px of a
+pocket counts as potted, and one whose track was lost is not measured.
 
 This only measures. It writes to MatchLogs/تشخيص and never to a profile, a law or the live learning. Match 39
 is held out of the totals (kept for a final check, 2026-12-14). Only the standard library is needed.
@@ -32,7 +33,7 @@ sys.path.insert(0, str(Path(__file__).resolve().parent))
 import match_logs as ml  # noqa: E402
 
 FOLDER = "تشخيص"
-FORMAT = "shot-diagnosis-v1"
+FORMAT = "shot-diagnosis-v2"
 HELD_OUT = {39}
 TOLERANCE = 6.0            # px off the line; a resting ball is read to 1 px, a fast one to 2-3
 STRUCK_TOLERANCE = 10.0    # the struck ball, half a ball's radius
@@ -54,7 +55,7 @@ CAUSES = {
     "rail": "ارتداد البيضاء",
     "before": "البيضاء قبل أي حدث",
     "small": "فرق زاوية صغير (≤2°) كبر مع المسافة",
-    "contact": "التصادم بين الكرتين",
+    "contact": "التصادم أو مراكز الكرات أو السبين (لا يفسّره الاتجاه ولا الشحن)",
     "struck_rail": "ارتداد الكرة المستهدفة",
     "travel": "مسافة التوقف",
     "pocket": "فم الجيب",
@@ -100,11 +101,11 @@ def walk(line, points):
 
 
 def first_deviation(walked, tolerance=TOLERANCE):
-    """The first of three readings in a row (or of the last ones) off the line by more than `tolerance`."""
+    """The first of three readings in a row (or of the last two) off the line by more than `tolerance`."""
     p = walked["points"]
     for i in range(len(p)):
         run = p[i:i + 3]
-        if len(run) >= min(3, len(p)) and len(run) >= 2 and all(q["pixels"] > tolerance for q in run):
+        if len(run) >= 2 and all(q["pixels"] > tolerance for q in run):
             return dict(p[i])
     return None
 
@@ -178,7 +179,7 @@ def cause_of(tried, first, same_ball, tracked):
         else:
             found["kind"] = "aim" if abs(best.aim_deg) / AIM_SIGMA >= abs(best.charge_percent) / CHARGE_SIGMA else "charge"
         return found
-    if not same_ball:
+    if same_ball is False:
         return {"kind": "other_ball"}
     if first["ball"] == "cue":
         return {"kind": "rail" if first["rails"] else "before", "rail": first["rails"]}
@@ -262,6 +263,23 @@ def came_near(cue, x, y, reach=2 * 20.4 + 12.0):
     return False
 
 
+def until_touch(cue, x, y):
+    """The cue ball's readings up to the one nearest the ball it struck, which stood at (x, y)."""
+    last = range(max(0, len(cue) - 4), len(cue))
+    nearest = min(last, key=lambda i: math.hypot(cue[i][1] - x, cue[i][2] - y), default=None)
+    return cue if nearest is None else cue[:nearest + 1]
+
+
+def ran_past(line, cue):
+    """Did the cue ball run on over the place where the line has it touch a ball?"""
+    (x0, y0), (x1, y1) = line[-2][:2], line[-1][:2]
+    n = math.hypot(x1 - x0, y1 - y0)
+    if n <= 0:
+        return False
+    ux, uy = (x1 - x0) / n, (y1 - y0) / n
+    return any((x - x1) * ux + (y - y1) * uy > 60.0 and abs((x - x1) * uy - (y - y1) * ux) < 20.0 for _, x, y in cue)
+
+
 def observed(tracks, ends, m):
     """The stroke's tracks: the cue ball to its first ball, the ball it struck and where that went."""
     shots, balls, positions = tracks
@@ -301,7 +319,7 @@ def observed(tracks, ends, m):
             near = math.hypot(last[1] - POCKETS[j][0], last[2] - POCKETS[j][1])
             out["hit"]["end"] = {"state": "pocket" if near < 110 else "lost", "pocket": j if near < 110 else None,
                                  "x": last[1], "y": last[2]}
-        out["cue_to_hit"] = [p for p in moving if p[0] <= still + 0.001]
+        out["cue_to_hit"] = until_touch([p for p in moving if p[0] <= still + 0.001], x, y)
         gap = [b[0] - a[0] for a, b in zip(out["cue_to_hit"], out["cue_to_hit"][1:])]
         out["tracked"] = len(out["cue_to_hit"]) >= 3 and max(gap, default=0.0) < 0.35
     else:
@@ -324,8 +342,12 @@ def measure(line, seen):
     r["cue_px"], r["cue_first"] = round(walked["worst"], 1), first_deviation(walked)
     struck = line["struck"]
     if hit is None:
-        # Followed to the drawn ball, which no track shows moving: met as drawn, its way not measured.
-        r["same_ball"] = not struck or (r["cue_first"] is None and ended_before(walked, 60.0))
+        # No track shows a ball moving. Followed to the drawn one, it was met as drawn and its way not
+        # measured; run on over its place, it was missed; else which ball was struck is not known.
+        if not struck:
+            r["same_ball"] = True
+        elif r["cue_first"] is None:
+            r["same_ball"] = False if ran_past(to_ball, seen["cue"]) else True if ended_before(walked, 60.0) else None
         return r
     if not struck and ended_before(walked):
         # The guide is drawn over a limited number of rails: the ball was met beyond its end.
@@ -412,8 +434,9 @@ def stroke_row(key, line, m, seen, aim_deg=0.0, charge_percent=0.0):
         p = moved_charge(p, charge_percent)
     others = [(x, y) for x, y in seen["others"] if math.hypot(x - x0, y - y0) > 30.0]
     target = line["struck"][0] if line["struck"] else None
-    if seen["hit"]:
-        target = (seen["hit"]["x"], seen["hit"]["y"])
+    hit = seen["hit"]
+    if hit and (target is None or math.hypot(target[0] - hit["x"], target[1] - hit["y"]) > 12.0):
+        target = (hit["x"], hit["y"])
     if target is None:
         target = others[0] if others else (0.0, 0.0)
     rest = [o for o in others if math.hypot(o[0] - target[0], o[1] - target[1]) > 12.0]
@@ -451,7 +474,7 @@ def struck_error(r, seen):
 
 
 def is_wrong(r):
-    return (not r["same_ball"] or r["cue_first"] is not None or r["struck_first"] is not None or
+    return (r["same_ball"] is False or r["cue_first"] is not None or r["struck_first"] is not None or
             r["pocket_ok"] is False or (r["struck_deg"] is not None and abs(r["struck_deg"]) > GOOD_DEGREES))
 
 
@@ -524,7 +547,7 @@ def diagnose(entry, engine):
     for i, stroke in enumerate(result["strokes"]):
         judged = stroke["now"] or stroke["shown"]
         if not stroke["wrong"]:
-            stroke["cause"] = {"kind": "ok"}
+            stroke["cause"] = {"kind": "tracking" if judged["same_ball"] is None else "ok"}
             continue
         seen = found[i][4]
         if judged["cue_first"]:
@@ -552,8 +575,11 @@ def diagnose(entry, engine):
 # ---- reports ----
 
 def quantile(v, q):
-    v = sorted(v)
-    return v[min(len(v) - 1, int(q * len(v)))] if v else None
+    if not v:
+        return None
+    v, at = sorted(v), q * (len(v) - 1)
+    low = int(at)
+    return v[low] + (at - low) * (v[min(low + 1, len(v) - 1)] - v[low])
 
 
 def numbers(strokes, which):
@@ -563,7 +589,8 @@ def numbers(strokes, which):
     drawn_in = [r for r in pots if r["drawn_pocket"] >= 0]
     return {"strokes": len(rows), "measured": len(e), "median_deg": quantile(e, 0.5), "p90_deg": quantile(e, 0.9),
             "over_10deg": sum(v > 10 for v in e), "under_2deg": sum(v <= 2 for v in e),
-            "other_ball": sum(not r["same_ball"] for r in rows),
+            "other_ball": sum(r["same_ball"] is False for r in rows),
+            "not_measured": sum(r["same_ball"] is None for r in rows),
             "cue_off": sum(r["cue_first"] is not None for r in rows),
             "pocket_verdicts": len(pots), "pocket_right": sum(r["pocket_ok"] for r in pots),
             "drawn_in": len(drawn_in), "drawn_in_right": sum(r["pocket_ok"] for r in drawn_in)}
@@ -573,6 +600,7 @@ def numbers_text(n):
     show = lambda v: ml.NOT_MEASURED if v is None else f"{v:.1f}°"  # noqa: E731
     return (f"{n['strokes']} ضربة؛ اتجاه الكرة المستهدفة: وسيط {show(n['median_deg'])}، p90 {show(n['p90_deg'])}، "
             f"≤2° {n['under_2deg']} من {n['measured']}، >10° {n['over_10deg']}؛ كرة أخرى {n['other_ball']}؛ "
+            f"غير مقاس {n['not_measured']}؛ "
             f"حكم الجيب الصحيح {n['pocket_right']} من {n['pocket_verdicts']} (رُسم داخلًا {n['drawn_in']}، دخل {n['drawn_in_right']})")
 
 
@@ -655,7 +683,7 @@ def table(rows, head):
 
 def severity(stroke):
     r = stroke["now"] or stroke["shown"]
-    return (stroke["wrong"], (r["pocket_ok"] is False) * 8 + (not r["same_ball"]) * 20 + min(30.0, abs(r["struck_deg"] or 0.0)))
+    return (stroke["wrong"], (r["pocket_ok"] is False) * 8 + (r["same_ball"] is False) * 20 + min(30.0, abs(r["struck_deg"] or 0.0)))
 
 
 def page(title, strokes, left_out, pictures=True):
@@ -695,6 +723,9 @@ def write_totals(folder):
     strokes, left = [], Counter()
     matches = []
     for path in sorted(folder.glob(f"{ml.PREFIX}*.json")):
+        number = path.stem[len(ml.PREFIX):]
+        if number.isdigit() and not counts_in_totals(int(number)):
+            continue
         result = json.loads(path.read_text(encoding="utf-8"))
         if result.get("format") != FORMAT or not counts_in_totals(result["match"]):
             continue
diff --git a/tools/tests/test_shot_diagnosis.py b/tools/tests/test_shot_diagnosis.py
index 4cec6ca..184335c 100644
--- a/tools/tests/test_shot_diagnosis.py
+++ b/tools/tests/test_shot_diagnosis.py
@@ -42,6 +42,13 @@ class Deviation(unittest.TestCase):
         self.assertIsNone(sd.first_deviation(sd.walk(self.LINE, points)))
 
 
+    def test_the_last_two_readings_off_the_line_are_a_deviation(self):
+        points = along((300, 1500), (700, 1100))
+        points[-2:] = [(t, x + 9, y + 9) for t, x, y in points[-2:]]
+        line = [(300.0, 1500.0, "start"), (900.0, 900.0, "ball")]
+        self.assertEqual(sd.first_deviation(sd.walk(line, points))["t"], points[-2][0])
+
+
 class StruckDirection(unittest.TestCase):
     def test_the_first_direction_stops_at_the_first_rail(self):
         # Towards the left rail 60 px away, then back off it.
@@ -110,7 +117,54 @@ class Measure(unittest.TestCase):
         self.assertTrue(sd.launched({"cue_to_hit": along((300, 1500), (700, 1100), n=12)}))
 
 
+    TO_BALL = {"cue": [(300.0, 1500.0, "start"), (700.0, 1100.0, "ball")], "struck": [(727.0, 1073.0, "start"), (800.0, 1000.0, "pocket")]}
+
+    def unseen(self, cue, after=()):
+        return {"cue_to_hit": cue, "cue": list(cue) + list(after), "hit": None}
+
+    def test_a_ball_whose_track_was_lost_is_not_another_ball(self):
+        # قيم-0049 #2, #15 and #39: the cue ball ran on its line, then a striped ball's white was taken for it.
+        r = sd.measure(self.TO_BALL, self.unseen(along((300, 1500), (500, 1300))))
+        self.assertIsNone(r["same_ball"])
+        self.assertFalse(sd.is_wrong(r))
+        n = sd.numbers([{"shown": r}], "shown")
+        self.assertEqual((n["other_ball"], n["not_measured"]), (0, 1))
+
+    def test_a_cue_ball_that_runs_past_the_drawn_ball_missed_it(self):
+        way = along((300, 1500), (700, 1100))
+        r = sd.measure(self.TO_BALL, self.unseen(way, along((710, 1090), (830, 970), n=5, t0=0.4)))
+        self.assertIs(r["same_ball"], False)
+        self.assertTrue(sd.is_wrong(r))
+
+    def test_readings_after_the_touch_are_not_the_cue_balls_way_to_it(self):
+        # قيم-0049 #38: the turn after the touch was counted as 21 px off the line.
+        cue = along((300, 1500), (690, 1110)) + [(0.31, 668.0, 1085.0), (0.335, 646.0, 1060.0)]
+        self.assertEqual(sd.until_touch(cue, 727.0, 1073.0), cue[:-2])
+
+    def test_the_engine_plays_from_the_ball_center_the_line_was_drawn_with(self):
+        m = type("Motion", (), {"power": 0.5, "spin_x": 0.0, "spin_y": 0.0})()
+        seen = {"others": [(727.6, 1072.1), (400.0, 900.0)], "hit": {"x": 727.6, "y": 1072.1}}
+        row = sd.stroke_row("k", self.TO_BALL, m, seen)
+        self.assertEqual(row[8:10], ["727.000", "1073.000"])
+        self.assertEqual(row[11], "400.00:900.00")
+        seen["hit"] = {"x": 400.0, "y": 900.0}
+        self.assertEqual(sd.stroke_row("k", self.TO_BALL, m, seen)[8:10], ["400.000", "900.000"])
+
+
+class Numbers(unittest.TestCase):
+    def test_quantiles_of_a_few_strokes_lie_between_them(self):
+        v = [1.0, 2.0, 3.0, 4.0, 5.0, 16.0]
+        self.assertAlmostEqual(sd.quantile(v, 0.5), 3.5)
+        self.assertAlmostEqual(sd.quantile(v, 0.9), 10.5)
+        self.assertIsNone(sd.quantile([], 0.5))
+
+
 class Runs(unittest.TestCase):
+    def test_the_held_out_match_is_not_even_read_for_the_totals(self):
+        with tempfile.TemporaryDirectory() as folder:
+            (Path(folder) / f"{sd.ml.PREFIX}0039.json").write_text("not json", encoding="utf-8")
+            self.assertEqual(sd.write_totals(Path(folder))["matches"], [])
+
     def test_help_is_written_to_a_file_too(self):
         got = subprocess.run([sys.executable, sd.__file__, "--help"], capture_output=True,
                              env={**os.environ, "PYTHONIOENCODING": "cp1252"})
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-16b\astra2\results.txt

```
## C++ pipeline, same recorded frames, acc6a2a (acc) and this change (fin)
all
   acc      n 335 dir n 285 med 1.62 p75 3.72 p90 11.15 <=2 164 (54%) >5 51 >10 31 | not the ball 19 {'other ball': 17, 'no ball': 2} | aim med 0.036 p90 0.107 >.15 18
   fin      n 335 dir n 288 med 0.97 p75 2.66 p90 6.33 <=2 194 (64%) >5 38 >10 22 | not the ball 15 {'other ball': 13, 'no ball': 2} | aim med 0.018 p90 0.081 >.15 5
<40
   acc      n 195 dir n 193 med 1.87 p75 4.11 p90 14.18 <=2 101 (52%) >5 37 >10 23 | not the ball 2 {'other ball': 1, 'no ball': 1} | aim med 0.037 p90 0.114 >.15 11
   fin      n 195 dir n 193 med 1.33 p75 3.14 p90 8.10 <=2 122 (63%) >5 28 >10 18 | not the ball 2 {'other ball': 2} | aim med 0.017 p90 0.069 >.15 2
40-47
   acc      n 119 dir n 73 med 1.28 p75 2.77 p90 5.96 <=2 53 (60%) >5 9 >10 6 | not the ball 16 {'other ball': 15, 'no ball': 1} | aim med 0.030 p90 0.099 >.15 6
   fin      n 119 dir n 75 med 0.43 p75 1.07 p90 3.83 <=2 60 (68%) >5 7 >10 4 | not the ball 13 {'other ball': 11, 'no ball': 2} | aim med 0.022 p90 0.093 >.15 3
48
   acc      n 8 dir n 7 med 1.59 p75 2.23 p90 3.65 <=2 5 (62%) >5 1 >10 0 | not the ball 1 {'other ball': 1} | aim med 0.062 p90 0.103 >.15 0
   fin      n 8 dir n 8 med 1.92 p75 2.42 p90 4.44 <=2 4 (50%) >5 1 >10 0 | not the ball 0 {} | aim med 0.027 p90 0.050 >.15 0
49
   acc      n 13 dir n 12 med 2.56 p75 7.10 p90 10.87 <=2 5 (42%) >5 4 >10 2 | not the ball 0 {} | aim med 0.055 p90 0.130 >.15 1
   fin      n 13 dir n 12 med 0.60 p75 4.23 p90 7.70 <=2 8 (67%) >5 2 >10 0 | not the ball 0 {} | aim med 0.014 p90 0.049 >.15 0
p<.6
   acc      n 86 dir n 75 med 1.56 p75 3.27 p90 5.58 <=2 46 (59%) >5 10 >10 4 | not the ball 3 {'other ball': 3} | aim med 0.041 p90 0.169 >.15 8
   fin      n 86 dir n 77 med 0.64 p75 1.35 p90 3.65 <=2 61 (78%) >5 6 >10 3 | not the ball 1 {'other ball': 1} | aim med 0.017 p90 0.073 >.15 2
.6-.9
   acc      n 131 dir n 116 med 1.60 p75 3.53 p90 10.76 <=2 65 (54%) >5 21 >10 13 | not the ball 5 {'other ball': 4, 'no ball': 1} | aim med 0.035 p90 0.100 >.15 6
   fin      n 131 dir n 117 med 1.33 p75 3.24 p90 8.66 <=2 74 (61%) >5 18 >10 10 | not the ball 4 {'no ball': 1, 'other ball': 3} | aim med 0.021 p90 0.089 >.15 3
>=.9
   acc      n 118 dir n 94 med 1.70 p75 4.52 p90 18.47 <=2 53 (50%) >5 20 >10 14 | not the ball 11 {'other ball': 10, 'no ball': 1} | aim med 0.034 p90 0.097 >.15 4
   fin      n 118 dir n 94 med 1.13 p75 2.93 p90 7.88 <=2 59 (57%) >5 14 >10 9 | not the ball 10 {'other ball': 9, 'no ball': 1} | aim med 0.018 p90 0.076 >.15 0

## by rails drawn before the ball
direct
   acc      n 36 dir n 26 med 0.84 p75 2.09 p90 3.97 <=2 19 (63%) >5 1 >10 1 | not the ball 4 {'other ball': 4} | aim med 0.036 p90 0.264 >.15 5
   fin      n 36 dir n 29 med 0.26 p75 0.38 p90 0.50 <=2 28 (97%) >5 1 >10 1 | not the ball 0 {} | aim med 0.016 p90 0.100 >.15 2
1 rail
   acc      n 157 dir n 144 med 1.52 p75 2.85 p90 6.00 <=2 87 (58%) >5 18 >10 7 | not the ball 5 {'other ball': 5} | aim med 0.034 p90 0.096 >.15 4
   fin      n 157 dir n 143 med 0.93 p75 2.13 p90 4.01 <=2 103 (69%) >5 10 >10 5 | not the ball 6 {'other ball': 6} | aim med 0.015 p90 0.049 >.15 1
2 rails
   acc      n 61 dir n 48 med 1.90 p75 3.64 p90 10.42 <=2 26 (51%) >5 9 >10 5 | not the ball 3 {'other ball': 3} | aim med 0.031 p90 0.096 >.15 3
   fin      n 61 dir n 49 med 1.33 p75 3.36 p90 6.75 <=2 27 (53%) >5 7 >10 3 | not the ball 2 {'other ball': 2} | aim med 0.023 p90 0.080 >.15 0
3+ rails
   acc      n 81 dir n 67 med 2.61 p75 11.13 p90 24.79 <=2 32 (43%) >5 23 >10 18 | not the ball 7 {'other ball': 5, 'no ball': 2} | aim med 0.048 p90 0.128 >.15 6
   fin      n 81 dir n 67 med 1.83 p75 6.08 p90 22.38 <=2 36 (49%) >5 20 >10 13 | not the ball 7 {'no ball': 2, 'other ball': 5} | aim med 0.027 p90 0.097 >.15 2

## paired, bootstrap over matches
n 302 better by >0.2: 156 worse by >0.2: 83 better >2: 51 worse >2: 15
sign test p 2.7e-06
bootstrap over matches: median change -0.65 [-1.01, -0.27]; <=2 share +9.9 [+4.2, +15.2]
matches better/worse in mean: 27 8
LOST (<=2 before, >5 now): [('0030@446.39', 0.2, 19.3)]
WON: [('0041@626.20', 30, 0.0), ('0046@309.62', 30, 0.1), ('0047@99.76', 30, 0.2), ('0003@252.52', 7.7, 0.3), ('0008@1755.75', 11.1, 0.3), ('0009@238.08', 5.7, 0.9), ('0016@251.04', 10.2, 2.0), ('0017@32.25', 14.7, 0.3), ('0019@291.83', 19.1, 1.3), ('0019@762.42', 21.3, 0.7), ('0026@633.73', 30, 0.7), ('0030@132.31', 30, 0.3), ('0049#25', 11.2, 0.8)]
other ball:
  0040@127.37 p 0.98 rails? other ball -> other ball aim 0.045

## line movement between neighbouring frames of a held charge
acc strokes 369 frame pairs 12383 | aim moved >0.02: 1269 >0.1: 359 | struck dir moved >0.5: 1034 >2: 416 >10: 104 | ball changed 64
fin strokes 369 frame pairs 12383 | aim moved >0.02: 45 >0.1: 0 | struck dir moved >0.5: 174 >2: 63 >10: 3 | ball changed 17

## held strokes of 0048/0049: (state, struck direction error deg, aim error deg) acc, fin
0048#1 [('ok', 1.9, 0.062), ('ok', -0.9, -0.033)]
0048#2 [('ok', 1.5, None), ('ok', 1.8, None)]
0048#4 [('ok', -0.5, -0.014), ('ok', 1.4, 0.008)]
0048#9 [('ok', -2.6, 0.108), ('ok', -2.1, 0.027)]
0048#13 [('ok', -0.9, 0.099), ('ok', 0.4, 0.028)]
0048#14 [('ok', -1.6, 0.049), ('ok', -2.2, 0.008)]
0048#15 [('other ball', None, 0.084), ('ok', -3.1, 0.076)]
0048#20 [('ok', -5.2, -0.048), ('ok', -7.7, -0.01)]
0049#1 [('ok', 0.0, 0.05), ('ok', 0.1, 0.014)]
0049#2 [('ok', -2.7, -0.054), ('ok', 0.1, 0.027)]
0049#3 [('ok', 0.5, -0.003), ('ok', 0.9, 0.014)]
0049#6 [('ok', None, 0.042), ('ok', None, 0.014)]
0049#18 [('ok', 3.4, -0.06), ('ok', 0.4, -0.014)]
0049#23 [('ok', -8.0, -0.023), ('ok', -8.0, 0.007)]
0049#24 [('ok', -15.3, -0.093), ('ok', 9.1, -0.117)]
0049#25 [('ok', -11.2, 0.396), ('ok', -0.8, -0.05)]
0049#29 [('ok', -0.5, None), ('ok', -0.1, None)]
0049#31 [('ok', -6.8, -0.097), ('ok', -4.7, -0.038)]
0049#35 [('ok', 2.4, -0.056), ('ok', 4.1, 0.014)]
0049#39 [('ok', 0.9, 0.014), ('ok', -0.4, -0.016)]
0049#54 [('ok', -1.8, -0.133), ('ok', -0.1, -0.006)]

## timing, 3 runs, per-frame median
2026-12-16_12-29-06 o all med 13.34 p95 18.51 | line frames med 13.65 p95 17.76 | prediction stage med 0.37 p95 1.67
2026-12-16_12-29-06 n all med 13.85 p95 18.92 | line frames med 14.30 p95 18.65 | prediction stage med 1.30 p95 2.77
  paired change on line frames: mean +0.67 med +0.65 p95 +2.50 ms
2026-12-16_12-24-00 o all med 12.42 p95 17.27 | line frames med 13.14 p95 18.15 | prediction stage med 0.40 p95 1.58
2026-12-16_12-24-00 n all med 12.98 p95 18.78 | line frames med 13.93 p95 19.71 | prediction stage med 1.27 p95 2.82
  paired change on line frames: mean +0.84 med +0.85 p95 +2.53 ms
```

