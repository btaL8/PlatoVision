[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.

## الطلب

# Independent analysis: rails, kick shots, ball contact and the drawn line vs the real path

You are reviewing PlatoVision. It draws, before each stroke of a phone pool game, the cue ball's path (through rails) and the struck ball's path to a pocket. Claude has measured new data and wants your INDEPENDENT analysis. Claude's own reading is deliberately not given. Work from the attached data; read repository files only if you must (names below).

## What the owner asks (all six, at full depth)
1. Rail physics on all four rails, from one rail to four or more, at every angle, charge and side spin (full, half, none).
2. Match the drawn line to the real path frame by frame: from the cue's launch through each rebound and contact, then the struck ball to the pocket or the end of its drawn path.
3. Find where divergence first starts. Separate aim-reading/drawing errors from physics/collision errors and from accumulation between rails.
4. Investigate, at depth, why the ball-contact "delay" fits about 4 ms in one session (قيم-0041) and 15 ms elsewhere. Also cover rebound depth and the effect of charge, speed and residual spin after each rail.
5. The struck ball's accuracy when it rebounds off rails, especially side cuts left/right/up/down, and how right the "goes in" prediction is.
6. Improve the power advisor so it recommends the charge that best achieves the right path into the pocket.

Goal: the owner can rely on the drawn line anywhere on the table, at any angle, charge and spin, without guessing compensation. Constraints:
- No law tuned to particular strokes.
- Prove every change on data not used to fit it.
- No regression on accurate cases or on frame time (the live preview runs at about 11-12 ms per frame).

## Data sets
- Screen 1080x2460. Ball radius R = 20.4 px; touch distance 2R = 40.8 px. Table rect (190, 638, 698, 1360).
- Rail lines for ball centres: left x = 190 + 0.0482324·698, right x = 190 + 0.9532153·698, top y = 638 + 0.0206329·1360, bottom y = 638 + 0.9733794·1360.
- Video at about 40 fps (frame interval about 25 ms). Ball centres are fitted to the outline (sub-pixel; about 0.1-0.5 px noise on still balls).
- **dev:** owner strokes of matches 0001-0038. All current laws were fitted on these.
- **fresh:** owner strokes of 0040, 0041 and 0042, recorded 2026-12-15 on the current physics. No law was fitted on them.
  - 0040 and 0041 are natural play.
  - 0042 is a designed set: half/full side spin at charge 0.7 and 1.0 around 3-4 rails, and two-rails-then-ball kicks with none/full-left/full-right spin.
- 0039 is reserved as a final held-out test. It is not attached.
- **Units:** the side-spin dial reads about 0.0091 at centre and about 0.60 at full; half spin reads 0.30-0.48. Vertical spin: about −0.59 is full draw, +0.58 full follow. Charge 0-1 (0.98 is full).

## Attached files
- **`framematch_fresh.txt`:** fresh strokes (92). Each tracked cue-ball frame is placed on the line drawn at launch (the live line, current physics).
  - Lists where the first frame more than 5 px off the line falls: the launch leg, or the leg after rail k.
  - For each leg, the least-squares fit offset = a + tan(b)·s: a is the parallel shift at the leg start (px), b the angle error (deg).
  - Also: the arrival miss at the struck ball (lateral, px, extrapolated to the drawn contact point), and the struck ball's first-leg angle error against its drawn path.
- **`rails.csv`:** one row per observed cue-ball rail contact with clean straight legs on both sides (dev + fresh). The cue path is cut where it meets a ball.
  - `order`: rail number along the path. `rail`: left/right/top/bottom.
  - `in_angle`: deg from the rail normal. `speed_in`: px/s just before the rail.
  - `spin_in`: the side spin the engine law carries into this rail, in its own units.
  - `local_err`: the engine's exit direction minus the observed one (deg), given the OBSERVED incoming direction and the carried spin.
  - `depth_err`: observed turning point depth minus the engine's depth (px, + = deeper into the rail).
  - `hit_along_err`: px along the rail.
  - `in_err_drawn` / `out_err_drawn`: the drawn line's in/out direction minus the observed one at that rail, when the drawn path met the same rail in the same order. In dev these drawn lines come from older builds, so use them only for fresh.
- **`contacts.csv`:** 327 first ball-ball contacts (dev + fresh). Observed only; no engine output.
  - `v`: cue speed just before contact (px/ms, mean over the last ≤6 tracked points before the cue comes within 2.3R of the struck ball).
  - `b`: impact parameter (px).
  - `cut`: cut angle (deg) at touch, where the cue centre on its incoming fitted line is 2R from the struck ball's resting centre.
  - `dev`: the struck ball's first-leg direction minus the line of centres at touch (deg; + = thinner cut, i.e. rotated away from the cue's travel).
  - `tau`: ms of the cue's travel past touch, along its incoming line, at which the line of centres would point where the struck ball went.
  - `Dstar`: the centre distance at that point (px). `delta` = tau·v (px).
  - `cue_after`: the cue ball's direction just after contact against the tangent at touch (deg, + = same sense as dev).
  - `outcome`: what the struck ball did.
- **`contacts_summary.txt`:** the same, summarised by match, speed, cut and spin.

## Engine code that matters (repository, read-only)
- `PlatoVision/PhysicsEngine.cpp`:
  - `noticedContactNormal` (about line 150): the struck ball leaves along the line of centres taken halfway along a run of `min(speed·0.015 s, overlap)` past touch. Speed is the modelled arrival speed.
  - `contactDistance`: 2R.
  - The ball-contact branch is around line 600.
- `PlatoVision/ReboundCalibration.cpp`:
  - `contactDepth` (about line 805): turning depth 3.63 px per 1000 px/s of normal speed, zero at 930 px/s.
  - `cueRebound` and `adjustDirection`: the rail law, a friction law with two couplings (e 0.94659, μ 0.19471, κ_t 1.77776, κ_s 1.60717). Dial zero 0.0091; full spin 0.80784 at 0.5915 from zero.
  - The struck ball uses `cueRebound` without spin and without depth.
- `PlatoVision/PowerAdvisor.h/.cpp`:
  - samples charges and picks the one with the most room (deg) into the pocket;
  - the range keeps at least 1° of room;
  - "confident" needs: 1° room, a path ≤ 24.5R, no bank, ≤ 2 cue rails, and no spin.
- `docs/collab/SHARED-MEMORY.md` §2 has the law table, if you need history.

## What Claude needs from you
1. **An error budget** along the chain, from the data: launch → each rail (angle vs turning point) → arrival at the struck ball → contact → struck ball's rails → pocket. Say which link dominates the owner's misses, for which strokes (charge, spin, rails, cut), and how errors propagate. For example, how many degrees of struck-ball direction one px of arrival miss or one ms of contact timing produces, as a function of cut angle.
2. **Ball contact.** What generative model of the game's collision explains `contacts.csv`, including 0041 against the rest, the dependence of `tau`/`delta` on speed and cut, and `cue_after`? Give models you can tell apart with the attached data, the test that separates them, and the result if you can compute it. Then give the predictor of the struck ball's direction that minimises held-out error, with how to fit it on dev and test it on fresh.
   - **Live:** the struck ball is not tracked; the cue ball is, before and after the contact, and at its rails. Can the session's contact behaviour be learned live from what is tracked? How, and with what failure risk?
3. **Rails.** Is the turning-point error (`depth_err`, and the parallel shifts in `framematch_fresh.txt`) systematic, so a law could fix it? Or is it irreducible per-stroke scatter? Treat charge, speed, angle, rail, spin and session.
   - Is the exit-angle law adequate at rails 1-4+ for none/half/full spin?
   - Is the half-spin data (0042) consistent with the law's interpolation between none and full?
4. **Showing what cannot be predicted.** If part of the error is irreducible per stroke, how should the line show it so the owner does not guess? For example, a band or fan for the struck ball, with honest pot odds. Give the computation, its frame-time cost, and how to verify the band's calibration (coverage) held out.
5. **Struck ball rebounds and pot verdicts:** what to measure and change.
6. **Power advisor:** the objective it should optimise, given the answers above.
7. **Pitfalls** in Claude's measurements, e.g. the bias of the `tau` estimator for thick cuts, 40 fps sampling, and tracker noise. Say which numbers above you do not trust and why.
8. **The fewest extra recordings** that would settle what the data cannot. Describe them concretely: positions, charges, spins, counts.

Be quantitative. Do your own computations on the attached CSVs where you can. Give formulas and constants. For each proposal, give the held-out test that would prove it, and what result would reject it.

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-rails\framematch_fresh.txt

```
92 strokes, matches 40-42; first frame more than 5 px off the drawn cue path:
  all        n= 92  on line 59, rail 1 shift 14, rail 2 shift 5, launch leg 5, rail 1 angle 4, rail 3+ shift 2, rail 2 angle 2, rail 3+ angle 1
  no spin    n= 54  on line 44, launch leg 3, rail 1 angle 2, rail 1 shift 2, rail 2 angle 2, rail 2 shift 1
  half spin  n= 14  rail 1 shift 7, on line 4, rail 2 shift 1, rail 3+ angle 1, rail 3+ shift 1
  full spin  n= 24  on line 11, rail 1 shift 5, rail 2 shift 3, rail 1 angle 2, launch leg 2, rail 3+ shift 1
  <0.5       n= 12  on line 12
  0.5-0.8    n= 28  on line 20, rail 1 shift 3, launch leg 2, rail 2 shift 2, rail 1 angle 1
  >=0.8      n= 52  on line 27, rail 1 shift 11, rail 1 angle 3, rail 2 shift 3, launch leg 3, rail 3+ shift 2, rail 2 angle 2, rail 3+ angle 1
  0 rails    n= 45  on line 40, launch leg 5
  1 rail     n= 12  on line 9, rail 1 angle 2, rail 1 shift 1
  2 rails    n=  7  on line 3, rail 1 shift 2, rail 1 angle 1, rail 2 angle 1
  3+ rails   n= 28  rail 1 shift 11, on line 7, rail 2 shift 5, rail 3+ shift 2, rail 1 angle 1, rail 3+ angle 1, rail 2 angle 1

per leg (k = after k rails): |a| parallel shift px, |b| angle deg, by power (median, n)
  leg 0  0.5-0.8 n= 26 |a|   0.10 |b|   0.04  a   0.03
  leg 0  <0.5    n= 11 |a|   0.10 |b|   0.13  a   0.05
  leg 0  >=0.8   n= 51 |a|   0.10 |b|   0.03  a  -0.03
  leg 1  0.5-0.8 n= 13 |a|   3.23 |b|   0.04  a  -1.77
  leg 1  >=0.8   n= 32 |a|   3.19 |b|   0.06  a   1.00
  leg 2  0.5-0.8 n=  8 |a|   4.81 |b|   0.06  a   3.54
  leg 2  >=0.8   n= 25 |a|   5.20 |b|   0.11  a  -1.46
  leg 3  0.5-0.8 n=  6 |a|   5.14 |b|   0.08  a  -3.85
  leg 3  >=0.8   n= 22 |a|   4.99 |b|   0.06  a   3.11
  leg 4+ >=0.8   n=  2 |a|   3.70 |b|   1.08  a  -2.35

arrival miss at the struck ball (px): n=64 median |b|   0.46
   0 rails  n= 44 median   0.34  >10px 0
   1 rail   n= 10 median   1.99  >10px 0
   2+ rails n= 10 median   4.97  >10px 0

struck ball: n=60
  first frame >5 px off: {'leg 0 (contact)': 50, 'on line': 9, 'after its rail 2': 1}
  first leg angle |b| median   4.97  n=53  >2deg 39
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-rails\contacts_summary.txt

```
observed contact: dev = struck direction minus line of centres at touch (+ thinner)
  all              n=327 dev med   2.85 IQR [ -0.52,  6.48] | tau(ms, cut>12) n=214 med    7.2 IQR [   1.4,  13.6] | cue_after med  13.74 n=229
by match group:
  0001             n= 11 dev med   3.77 IQR [  2.31,  8.39] | tau(ms, cut>12) n=  8 med   11.4 IQR [  10.3,  14.7] | cue_after med  12.25 n=10
  0002             n=  6 dev med   0.77 IQR [ -1.53,  4.09] | tau(ms, cut>12) n=  3 med   14.4 IQR [   1.1,  78.1] | cue_after med  22.96 n=3
  0003             n=  6 dev med   1.71 IQR [ -3.16, 10.58] | tau(ms, cut>12) n=  3 med    8.3 IQR [   5.0,  38.8] | cue_after med  16.68 n=4
  0004             n=  9 dev med   3.17 IQR [  1.19,  5.16] | tau(ms, cut>12) n=  7 med    8.8 IQR [   2.4,  16.5] | cue_after med   6.34 n=7
  0005             n=  9 dev med   3.23 IQR [ -0.54,  6.47] | tau(ms, cut>12) n=  6 med    9.5 IQR [   5.1,  25.8] | cue_after med  19.44 n=6
  0006             n=  5 dev med   4.47 IQR [  2.85,  7.48] | tau(ms, cut>12) n=  2 med   70.0 IQR [  27.9, 112.0] | cue_after med  18.44 n=5
  0007             n=  9 dev med   4.51 IQR [  3.18,  7.60] | tau(ms, cut>12) n=  5 med   11.3 IQR [   9.3,  16.7] | cue_after med  24.43 n=7
  0008             n= 24 dev med   2.22 IQR [ -2.26,  6.10] | tau(ms, cut>12) n= 15 med    4.5 IQR [  -3.0,  11.5] | cue_after med  14.01 n=16
  0009             n=  6 dev med   3.15 IQR [  0.05,  7.92] | tau(ms, cut>12) n=  4 med    7.2 IQR [   6.1,  14.9] | cue_after med  13.78 n=5
  0010             n=  1 dev med  -1.34 IQR [ -1.34, -1.34] | tau(ms, cut>12) n=  0 med    nan IQR [   nan,   nan] | cue_after med    nan n=0
  0011             n= 11 dev med   4.71 IQR [ -1.94, 10.10] | tau(ms, cut>12) n=  8 med    9.6 IQR [   6.8,  22.5] | cue_after med  10.77 n=6
  0012             n=  9 dev med   3.30 IQR [  0.43,  4.37] | tau(ms, cut>12) n=  4 med    7.6 IQR [   5.9,  18.0] | cue_after med   5.70 n=7
  0013             n= 12 dev med   4.20 IQR [ -2.82, 10.85] | tau(ms, cut>12) n=  7 med   17.4 IQR [  -1.5,  31.5] | cue_after med  20.69 n=8
  0014             n= 10 dev med   3.13 IQR [  0.73,  4.27] | tau(ms, cut>12) n=  8 med    6.5 IQR [   2.1,  14.4] | cue_after med  10.50 n=8
  0015             n=  9 dev med   4.66 IQR [  1.56,  6.94] | tau(ms, cut>12) n=  7 med    5.9 IQR [   1.7,  12.0] | cue_after med  12.93 n=8
  0016             n= 16 dev med   3.64 IQR [  0.25,  8.42] | tau(ms, cut>12) n= 15 med    9.3 IQR [   0.5,  14.8] | cue_after med  20.58 n=9
  0017             n=  2 dev med  -0.45 IQR [ -1.24,  0.34] | tau(ms, cut>12) n=  2 med   -4.1 IQR [  -8.6,   0.5] | cue_after med  21.83 n=2
  0018             n=  5 dev med   1.28 IQR [ -0.96,  1.29] | tau(ms, cut>12) n=  4 med   -1.8 IQR [  -5.2, 975.8] | cue_after med -14.09 n=2
  0019             n= 11 dev med  -1.36 IQR [ -3.85, 10.19] | tau(ms, cut>12) n=  7 med   -3.6 IQR [  -9.5,  13.7] | cue_after med   9.22 n=7
  0020             n=  8 dev med   7.02 IQR [  6.63, 10.25] | tau(ms, cut>12) n=  6 med   10.5 IQR [   6.0,  14.2] | cue_after med  13.05 n=5
  0021             n= 12 dev med   0.52 IQR [ -0.69,  6.26] | tau(ms, cut>12) n=  6 med    5.0 IQR [  -5.1,  22.8] | cue_after med   8.61 n=10
  0022             n=  1 dev med   4.91 IQR [  4.91,  4.91] | tau(ms, cut>12) n=  0 med    nan IQR [   nan,   nan] | cue_after med  21.69 n=1
  0023             n=  9 dev med   4.18 IQR [  2.36, 10.18] | tau(ms, cut>12) n=  6 med    7.4 IQR [   3.3,  20.0] | cue_after med  23.23 n=7
  0024             n= 10 dev med   3.93 IQR [ -3.14,  9.89] | tau(ms, cut>12) n=  6 med   11.0 IQR [   4.2,  15.4] | cue_after med  24.28 n=7
  0025             n=  6 dev med   5.18 IQR [  2.36,  6.02] | tau(ms, cut>12) n=  2 med    5.6 IQR [   3.5,   7.7] | cue_after med   8.40 n=5
  0026             n=  8 dev med   3.80 IQR [ -0.35,  9.69] | tau(ms, cut>12) n=  5 med   11.2 IQR [  -2.0,  12.4] | cue_after med  19.68 n=6
  0029             n=  6 dev med   4.40 IQR [ -1.52,  7.61] | tau(ms, cut>12) n=  5 med   15.2 IQR [   7.5,  16.9] | cue_after med   5.00 n=5
  0030             n= 12 dev med   4.94 IQR [  3.86,  7.87] | tau(ms, cut>12) n=  9 med    9.4 IQR [   3.7,  15.0] | cue_after med  18.21 n=8
  0031             n= 13 dev med   4.98 IQR [ -2.03,  6.16] | tau(ms, cut>12) n=  8 med    9.2 IQR [   7.3,  12.0] | cue_after med  13.88 n=8
  0038             n= 16 dev med   1.86 IQR [ -0.11,  4.44] | tau(ms, cut>12) n= 10 med    6.0 IQR [   0.9,  19.3] | cue_after med  20.89 n=13
  0040             n= 16 dev med   1.59 IQR [ -0.43,  7.46] | tau(ms, cut>12) n=  7 med    9.0 IQR [   8.0,  10.4] | cue_after med   8.18 n=10
  0041             n= 39 dev med   1.48 IQR [  0.14,  2.75] | tau(ms, cut>12) n= 29 med    1.7 IQR [   1.0,   2.9] | cue_after med   3.63 n=24
by cue speed at contact (px/ms):
  v 0-0.5          n= 51 dev med   1.38 IQR [ -1.68,  5.46] | tau(ms, cut>12) n= 36 med    2.8 IQR [  -5.2,  26.3] | cue_after med  20.78 n=31
  v 0.5-1          n=168 dev med   3.03 IQR [ -0.56,  6.63] | tau(ms, cut>12) n=105 med   10.1 IQR [   3.2,  15.4] | cue_after med  14.03 n=120
  v 1-1.5          n= 72 dev med   2.84 IQR [  0.25,  6.47] | tau(ms, cut>12) n= 45 med    4.5 IQR [   2.8,   7.8] | cue_after med   7.98 n=54
  v 1.5-2.5        n= 35 dev med   4.05 IQR [  1.48, 13.62] | tau(ms, cut>12) n= 27 med    2.5 IQR [   1.4,   8.8] | cue_after med   5.70 n=23
  v 2.5-9          n=  1 dev med   2.42 IQR [  2.42,  2.42] | tau(ms, cut>12) n=  1 med    0.8 IQR [   0.8,   0.8] | cue_after med   2.67 n=1
by cut angle:
  cut 0-10         n= 95 dev med   0.43 IQR [ -2.57,  3.77] | tau(ms, cut>12) n=  0 med    nan IQR [   nan,   nan] | cue_after med  22.89 n=40
  cut 10-25        n=119 dev med   3.18 IQR [ -0.34,  6.26] | tau(ms, cut>12) n=101 med    7.3 IQR [   0.5,  14.4] | cue_after med   9.61 n=97
  cut 25-40        n= 69 dev med   4.99 IQR [  1.41, 10.10] | tau(ms, cut>12) n= 69 med    8.2 IQR [   1.7,  13.6] | cue_after med  13.76 n=59
  cut 40-55        n= 33 dev med   3.82 IQR [  2.36,  7.71] | tau(ms, cut>12) n= 33 med    5.6 IQR [   1.7,   7.8] | cue_after med  11.61 n=24
  cut 55-90        n= 11 dev med   6.63 IQR [  2.31, 22.92] | tau(ms, cut>12) n= 11 med    4.5 IQR [   2.1,  16.7] | cue_after med  13.05 n=9
by side spin:
  none             n=239 dev med   2.86 IQR [ -0.11,  6.55] | tau(ms, cut>12) n=154 med    7.1 IQR [   1.7,  12.6] | cue_after med  13.23 n=165
  spin             n= 88 dev med   2.83 IQR [ -1.16,  5.98] | tau(ms, cut>12) n= 60 med    7.4 IQR [   0.4,  14.7] | cue_after med  13.75 n=64
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-rails\contacts.csv

```
key,match,power,sx,sy,rails,v,cut,b,dev,tau,Dstar,delta,cue_after,outcome
2026-12-04_20-01-41.mp4@29.60,0001,0.5049,-0.5783,-0.0055,1,0.9091,33.07,22.26,10.92,12.24,32.06,11.13,12.29,stopped
2026-12-04_20-01-41.mp4@98.95,0001,0.4397,0.0088,-0.0079,1,0.709,15.71,11.05,8.394,20.57,27.05,14.58,9.248,stopped
2026-12-04_20-01-41.mp4@122.83,0001,0.9805,0.0112,-0.0075,1,1.178,4.853,3.452,2.614,12.16,26.56,14.32,4.613,pocket
2026-12-04_20-01-41.mp4@135.34,0001,0.5896,0.0091,-0.0063,1,0.8407,7.803,5.547,3.773,15.94,27.64,13.4,32.01,pocket
2026-12-04_20-01-41.mp4@155.19,0001,0.6612,0.6007,-0.0079,1,0.912,54.43,33.24,18.21,14.67,34.82,13.38,25.7,stopped
2026-12-04_20-01-41.mp4@184.12,0001,0.873,0.0109,-0.0073,1,0.9831,16.99,11.92,6.625,11.95,29.76,11.75,7.228,pocket
2026-12-04_20-01-41.mp4@196.84,0001,0.6124,0.0101,-0.0063,1,0.7022,13.73,9.682,-1.022,-4.713,44.02,-3.31,12.22,stopped
2026-12-04_20-01-41.mp4@218.14,0001,0.5635,0.0109,-0.0073,1,0.7804,4.308,3.065,-4.832,,,,,pocket
2026-12-04_20-01-41.mp4@231.22,0001,0.9805,0.6011,-0.0079,2,1.727,64.94,36.96,2.308,1.032,40.08,1.782,3.751,stopped
2026-12-04_20-01-41.mp4@252.72,0001,0.57,0.0085,-0.0029,1,0.7879,17.54,12.31,4.497,10.84,32.82,8.538,26.42,pocket
2026-12-04_20-01-41.mp4@266.67,0001,0.4853,0.0118,-0.0073,1,0.3711,38.08,25.2,3.562,10.3,37.93,3.82,24.8,pocket
2026-12-04_20-48-25.mp4@25.26,0002,0.6417,0.0091,-0.0063,1,0.8882,26.6,18.27,0.6019,1.056,39.96,0.9376,1.026,pocket
2026-12-04_20-48-25.mp4@41.94,0002,0.7101,0.6011,-0.0079,1,0.6304,14.61,10.29,4.089,14.4,32.1,9.075,,stopped
2026-12-04_20-48-25.mp4@103.99,0002,0.6873,0.0109,-0.0073,1,0.6191,6.938,4.928,0.9335,7.84,35.99,4.854,22.96,stopped
2026-12-04_20-48-25.mp4@149.20,0002,0.9805,0.0109,-0.0073,3,0.526,21.21,14.78,-99.86,78.06,15.08,41.06,23.16,stopped
2026-12-04_20-48-25.mp4@165.73,0002,0.5603,0.0091,-0.0063,1,1.03,0.5856,0.4176,6.398,36.36,3.435,37.45,,stopped
2026-12-04_20-48-25.mp4@212.27,0002,0.5114,-0.5798,-0.0055,1,0.248,1.182,0.8415,-1.529,,,,,stopped
2026-12-04_21-37-53.mp4@48.00,0003,0.5081,0.0091,-0.0063,1,0.3283,25.48,17.58,10.58,38.81,29.87,12.74,20.78,pocket
2026-12-04_21-37-53.mp4@66.35,0003,0.7231,-0.5803,-0.0047,2,0.6123,43.89,28.33,3.128,4.976,38.72,3.047,12.58,stopped
2026-12-04_21-37-53.mp4@134.66,0003,0.443,0.0101,-0.0063,1,0.5751,5.109,3.633,-7.08,,,,,lost
2026-12-04_21-37-53.mp4@221.73,0003,0.9805,0.0091,-0.0063,1,1.922,59.53,35.17,22.92,8.341,35.47,16.03,29.77,pocket
2026-12-04_21-37-53.mp4@252.52,0003,0.772,0.0109,-0.0073,1,1.236,4.394,3.131,0.2981,2.102,38.27,2.598,,stopped
2026-12-04_21-37-53.mp4@553.08,0003,0.9805,0.0106,-0.0063,1,0.9886,5.353,3.807,-3.163,,,,-39.47,stopped
2026-12-04_21-52-42.mp4@179.07,0004,0.6645,0.0109,-0.0073,1,0.798,1.498,1.066,-0.804,,,,,pocket
2026-12-04_21-52-42.mp4@238.30,0004,0.9837,0.0091,-0.0063,1,1.32,19.48,13.63,2.561,3.685,36.31,4.865,3.788,stopped
2026-12-04_21-52-42.mp4@364.48,0004,0.6287,0.0091,-0.0063,1,0.9095,22.07,15.33,1.186,2.351,38.83,2.139,1.648,stopped
2026-12-04_21-52-42.mp4@419.29,0004,0.5472,0.0091,-0.0063,1,0.7718,27.66,18.97,8.249,12.95,32.34,9.995,8.85,pocket
2026-12-04_21-52-42.mp4@438.49,0004,0.9186,0.6011,-0.0079,1,0.6554,4.949,3.519,3.168,24.37,24.93,15.97,26.26,stopped
2026-12-04_21-52-42.mp4@518.21,0004,0.5212,0.0091,-0.0063,1,0.8752,64.08,36.75,21.92,17.47,36.84,15.29,,stopped
2026-12-04_21-52-42.mp4@538.48,0004,0.772,0.0117,-0.0075,1,0.7071,27.58,18.89,4.655,8.78,35.41,6.208,4.936,pocket
2026-12-04_21-52-42.mp4@654.21,0004,0.9805,-0.5798,-0.0055,3,0.4149,27.14,18.61,5.157,16.55,34.83,6.865,19.29,stopped
2026-12-04_21-52-42.mp4@818.41,0004,0.9805,-0.5798,-0.0055,4,0.5206,21.89,15.21,-0.8815,-3.362,42.43,-1.751,6.343,stopped
2026-12-04_22-09-55.mp4@23.02,0005,0.8827,0.0091,-0.0063,1,0.8482,0.4558,0.3246,1.24,,,,,timeout
2026-12-04_22-09-55.mp4@94.63,0005,0.8078,0.0091,-0.0063,1,1.042,22.73,15.77,6.465,9.035,32.32,9.418,7.242,pocket
2026-12-04_22-09-55.mp4@184.52,0005,0.9577,0.6011,-0.0079,1,1.226,18.18,12.73,3.225,5.128,34.88,6.289,21.18,stopped
2026-12-04_22-09-55.mp4@358.94,0005,0.5635,0.0118,-0.0073,1,0.5021,27.35,18.75,11.5,25.82,29.89,12.96,17.7,pocket
2026-12-04_22-09-55.mp4@372.49,0005,0.7003,0.0098,-0.0075,1,0.6598,5.269,3.747,-0.5425,-7.104,45.47,-4.688,,pocket
2026-12-04_22-09-55.mp4@455.21,0005,0.8306,-0.5853,-0.0055,3,0.7582,22.76,15.79,4.989,10.05,33.9,7.62,28.93,stopped
2026-12-04_22-09-55.mp4@706.72,0005,0.785,0.6011,-0.0079,3,0.4843,19.42,13.58,-3.555,-19.14,49.7,-9.269,13.95,stopped
2026-12-04_22-09-55.mp4@859.09,0005,0.9805,-0.5803,-0.0047,4,0.3138,36.36,24.22,10.54,32.63,33.17,10.24,26.43,stopped
2026-12-04_22-09-55.mp4@965.33,0005,0.9805,-0.5796,-0.0053,4,0.31,5.894,4.19,-1.684,-52.71,57.08,-16.34,,stopped
2026-12-05_08-43-38.mp4@16.32,0006,0.7394,0.0091,-0.0063,1,0.8681,10.99,7.781,7.482,19.31,24.55,16.76,18.44,stopped
2026-12-05_08-43-38.mp4@119.71,0006,0.7296,0.0193,-0.0129,1,0.6442,28.25,19.31,18.83,27.92,26.37,17.98,-0.06759,stopped
2026-12-05_08-43-38.mp4@240.74,0006,0.772,0.0091,-0.0063,1,1.2,9.051,6.428,2.849,8.211,31.17,9.85,26.94,stopped
2026-12-05_08-43-38.mp4@356.88,0006,0.4723,0.0091,-0.0063,1,0.6908,70.72,38.57,-101.8,112,74.63,77.38,18.67,lost
2026-12-05_08-43-38.mp4@523.28,0006,0.9805,0.0109,-0.0073,1,1.57,8.91,6.329,4.466,8.762,27.36,13.75,5.807,lost
2026-12-05_09-02-24.mp4@13.98,0007,0.5081,0.0117,-0.0079,1,0.4938,3.512,2.499,5.74,51.4,15.55,25.38,24.43,pocket
2026-12-05_09-02-24.mp4@31.70,0007,0.4691,0.0112,-0.0075,1,0.6469,13.75,9.699,-0.4938,-2.37,42.29,-1.533,12.49,stopped
2026-12-05_09-02-24.mp4@75.83,0007,0.8697,0.0091,-0.0063,1,1.153,55.42,33.64,27.9,16.69,33.87,19.25,45.42,stopped
2026-12-05_09-02-24.mp4@115.90,0007,0.5147,0.0101,-0.0063,1,0.7044,7.503,5.328,4.51,21.88,25.6,15.41,16.02,pocket
2026-12-05_09-02-24.mp4@124.01,0007,0.7948,0.0085,-0.0036,1,0.6493,11.04,7.814,-21.28,128.3,43.98,83.33,,pocket
2026-12-05_09-02-24.mp4@180.34,0007,0.8795,0.0091,-0.0063,1,1.284,20.36,14.19,8.015,9.323,29.87,11.97,8.695,stopped
2026-12-05_09-02-24.mp4@213.29,0007,0.4919,0.0091,-0.0063,1,0.6825,3.771,2.684,4.025,30.93,19.78,21.11,27.79,stopped
2026-12-05_09-02-24.mp4@249.62,0007,0.5342,0.0101,-0.0063,1,0.6459,19.68,13.74,7.601,18.23,29.98,11.77,,pocket
2026-12-05_09-02-24.mp4@402.82,0007,0.8664,0.0091,-0.0063,1,0.5059,20.15,14.06,3.179,11.29,35.49,5.713,27.64,pocket
2026-12-05_21-55-22.mp4@34.43,0008,0.8632,-0.5797,-0.0046,3,1.152,23.33,16.16,5.98,7.539,33.01,8.683,6.463,stopped
2026-12-05_21-55-22.mp4@87.60,0008,0.9609,0.6028,-0.0083,3,1.412,53.7,32.88,14.56,7.819,35.4,11.04,14.7,stopped
2026-12-05_21-55-22.mp4@182.91,0008,0.7622,-0.5788,-0.0047,3,0.744,21.18,14.74,-2.572,-7.712,46.2,-5.738,25.52,stopped
2026-12-05_21-55-22.mp4@285.29,0008,0.9805,-0.5821,-0.0061,3,1.211,63.73,36.59,7.3,4.526,38.69,5.482,7.709,pocket
2026-12-05_21-55-22.mp4@318.41,0008,0.9805,0.6022,-0.006,3,0.7588,31.82,21.51,1.09,1.883,39.59,1.429,22.18,stopped
2026-12-05_21-55-22.mp4@388.11,0008,0.7362,0.6007,-0.0079,1,1.127,19.86,13.86,-2.447,-5.162,46.32,-5.819,-1.467,stopped
2026-12-05_21-55-22.mp4@464.87,0008,0.9805,-0.5829,-0.0056,4,0.4716,29.89,20.33,-0.9476,-2.956,42.01,-1.394,13.74,pocket
2026-12-05_21-55-22.mp4@573.77,0008,0.4397,0.0091,-0.0063,0,0.9408,4.593,3.272,-2.525,,,,,stopped
2026-12-05_21-55-22.mp4@606.85,0008,0.5472,0.0109,-0.0073,0,0.7796,4.757,3.383,2.467,17.92,26.91,13.97,7.195,stopped
2026-12-05_21-55-22.mp4@661.60,0008,0.5049,0.0088,-0.0075,0,0.9866,2.93,2.088,4,23.94,17.31,23.62,,stopped
2026-12-05_21-55-22.mp4@884.08,0008,0.9805,-0.5829,-0.0056,4,0.7694,4.497,3.199,-6.353,,,,,stopped
2026-12-05_21-55-22.mp4@1093.80,0008,0.6743,0.6011,-0.0079,3,0.4908,48.74,30.67,-97.86,108.9,40.57,53.46,20.2,stopped
2026-12-05_21-55-22.mp4@1271.42,0008,0.5863,0.0091,-0.0063,1,0.547,2.623,1.87,3.897,44.71,16.47,24.46,25.52,pocket
2026-12-05_21-55-22.mp4@1328.45,0008,0.9805,0.0088,-0.0075,1,1.083,50.32,31.4,16.27,11.5,34.22,12.45,19.21,pocket
2026-12-05_21-55-22.mp4@1348.65,0008,0.7036,0.0091,-0.0063,1,0.9026,28.1,19.22,2.015,3.168,38.3,2.86,14.28,stopped
2026-12-05_21-55-22.mp4@1386.05,0008,0.9805,0.0112,-0.0075,1,0.819,3.458,2.465,-2.91,,,,,stopped
2026-12-05_21-55-22.mp4@1397.60,0008,0.9805,0.0101,-0.0063,1,0.8743,13.19,9.308,-2.259,-9.701,49.1,-8.482,-1.398,pocket
2026-12-05_21-55-22.mp4@1409.45,0008,0.671,0.0088,-0.0075,1,1.006,43.38,28.02,6.101,5.67,36.86,5.704,3.31,pocket
2026-12-05_21-55-22.mp4@1437.45,0008,0.9805,0.0088,-0.0075,1,0.8549,26.93,18.48,13.32,17.02,28.6,14.55,,stopped
2026-12-05_21-55-22.mp4@1462.27,0008,0.544,0.6011,-0.0079,1,0.6795,22.37,15.53,8.895,17.89,29.92,12.15,-17.77,stopped
2026-12-05_21-55-22.mp4@1495.89,0008,0.9805,0.0109,-0.0073,1,1.153,0.5924,0.4218,-1.457,,,,,pocket
2026-12-05_21-55-22.mp4@1563.01,0008,0.9805,-0.5803,-0.0047,3,1.093,1.06,0.7556,2.403,25.94,12.51,28.37,24.25,stopped
2026-12-05_21-55-22.mp4@1703.76,0008,0.9805,0.0091,-0.0063,1,0.9186,1.539,1.097,2.03,25.31,17.63,23.25,,pocket
2026-12-05_21-55-22.mp4@1755.75,0008,0.9805,-0.5798,-0.0055,3,1.416,19.49,13.62,2.824,3.738,35.85,5.294,,stopped
2026-12-06_10-15-39.mp4@23.34,0009,0.7199,0.0091,-0.0063,1,0.9396,41.28,26.91,5.87,6.057,36.71,5.692,8.995,stopped
2026-12-06_10-15-39.mp4@69.85,0009,0.5016,0.0109,-0.0073,1,0.9038,40.2,26.37,7.924,8.371,35.42,7.565,11.52,stopped
2026-12-06_10-15-39.mp4@115.32,0009,0.557,0.0085,-0.0034,1,0.6976,4.894,3.481,-5.132,,,,,pocket
2026-12-06_10-15-39.mp4@140.80,0009,0.7557,0.0091,-0.0063,1,0.8732,7.361,5.235,0.4302,2.592,38.62,2.263,17.77,stopped
2026-12-06_10-15-39.mp4@181.30,0009,0.5342,0.0101,-0.0063,1,0.7061,38.1,25.17,11.3,14.91,33.16,10.53,13.78,pocket
2026-12-06_10-15-39.mp4@238.08,0009,0.544,0.0102,-0.0044,1,0.6132,19.46,13.6,0.04762,0.1656,40.7,0.1015,25.29,stopped
2026-12-06_10-21-59.mp4@55.94,0010,0.8111,0.0101,-0.0063,1,0.8035,0.7377,0.5261,-1.345,,,,,pocket
2026-12-06_10-28-33.mp4@31.00,0011,0.4397,0.0109,-0.0073,1,0.4507,34.71,23.23,10.1,22.53,32.96,10.16,,stopped
2026-12-06_10-28-33.mp4@107.01,0011,0.9805,-0.5829,-0.0056,3,0.7796,10.21,7.233,-1.157,-6.715,45.96,-5.235,0.7038,stopped
2026-12-06_10-28-33.mp4@192.26,0011,0.5896,0.0091,-0.0063,1,1.247,37.13,24.63,10.57,8.116,33.3,10.12,,stopped
2026-12-06_10-28-33.mp4@303.14,0011,0.7231,0.0109,-0.0073,1,0.9737,8.317,5.91,-1.936,-12.75,53.18,-12.42,30.44,pocket
2026-12-06_10-28-33.mp4@330.82,0011,0.9805,0.0101,-0.0063,1,2.008,14.25,10.04,15.9,11.08,20,22.25,16.62,stopped
2026-12-06_10-28-33.mp4@370.92,0011,0.5244,0.0101,-0.0063,1,0.3443,20.11,14.03,-5.284,-42.65,54.82,-14.69,27.92,stopped
2026-12-06_10-28-33.mp4@413.57,0011,0.5635,0.0088,-0.0075,1,0.6405,3.639,2.594,-6.724,138.8,48.2,88.91,,pocket
2026-12-06_10-28-33.mp4@432.44,0011,0.5081,0.0091,-0.0063,1,0.1736,21.61,15.05,3.29,32.08,35.74,5.57,,stopped
2026-12-06_10-28-33.mp4@544.40,0011,0.9674,0.0118,-0.0073,1,1.035,25.46,17.54,4.992,6.765,34.61,7.004,4.929,pocket
2026-12-06_10-28-33.mp4@567.69,0011,0.8078,0.0097,-0.0088,1,0.8405,23.79,16.48,6.892,11.43,32.3,9.61,-13.66,stopped
2026-12-06_10-28-33.mp4@622.61,0011,0.9805,0.0112,-0.0075,1,1.788,24.85,17.15,4.711,3.799,34.75,6.792,,stopped
2026-12-06_10-42-44.mp4@7.39,0012,0.6026,0.0101,-0.0063,1,0.6099,21.13,14.73,7.366,18,30.87,10.98,7.946,pocket
2026-12-06_10-42-44.mp4@21.96,0012,0.9805,0.0091,-0.0063,1,1.423,44.88,28.79,3.416,2.288,38.56,3.256,11.7,stopped
2026-12-06_10-42-44.mp4@111.23,0012,0.8404,0.0091,-0.0063,1,0.8912,8.938,6.339,0.4343,2.131,38.93,1.899,,pocket
2026-12-06_10-42-44.mp4@124.93,0012,0.5765,0.0101,-0.0063,1,0.7086,0.04602,0.03277,-4.826,58.13,0.3932,41.19,-23.9,pocket
2026-12-06_10-42-44.mp4@134.71,0012,0.8143,0.0109,-0.0073,1,0.8189,29.06,19.81,6.263,9.402,34.27,7.699,6.452,pocket
2026-12-06_10-42-44.mp4@230.84,0012,0.7329,0.0091,-0.0063,1,0.9887,10.92,7.731,-2.679,-13.45,53.92,-13.3,,pocket
2026-12-06_10-42-44.mp4@245.12,0012,0.759,0.6011,-0.0079,1,0.5087,11.72,8.288,3.3,17.81,31.98,9.062,-30.5,pocket
2026-12-06_10-42-44.mp4@261.97,0012,0.7394,0.0091,-0.0063,1,0.9444,19.93,13.93,3.048,5.892,35.68,5.565,5.154,stopped
2026-12-06_10-42-44.mp4@686.55,0012,0.9479,0.6007,-0.0079,2,1.509,11.15,7.89,4.375,7.706,29.48,11.63,5.699,stopped
2026-12-06_22-29-46.mp4@72.11,0013,0.5375,0.0091,-0.0063,1,0.5197,14.12,9.969,9.09,31.51,25.29,16.38,29.58,pocket
2026-12-06_22-29-46.mp4@129.71,0013,0.5603,0.0091,-0.0063,1,0.7077,24.09,16.65,-0.6056,-1.529,41.79,-1.082,14.55,stopped
2026-12-06_22-29-46.mp4@190.22,0013,0.8078,0.0102,-0.0044,1,0.4578,10.21,7.235,-2.824,-34.14,56.25,-15.63,20.6,pocket
2026-12-06_22-29-46.mp4@205.98,0013,0.5603,0.0091,-0.0063,1,0.902,21.57,15,9.355,14.31,29.19,12.91,,pocket
2026-12-06_22-29-46.mp4@258.89,0013,0.7231,0.6011,-0.0079,2,0.765,8.713,6.181,10.85,29.98,18.46,22.93,22.83,stopped
2026-12-06_22-29-46.mp4@427.82,0013,0.9805,0.6011,-0.0079,3,1.121,7.025,4.99,5.721,16.45,22.62,18.43,6.781,stopped
2026-12-06_22-29-46.mp4@537.46,0013,0.9805,-0.5803,-0.0047,3,1.402,62.28,36.17,-51.17,-117.8,187.7,-165.2,,pocket
2026-12-06_22-29-46.mp4@669.35,0013,0.9805,-0.5788,-0.0047,3,0.7359,39.91,26.18,-91.47,70.76,33.42,52.07,20.79,timeout
2026-12-06_22-29-46.mp4@786.58,0013,0.9805,0.6027,-0.0078,3,1.276,4.828,3.439,-5.317,,,,,timeout
2026-12-06_22-29-46.mp4@829.83,0013,0.9805,0.6011,-0.0079,3,0.7133,35.29,23.57,16.12,20.32,30.15,14.5,32.95,stopped
2026-12-06_22-29-46.mp4@882.87,0013,0.9805,0.6011,-0.0079,3,0.8685,25.57,17.61,13.45,17.36,27.97,15.07,13.76,stopped
2026-12-06_22-29-46.mp4@977.34,0013,0.9805,-0.5788,-0.0047,4,0.3922,0.8093,0.5763,2.681,79.92,9.465,31.35,,pocket
2026-12-06_22-57-55.mp4@9.77,0014,0.6319,0.0101,-0.0063,1,0.8721,2.273,1.618,4.271,30.57,14.2,26.66,31.02,lost
2026-12-06_22-57-55.mp4@40.22,0014,0.5733,0.0101,-0.0063,1,0.9115,16.59,11.65,0.1135,0.3086,40.53,0.2812,1.337,pocket
2026-12-06_22-57-55.mp4@51.41,0014,0.4593,0.0091,-0.0063,1,0.3583,43.46,28.11,2.663,7.351,38.99,2.634,,pocket
2026-12-06_22-57-55.mp4@65.74,0014,0.4202,0.0036,0.0427,1,0.3419,13,9.191,3.604,26.29,32.17,8.988,,pocket
2026-12-06_22-57-55.mp4@84.98,0014,0.6482,0.0118,-0.0073,1,0.8882,32.88,22.15,12.09,13.61,31.34,12.09,24.96,pocket
2026-12-06_22-57-55.mp4@361.15,0014,0.9805,0.0093,-0.0079,2,0.8509,48.81,30.7,5.411,5.573,37.85,4.742,5.61,stopped
2026-12-06_22-57-55.mp4@868.66,0014,0.9805,0.0086,-0.0023,0,2.902,45.19,28.99,2.418,0.8044,39.25,2.334,2.673,pocket
2026-12-06_22-57-55.mp4@876.70,0014,0.5896,0.0117,-0.0075,0,0.9115,14.76,10.41,0.7318,2.143,38.97,1.953,1.792,pocket
2026-12-06_22-57-55.mp4@883.57,0014,0.9805,0.0083,0.5853,0,1.962,4.64,3.301,0.5268,2.123,36.65,4.165,87.23,pocket
2026-12-06_22-57-55.mp4@1833.47,0014,0.9805,-0.5788,-0.0047,3,0.5018,18.46,12.92,3.861,14.41,34.02,7.234,15.4,stopped
2026-12-07_08-43-09.mp4@5.16,0015,0.7524,0.0078,-0.0049,1,1.029,5.124,3.65,4.66,18.99,21.48,19.53,6.855,pocket
2026-12-07_08-43-09.mp4@12.71,0015,0.7557,0.0101,-0.0063,1,1.024,13.31,9.408,0.999,2.814,38.06,2.882,,pocket
2026-12-07_08-43-09.mp4@19.99,0015,0.7199,0.0112,-0.0079,1,1.222,30.66,20.81,1.56,1.705,39.02,2.084,2.345,pocket
2026-12-07_08-43-09.mp4@30.56,0015,0.7948,0.0091,-0.0063,1,0.8143,6.621,4.704,3.466,17.29,26.86,14.08,4.456,stopped
2026-12-07_08-43-09.mp4@130.67,0015,0.9805,0.0109,-0.0073,1,1.304,30.98,21.03,8.216,7.084,33.28,9.239,18.79,stopped
2026-12-07_08-43-09.mp4@235.34,0015,0.886,0.0091,-0.0063,1,0.6383,19.06,13.35,-0.2393,-0.8285,41.36,-0.5288,25.58,pocket
2026-12-07_08-43-09.mp4@248.22,0015,0.5114,0.0091,-0.0063,1,0.6443,32.6,22.02,6.935,12.03,34.58,7.75,10.31,pocket
2026-12-07_08-43-09.mp4@599.59,0015,0.9805,-0.5803,-0.0047,3,1.196,42.76,27.74,7.714,5.945,35.96,7.111,15.56,stopped
2026-12-07_08-43-09.mp4@928.75,0015,0.9805,-0.5803,-0.0047,4,0.496,29.15,19.9,4.912,12.59,35.54,6.246,23.45,stopped
2026-12-07_09-07-45.mp4@6.44,0016,0.9805,0.0101,-0.0063,1,0.6621,36.65,24.35,1.411,2.461,39.5,1.629,26.78,pocket
2026-12-07_09-07-45.mp4@43.33,0016,0.7199,0.0088,-0.0079,1,1.374,28.61,19.54,11.65,9.276,30.23,12.75,22.76,stopped
2026-12-07_09-07-45.mp4@71.88,0016,0.684,0.0086,-0.0039,1,1.392,14.57,10.26,0.2536,0.5072,40.12,0.7059,2.204,pocket
2026-12-07_09-07-45.mp4@83.97,0016,0.6221,0.0101,-0.0063,1,0.497,40.78,26.69,0.006786,0.01491,40.85,0.007408,,stopped
2026-12-07_09-07-45.mp4@175.50,0016,0.8241,0.0101,-0.0063,1,0.4966,23.75,16.43,1.376,4.646,38.7,2.307,,pocket
2026-12-07_09-07-45.mp4@188.36,0016,0.6612,0.0091,-0.0063,1,0.9894,15.56,10.95,8.416,14.85,26.94,14.69,8.958,pocket
2026-12-07_09-07-45.mp4@201.11,0016,0.7362,0.0091,-0.0063,1,0.8768,0.3736,0.2661,2.857,41.15,4.721,36.09,,stopped
2026-12-07_09-07-45.mp4@236.16,0016,0.6417,0.0091,-0.0063,1,0.5489,33.57,22.59,4.433,9.344,36.7,5.129,25.08,pocket
2026-12-07_09-07-45.mp4@251.04,0016,0.8632,0.0091,-0.0063,1,0.9053,32.13,21.73,5.704,7.312,35.43,6.62,,pocket
2026-12-07_09-07-45.mp4@264.43,0016,0.5147,-0.5828,-0.0061,1,0.5181,19.35,13.52,9.602,27.14,27.93,14.06,20.58,stopped
2026-12-07_09-07-45.mp4@294.12,0016,0.8893,0.0109,-0.0073,1,0.8745,24.19,16.72,6.073,9.794,33.17,8.565,28.29,pocket
2026-12-07_09-07-45.mp4@465.16,0016,0.6775,0.0091,-0.0063,1,1.054,15.45,10.87,-0.886,-2.379,43.22,-2.508,16.78,stopped
2026-12-07_09-07-45.mp4@528.51,0016,0.9805,0.0101,-0.0063,1,1.714,42,27.3,30.42,12.64,28.64,21.67,,stopped
2026-12-07_09-07-45.mp4@610.23,0016,0.9805,-0.5796,-0.0053,2,1.087,41.16,26.85,-0.6197,-0.6248,41.31,-0.6789,,stopped
2026-12-07_09-07-45.mp4@746.37,0016,0.9805,0.6011,-0.0079,2,0.6154,29.84,20.3,-115.6,59.97,20.36,36.9,7.353,stopped
2026-12-07_09-07-45.mp4@791.17,0016,0.4007,0.0109,-0.0073,1,0.3921,20.31,14.18,8.306,31.43,29.61,12.32,,stopped
2026-12-07_11-28-31.mp4@15.68,0017,0.8404,0.0091,-0.0063,1,0.4519,14.31,10.09,-1.239,-8.633,44.59,-3.901,28.99,pocket
2026-12-07_11-28-31.mp4@32.25,0017,0.5798,0.0088,-0.0075,1,0.8296,36.84,24.47,0.335,0.4759,40.48,0.3948,14.68,stopped
2026-12-07_11-32-25.mp4@43.43,0018,0.7427,0.0091,-0.0063,1,0.08689,22.27,15.48,139.5,975.8,49.47,84.79,-41.42,pocket
2026-12-07_11-32-25.mp4@155.52,0018,0.8208,0.0091,-0.0063,1,0.9058,2.445,1.743,1.285,15.55,26.8,14.08,,pocket
2026-12-07_11-32-25.mp4@172.60,0018,0.6156,0.0106,-0.0063,1,0.4541,17.7,12.42,-0.9551,-5.206,43.12,-2.364,13.23,pocket
2026-12-07_11-32-25.mp4@189.83,0018,0.4332,-0.5788,-0.0047,1,0.174,48.35,30.49,-6.615,-40.58,45.8,-7.06,,pocket
2026-12-07_11-32-25.mp4@207.50,0018,0.7264,0.017,-0.0106,1,0.8361,40.23,26.35,1.295,1.663,39.75,1.39,,stopped
2026-12-07_12-37-03.mp4@5.70,0019,0.7362,0.0101,-0.0063,1,1.273,5.708,4.058,4.459,14.11,22.99,17.97,8.467,pocket
2026-12-07_12-37-03.mp4@18.49,0019,0.4202,0.0091,-0.0063,1,0.4961,9.952,7.051,-6.053,-127.5,103.7,-63.26,,stopped
2026-12-07_12-37-03.mp4@89.47,0019,0.6059,0.0088,-0.0075,1,0.8395,1.066,0.7602,-10.36,54.2,4.707,45.5,,stopped
2026-12-07_12-37-03.mp4@161.95,0019,0.5863,0.0091,-0.0063,1,0.4655,32,21.65,13.22,28.28,30.5,13.17,21.5,pocket
2026-12-07_12-37-03.mp4@174.26,0019,0.5831,0.0091,-0.0063,1,0.3447,33.35,22.46,-2.359,-9.476,43.63,-3.266,1.696,pocket
2026-12-07_12-37-03.mp4@184.66,0019,0.9805,0.0112,-0.0075,1,1.09,37.2,24.67,10.19,8.994,33.52,9.807,9.216,pocket
2026-12-07_12-37-03.mp4@201.43,0019,0.4788,0.0102,-0.0044,1,0.8278,4.302,3.06,-3.846,,,,,pocket
2026-12-07_12-37-03.mp4@216.70,0019,0.5375,0.0109,-0.0073,1,0.7667,21.64,15.07,-1.359,-3.647,43.47,-2.796,21.55,stopped
2026-12-07_12-37-03.mp4@279.98,0019,0.5342,0.0091,-0.0063,1,0.3969,23.62,16.35,-0.9839,-4.587,42.47,-1.82,-1.443,pocket
2026-12-07_12-37-03.mp4@291.83,0019,0.9805,-0.5788,-0.0047,2,1.56,24.8,17.11,22.61,13.65,23.25,21.31,,stopped
2026-12-07_12-37-03.mp4@381.70,0019,0.5114,0.6011,-0.0079,3,0.1421,32.22,21.75,-1.937,-19.25,43.14,-2.735,26.88,stopped
2026-12-07_17-16-52.mp4@40.24,0020,0.4463,0.0093,-0.0075,1,0.6408,1.007,0.7167,-4.952,79.88,10.42,51.19,,stopped
2026-12-07_17-16-52.mp4@138.92,0020,0.7459,0.0109,-0.0073,1,0.9528,49.7,31.16,6.713,6.017,37.41,5.733,6.769,stopped
2026-12-07_17-16-52.mp4@373.17,0020,0.5603,0.0085,-0.0034,1,0.6316,34.85,23.31,8.708,14.19,33.83,8.964,8.365,pocket
2026-12-07_17-16-52.mp4@387.69,0020,0.9805,0.0118,-0.0073,1,1.395,57.25,34.37,6.628,3.766,38.27,5.253,13.05,stopped
2026-12-07_17-16-52.mp4@483.82,0020,0.7166,0.0109,-0.0073,1,0.6277,32.76,22.11,7.325,12.89,34.34,8.09,20.08,stopped
2026-12-07_17-16-52.mp4@590.14,0020,0.57,0.0109,-0.0073,1,0.4594,6.089,4.334,6.562,46.41,19.79,21.32,26.46,pocket
2026-12-07_17-16-52.mp4@599.88,0020,0.7231,0.0109,-0.0073,1,0.7002,14.29,10.09,10.25,24.99,24.29,17.5,,stopped
2026-12-07_17-16-52.mp4@693.48,0020,0.9805,0.0109,-0.0073,1,1.466,36.55,24.3,12.91,8.179,31.97,11.99,,pocket
2026-12-07_19-48-10.mp4@10.91,0021,0.9055,0.0073,-0.0048,1,1.493,5.276,3.752,-0.5911,-3.45,45.93,-5.153,30.44,stopped
2026-12-07_19-48-10.mp4@237.20,0021,0.7915,-0.5803,-0.0047,1,0.7401,19.04,13.33,2.836,7.333,35.77,5.427,-56.33,stopped
2026-12-07_19-48-10.mp4@333.47,0021,0.8795,0.0091,-0.0063,1,0.9456,32.37,21.88,-3.3,-5.12,45.02,-4.841,3.193,pocket
2026-12-07_19-48-10.mp4@347.16,0021,0.798,0.0091,-0.0063,1,1.247,1.077,0.7677,-0.6917,,,,,pocket
2026-12-07_19-48-10.mp4@366.40,0021,0.6319,0.6011,-0.0079,1,0.6671,10.77,7.622,4.893,19.33,28.24,12.89,6.782,stopped
2026-12-07_19-48-10.mp4@470.39,0021,0.5831,0.0091,-0.0063,1,0.689,12.85,9.075,7.809,22.8,25.72,15.71,24.41,stopped
2026-12-07_19-48-10.mp4@571.64,0021,0.8534,0.0091,-0.0063,1,0.9527,18.21,12.75,1.177,2.651,38.41,2.526,1.812,pocket
2026-12-07_19-48-10.mp4@582.43,0021,0.5212,0.0091,-0.0063,1,0.6219,11.75,8.32,6.258,23.17,26.91,14.41,23.02,pocket
2026-12-07_19-48-10.mp4@595.01,0021,0.5375,0.0091,-0.0063,1,0.5462,8.397,5.967,6.642,33.34,23,18.21,15.33,pocket
2026-12-07_19-48-10.mp4@691.54,0021,0.9805,-0.5803,-0.0047,1,0.9792,19.19,13.43,-103.7,40.74,13.5,39.89,4.247,stopped
2026-12-07_19-48-10.mp4@764.22,0021,0.8176,0.0091,-0.0063,1,0.7069,12.64,8.939,-2.958,-17.74,53.17,-12.54,10.44,pocket
2026-12-07_19-48-10.mp4@1052.23,0021,0.9805,0.6007,-0.0079,3,0.5056,2.862,2.04,-0.1433,,,,,stopped
2026-12-07_20-37-44.mp4@38.07,0022,0.5114,0.0091,-0.0063,1,0.6357,7.189,5.106,4.914,26.22,24.35,16.67,21.69,pocket
2026-12-07_21-44-56.mp4@146.67,0023,0.7655,0.0091,-0.0063,1,0.8133,23.06,16,3.706,7.212,35.54,5.865,-33.97,stopped
2026-12-07_21-44-56.mp4@159.29,0023,0.557,0.0091,-0.0063,1,0.7068,8.159,5.799,-4.284,-63.9,85.81,-45.17,33.11,stopped
2026-12-07_21-44-56.mp4@221.55,0023,0.645,0.0091,-0.0063,1,1.22,32.11,21.69,8.61,7.674,33.24,9.363,27.11,pocket
2026-12-07_21-44-56.mp4@339.70,0023,0.6678,0.0103,-0.005,1,0.6208,17.5,12.29,-2.158,-9.366,46.44,-5.814,,pocket
2026-12-07_21-44-56.mp4@349.87,0023,0.5049,0.0084,-0.0036,1,0.4481,11.49,8.136,16.58,55.3,17.29,24.78,,pocket
2026-12-07_21-44-56.mp4@427.40,0023,0.5831,0.0091,-0.0063,1,0.7489,18.57,13.01,10.18,20.05,27.05,15.01,10.37,stopped
2026-12-07_21-44-56.mp4@516.99,0023,0.9251,0.0091,-0.0063,1,1.058,26.04,17.94,2.362,3.346,37.71,3.541,2.469,pocket
2026-12-07_21-44-56.mp4@653.91,0023,0.9805,0.6011,-0.0079,3,0.6515,32.03,21.64,13.83,20.86,30.15,13.59,29.16,stopped
2026-12-07_21-44-56.mp4@958.33,0023,0.8339,-0.5803,-0.0047,3,0.4876,5.235,3.728,4.184,37.36,22.78,18.22,23.23,stopped
2026-12-07_22-05-56.mp4@50.59,0024,0.5472,0.008,-0.0058,1,0.6612,3.226,2.296,-5.944,,,,,pocket
2026-12-07_22-05-56.mp4@65.91,0024,0.4886,-0.5796,-0.0053,1,0.6725,11.9,8.416,-3.138,-21.8,55.23,-14.66,29.37,stopped
2026-12-07_22-05-56.mp4@157.63,0024,0.772,0.0101,-0.0063,1,0.9443,31.75,21.5,3.185,4.199,37.55,3.965,3.646,pocket
2026-12-07_22-05-56.mp4@172.28,0024,0.9837,-0.5758,-0.0056,1,1.079,3.383,2.408,24.15,33.46,5.209,36.11,,timeout
2026-12-07_22-05-56.mp4@259.55,0024,0.6645,0.0083,-0.0047,1,0.7516,27.56,18.91,9.894,15.36,31.09,11.54,23.68,stopped
2026-12-07_22-05-56.mp4@344.54,0024,0.7524,0.0078,-0.0032,1,1.224,21.4,14.91,10.52,11.52,28.2,14.11,29.76,stopped
2026-12-07_22-05-56.mp4@444.38,0024,0.6189,0.0091,-0.0063,1,0.5117,12.18,8.619,4.67,22.43,29.74,11.48,33.64,pocket
2026-12-07_22-05-56.mp4@571.90,0024,0.684,0.0091,-0.0063,1,0.8022,44.22,28.46,9.545,10.46,35.28,8.388,21.96,pocket
2026-12-07_22-05-56.mp4@587.01,0024,0.9805,0.0091,-0.0063,3,0.8309,7.806,5.55,1.473,7.838,34.42,6.512,,stopped
2026-12-07_22-05-56.mp4@673.70,0024,0.7134,0.6007,-0.0079,3,0.6197,29.58,20.14,-3.898,-10.33,46.47,-6.401,24.28,stopped
2026-12-07_22-26-08.mp4@51.13,0025,0.8534,0.0088,-0.0075,1,1.005,9.185,6.512,6.023,16.25,24.83,16.32,,stopped
2026-12-07_22-26-08.mp4@120.20,0025,0.4658,0.0093,-0.008,1,0.69,11.31,8,1.874,8.477,35.08,5.849,-24.08,timeout
2026-12-07_22-26-08.mp4@273.19,0025,0.9805,0.6011,-0.0079,3,1.171,19.42,13.56,5.292,7.69,32.45,9.002,5.908,pocket
2026-12-07_22-26-08.mp4@287.37,0025,0.9805,-0.5788,-0.0047,3,0.4436,9.187,6.514,6.691,39.17,23.81,17.38,27.19,stopped
2026-12-07_22-26-08.mp4@664.17,0025,0.9805,0.0091,-0.0063,3,0.6406,45.63,29.17,2.357,3.525,39.25,2.258,8.397,stopped
2026-12-07_22-26-08.mp4@696.40,0025,0.9805,0.0091,-0.0063,3,0.6312,11.78,8.328,5.07,19.71,28.73,12.44,32.04,stopped
2026-12-08_00-41-13.mp4@344.78,0026,0.5114,0.6007,-0.0079,1,0.2605,29.5,20.12,-0.3507,-1.971,41.31,-0.5134,,pocket
2026-12-08_00-41-13.mp4@360.61,0026,0.785,0.0091,-0.0063,1,1.028,20.48,14.27,7.616,11.17,30.31,11.48,8.247,stopped
2026-12-08_00-41-13.mp4@460.15,0026,0.7199,0.0083,-0.0047,1,1.084,8.619,6.114,9.687,20.16,19.47,21.86,27.31,stopped
2026-12-08_00-41-13.mp4@633.73,0026,0.9805,0.0091,-0.0063,1,1.889,59.99,35.33,44.43,15.61,36.48,29.49,30.54,stopped
2026-12-08_00-41-13.mp4@725.16,0026,0.8339,0.0109,-0.0073,1,0.4418,8.118,5.762,-2.568,-42.77,59.57,-18.9,,stopped
2026-12-08_00-41-13.mp4@850.30,0026,0.6254,0.0112,-0.0079,1,0.5867,3.253,2.318,4.765,41.48,16.62,24.33,20.47,pocket
2026-12-08_00-41-13.mp4@863.96,0026,0.7329,0.0088,-0.0079,1,0.3675,23.41,16.21,2.829,12.39,36.67,4.554,18.89,pocket
2026-12-08_00-41-13.mp4@880.23,0026,0.5798,0.0101,-0.0063,1,0.4833,19.32,13.5,-3.405,-18.28,49.22,-8.835,15.48,pocket
2026-12-08_12-54-53.mp4@34.80,0029,0.8111,0.0106,-0.0063,1,1.072,14.9,10.49,3.366,7.132,33.47,7.643,5.002,pocket
2026-12-08_12-54-53.mp4@44.87,0029,0.5081,0.0091,-0.0063,1,0.7629,12.05,8.52,5.441,16.87,28.34,12.87,14.73,pocket
2026-12-08_12-54-53.mp4@77.66,0029,0.9837,0.0106,-0.0063,1,1.715,46.43,29.61,-129.8,18.44,29.81,31.62,-55.02,stopped
2026-12-08_12-54-53.mp4@89.78,0029,0.9837,0.6007,-0.0079,1,1.763,33.44,22.52,13.62,7.455,30.76,13.14,13.86,stopped
2026-12-08_12-54-53.mp4@110.69,0029,0.9805,0.0088,-0.0075,1,0.9814,13.59,9.589,7.606,15.22,26.52,14.93,2.241,pocket
2026-12-08_12-54-53.mp4@122.18,0029,0.5407,0.0091,-0.0063,1,0.8409,3.192,2.272,-1.519,,,,,stopped
2026-12-08_13-01-23.mp4@55.42,0030,0.8078,0.0085,-0.0034,1,0.5345,18.53,12.99,4.383,15.01,33.35,8.021,19.91,pocket
2026-12-08_13-01-23.mp4@132.31,0030,0.9805,0.0109,-0.0073,1,2.341,42.52,27.57,16.06,5.648,32.31,13.22,,stopped
2026-12-08_13-01-23.mp4@192.66,0030,0.9805,0.0091,-0.0063,2,0.5886,22.93,15.9,7.867,18.53,31.05,10.91,29.88,stopped
2026-12-08_13-01-23.mp4@222.50,0030,0.9805,0.6011,-0.0079,1,1.966,0.07269,0.05176,30.59,20.71,0.1015,40.71,,stopped
2026-12-08_13-01-23.mp4@289.78,0030,0.6515,0.0109,-0.0073,1,1.041,7.88,5.594,5.595,16.4,24.01,17.07,21.71,stopped
2026-12-08_13-01-23.mp4@315.56,0030,0.6026,0.0109,-0.0073,1,0.6534,17.7,12.4,4.246,12.37,33.19,8.083,22.24,pocket
2026-12-08_13-01-23.mp4@391.28,0030,0.4495,0.0076,-0.0046,1,0.6101,13.15,9.282,6.555,22.64,27.53,13.81,,stopped
2026-12-08_13-01-23.mp4@431.52,0030,0.9805,0.0091,-0.0063,1,1.116,0.9647,0.6879,-4.772,45.87,10.36,51.19,,pocket
2026-12-08_13-01-23.mp4@446.39,0030,0.9805,0.6007,-0.0079,3,1.198,16.03,11.29,-3.956,-11.25,53.94,-13.47,-1.723,stopped
2026-12-08_13-01-23.mp4@489.36,0030,0.8795,0.6007,-0.0079,3,0.6648,33.32,22.41,5.502,9.386,35.75,6.24,5.74,stopped
2026-12-08_13-01-23.mp4@925.03,0030,0.9805,0.6007,-0.0079,3,1.422,35.59,23.74,3.855,3.037,37.37,4.318,4.283,stopped
2026-12-08_13-01-23.mp4@978.02,0030,0.6612,0.6007,-0.0079,3,0.532,34.38,23.04,1.64,3.732,39.18,1.985,16.52,pocket
2026-12-08_13-57-03.mp4@4.00,0031,0.9805,0.0101,-0.0063,1,1.516,23.25,16.1,10.53,8.846,28.97,13.41,17.19,pocket
2026-12-08_13-57-03.mp4@17.55,0031,0.9121,0.0109,-0.0073,1,1.058,15.67,11.02,4.975,9.491,31.25,10.04,9.614,pocket
2026-12-08_13-57-03.mp4@32.87,0031,0.645,0.0091,-0.0063,1,0.747,4.532,3.224,-2.753,,,,,stopped
2026-12-08_13-57-03.mp4@66.10,0031,0.4397,0.0101,-0.0063,1,0.4919,29.44,20.09,-0.5172,-1.55,41.53,-0.7625,15.93,stopped
2026-12-08_13-57-03.mp4@132.63,0031,0.8599,0.0109,-0.0073,1,0.7789,18.45,12.91,5.313,12.04,32.04,9.377,6.154,stopped
2026-12-08_13-57-03.mp4@227.77,0031,0.8664,0.0101,-0.0063,1,0.8601,47.64,30.15,7.226,7.295,36.87,6.275,15.71,stopped
2026-12-08_13-57-03.mp4@332.99,0031,0.5831,0.0091,-0.0063,1,0.4489,10.75,7.609,19.25,59.93,15.22,26.9,,pocket
2026-12-08_13-57-03.mp4@407.02,0031,0.5863,-0.5788,-0.0047,1,0.7278,5.668,4.029,-2.411,-41.52,70.93,-30.22,,pocket
2026-12-08_13-57-03.mp4@498.93,0031,0.8208,0.0091,-0.0063,1,0.6406,20.28,14.16,6.162,15.37,31.81,9.848,12.05,pocket
2026-12-08_13-57-03.mp4@603.22,0031,0.7524,-0.5783,-0.0055,3,0.741,3.133,2.23,3.05,27.2,20.7,20.16,,stopped
2026-12-08_13-57-03.mp4@695.88,0031,0.5961,-0.5798,-0.0055,3,0.3284,30.86,20.93,-2.033,-9.142,43.4,-3.002,19.88,lost
2026-12-08_13-57-03.mp4@746.74,0031,0.9186,0.6011,-0.0079,3,0.4907,38.1,25.18,5.456,11.47,36.54,5.63,5.572,stopped
2026-12-08_13-57-03.mp4@876.17,0031,0.9805,-0.5798,-0.0055,3,0.7837,0.4847,0.3451,-4.615,58.16,4.792,45.58,,stopped
2026-12-11_19-56-46.mp4@26.87,0038,0.8827,0.0073,-0.0048,1,1.037,18.6,13.01,1.742,3.441,37.44,3.568,31.19,stopped
2026-12-11_19-56-46.mp4@73.60,0038,0.6938,0.0109,-0.0073,1,0.3633,8.375,5.952,3.182,31.16,29.71,11.32,26.48,pocket
2026-12-11_19-56-46.mp4@143.86,0038,0.7362,0.0091,-0.0063,1,0.7904,16.18,11.38,1.969,5.703,36.55,4.507,2.898,stopped
2026-12-11_19-56-46.mp4@165.78,0038,0.8567,0.0107,-0.0067,1,0.6522,0.3557,0.2537,-0.11,,,,,pocket
2026-12-11_19-56-46.mp4@185.57,0038,0.8274,0.0088,-0.0075,2,0.3091,12.03,8.504,-2.143,-28.74,49.52,-8.883,24.7,pocket
2026-12-11_19-56-46.mp4@236.86,0038,0.9837,0.0091,-0.0063,1,1.941,10.05,7.129,-0.3362,-0.732,42.26,-1.421,1.21,pocket
2026-12-11_19-56-46.mp4@278.18,0038,0.9805,0.6007,-0.0079,4,0.4236,19.7,13.75,5.422,21.44,32.4,9.081,16.96,stopped
2026-12-11_19-56-46.mp4@304.04,0038,0.9055,0.0109,-0.0073,1,1.187,13.4,9.452,-0.5077,-1.365,42.38,-1.621,0.7911,stopped
2026-12-11_19-56-46.mp4@322.98,0038,0.9805,0.0109,-0.0073,1,1.102,11.76,8.326,0.2798,0.8683,39.92,0.9568,1.151,pocket
2026-12-11_19-56-46.mp4@340.66,0038,0.9805,-0.5798,-0.0055,3,0.4428,12.09,8.559,0.1245,0.9478,40.45,0.4197,,stopped
2026-12-11_19-56-46.mp4@392.30,0038,0.9805,0.0101,-0.0063,3,0.3004,8.949,6.347,3.261,36.53,30.01,10.97,29.54,stopped
2026-12-11_19-56-46.mp4@427.26,0038,0.9805,0.0091,-0.0063,2,0.8109,12.59,8.904,3.638,11.44,31.87,9.278,27.82,stopped
2026-12-11_19-56-46.mp4@446.50,0038,0.7622,0.0091,-0.0063,1,1.137,21.86,15.19,4.437,6.266,34.29,7.125,20.89,stopped
2026-12-11_19-56-46.mp4@520.08,0038,0.8306,-0.5803,-0.0047,3,0.3754,25.59,17.65,7.7,26.57,32.15,9.975,28.1,stopped
2026-12-11_19-56-46.mp4@550.40,0038,0.9805,-0.5803,-0.0047,3,0.633,18.97,13.26,7.714,19.27,29.53,12.2,8.42,stopped
2026-12-11_19-56-46.mp4@584.38,0038,0.9805,0.6011,-0.0079,3,0.7635,9.819,6.958,-1.15,-7.114,46.16,-5.431,,pocket
2026-12-15_01-56-15.mp4@23.42,0040,0.759,0.0091,-0.0063,1,0.947,5.884,4.183,0.8326,5.352,35.76,5.069,23.92,stopped
2026-12-15_01-56-15.mp4@56.20,0040,0.759,-0.5803,-0.0047,3,0.8838,27.8,19.06,7.462,10.4,33.01,9.192,6.628,stopped
2026-12-15_01-56-15.mp4@79.65,0040,0.9805,0.0091,-0.0063,1,1.024,6.905,4.912,2.116,9.398,31.33,9.623,16.84,pocket
2026-12-15_01-56-15.mp4@94.73,0040,0.759,0.6007,-0.0079,1,1.259,11.66,8.248,-2.999,-11.26,54.75,-14.17,-18.3,pocket
2026-12-15_01-56-15.mp4@144.84,0040,0.8046,0.0109,-0.0073,1,0.8922,4.116,2.933,0.9455,8.565,33.24,7.642,,pocket
2026-12-15_01-56-15.mp4@158.86,0040,0.8697,0.0091,-0.0063,1,0.8667,28.85,19.71,8.28,11.25,32.66,9.749,,pocket
2026-12-15_01-56-15.mp4@171.42,0040,0.5277,0.0088,-0.0075,1,0.8902,21.45,14.94,5.47,9.665,33,8.604,28.48,pocket
2026-12-15_01-56-15.mp4@186.04,0040,0.9805,0.0122,-0.0068,1,1.668,48.05,30.34,19.82,8.954,32.76,14.93,19.84,stopped
2026-12-15_01-56-15.mp4@211.94,0040,0.9805,0.6011,-0.0079,4,0.9923,38.66,25.49,9.001,8.703,34.48,8.636,9.723,pocket
2026-12-15_01-56-15.mp4@235.31,0040,0.772,0.6007,-0.0079,1,1.029,9.133,6.486,-5.086,-49.87,91.9,-51.33,3.177,pocket
2026-12-15_01-56-15.mp4@247.86,0040,0.9805,0.0109,-0.0073,1,1.759,4.706,3.352,-1.103,-7.111,53.34,-12.51,,stopped
2026-12-15_01-56-15.mp4@267.00,0040,0.9805,0.6011,-0.0079,3,0.9998,12.56,8.875,3.021,8.006,33.03,8.005,4.21,pocket
2026-12-15_01-56-15.mp4@285.02,0040,0.9805,0.6011,-0.0079,3,0.3834,12.85,9.074,-0.4292,-3.706,42.19,-1.421,,timeout
2026-12-15_01-56-15.mp4@313.14,0040,0.658,0.6007,-0.0079,3,0.4144,3.415,2.43,1.056,23.28,31.18,9.646,,stopped
2026-12-15_01-56-15.mp4@342.89,0040,0.9805,0.6007,-0.0079,3,1.219,8.219,5.841,2.679,8.284,30.9,10.1,3.915,stopped
2026-12-15_01-56-15.mp4@373.17,0040,0.9805,-0.5803,-0.0047,3,0.5325,0.1931,0.1375,-0.5608,,,,,stopped
2026-12-15_02-22-11.mp4@157.01,0041,0.4332,0.0088,-0.0075,0,1.04,1.148,0.8188,-0.1082,,,,,pocket
2026-12-15_02-22-11.mp4@162.49,0041,0.3225,0.0091,-0.0063,0,0.6265,41.43,27.04,2.508,4.113,38.97,2.577,22.94,pocket
2026-12-15_02-22-11.mp4@177.97,0041,0.8893,0.0015,-0.0152,0,1.898,31.96,21.63,0.8409,0.5832,39.93,1.107,,pocket
2026-12-15_02-22-11.mp4@206.61,0041,0.4332,0.0109,-0.0073,0,0.9071,29.64,20.18,0.72,1.118,39.92,1.014,4.184,pocket
2026-12-15_02-22-11.mp4@424.89,0041,0.7101,0.0088,-0.0075,1,1.24,7.887,5.599,0.2624,1.063,39.49,1.318,,stopped
2026-12-15_02-22-11.mp4@568.03,0041,0.9805,0.0091,-0.0063,0,2.421,56.78,34.18,6.48,2.133,38.28,5.163,7.399,pocket
2026-12-15_02-22-11.mp4@577.47,0041,0.7687,0.0091,-0.0063,0,1.636,48.56,30.63,4.055,2.223,38.55,3.636,,pocket
2026-12-15_02-22-11.mp4@594.73,0041,0.7459,0.0125,-0.5959,0,1.497,10.31,7.3,1.029,2.489,37.14,3.727,22.63,pocket
2026-12-15_02-22-11.mp4@609.50,0041,0.4039,0.01,-0.5965,0,0.7832,14.33,10.1,0.8311,2.89,38.61,2.263,-13.04,pocket
2026-12-15_02-22-11.mp4@618.79,0041,0.7524,0.0109,-0.596,0,1.39,4.159,2.959,-0.5638,-4.607,47.19,-6.402,-61.26,pocket
2026-12-15_02-22-11.mp4@626.20,0041,0.6808,0.0109,-0.0073,0,1.591,6.302,4.478,-2.661,-18.75,70.53,-29.83,,pocket
2026-12-15_02-22-11.mp4@660.64,0041,0.8762,0.0091,-0.0063,0,1.713,61.19,35.8,5.594,2.531,38.96,4.334,5.705,pocket
2026-12-15_02-22-11.mp4@676.91,0041,0.9805,0.0109,-0.0073,0,1.769,15.54,10.93,4.83,5.576,31.41,9.867,,pocket
2026-12-15_02-22-11.mp4@894.07,0041,0.684,0.0091,-0.0063,0,1.53,22.89,15.87,1.482,1.671,38.46,2.557,2.144,pocket
2026-12-15_02-22-11.mp4@903.23,0041,0.9805,0.0088,-0.0075,0,2.046,37.78,24.99,-2.223,-1.33,42.98,-2.722,,pocket
2026-12-15_02-22-11.mp4@913.96,0041,0.9805,0.6011,-0.0079,0,2.271,43.38,28.02,1.769,0.7822,39.53,1.776,14.72,pocket
2026-12-15_02-22-11.mp4@924.28,0041,0.7101,0.0109,-0.596,0,1.093,9.844,6.975,-3.936,-24.9,67.76,-27.2,,pocket
2026-12-15_02-22-11.mp4@932.33,0041,0.9805,0.0118,-0.0073,0,2.097,31.96,21.63,2.183,1.322,38.54,2.773,-53.43,lost
2026-12-15_02-22-11.mp4@946.19,0041,0.9251,0.6011,-0.0079,0,1.8,43.04,27.85,4.938,2.626,37.48,4.728,5.191,stopped
2026-12-15_02-22-11.mp4@1139.40,0041,0.9414,0.0109,-0.0073,0,2.191,34.44,23.07,2.624,1.414,38.28,3.099,4.846,pocket
2026-12-15_02-22-11.mp4@1149.39,0041,0.5277,0.012,-0.0075,0,0.879,43.16,27.91,3.82,4.229,38.17,3.717,4.028,pocket
2026-12-15_02-22-11.mp4@1175.25,0041,0.6678,0.0091,-0.0063,0,1.401,20.29,14.15,2.514,3.295,36.5,4.617,3.239,pocket
2026-12-15_02-22-11.mp4@1185.45,0041,0.8762,0.0091,-0.0063,0,1.777,39.69,26.09,3.246,1.911,38.31,3.397,2.7,pocket
2026-12-15_02-22-11.mp4@1202.45,0041,0.57,0.0104,0.5848,0,0.79,4.028,2.866,0.8436,8.954,33.75,7.074,,pocket
2026-12-15_02-22-11.mp4@1222.07,0041,0.6547,0.0091,-0.0063,0,2.092,1.274,0.9085,-3.441,,,,,pocket
2026-12-15_02-22-11.mp4@1227.48,0041,0.4788,0.0091,-0.0063,0,0.7965,43.68,28.18,0.7861,1.003,40.23,0.799,,pocket
2026-12-15_02-22-11.mp4@1328.03,0041,0.2899,0.0117,-0.0075,0,0.3914,14.89,10.48,0.1359,0.9536,40.44,0.3733,,pocket
2026-12-15_02-22-11.mp4@1335.72,0041,0.4267,0.0101,-0.5978,0,0.7369,1.11,0.7907,-2.89,,,,,pocket
2026-12-15_02-22-11.mp4@1364.01,0041,0.4463,0.0088,-0.0075,0,0.7413,2.649,1.885,-0.0603,,,,,pocket
2026-12-15_02-22-11.mp4@1377.50,0041,0.9805,0.6011,-0.0079,0,2.143,49.65,31.09,2.388,1.006,39.44,2.156,2.534,pocket
2026-12-15_02-22-11.mp4@1389.97,0041,0.7622,-0.5783,-0.0055,0,1.012,38.05,25.15,-0.3655,-0.4209,41.14,-0.4258,,pocket
2026-12-15_02-22-11.mp4@1408.35,0041,0.6319,0.0091,-0.0063,0,1.305,27.86,19.09,3.237,3.422,36.97,4.467,5.85,pocket
2026-12-15_02-22-11.mp4@1416.40,0041,0.4723,0.0091,-0.0063,0,0.5917,24.78,17.1,0.162,0.4622,40.55,0.2735,0.4344,pocket
2026-12-15_02-22-11.mp4@1738.54,0041,0.8469,-0.5788,-0.0047,0,1.196,14.16,9.984,0.1482,0.357,40.39,0.4269,-8.6,pocket
2026-12-15_02-22-11.mp4@1863.01,0041,0.645,0.0122,-0.0441,0,1.175,29.55,20.15,2.518,2.876,37.96,3.38,11.79,pocket
2026-12-15_02-22-11.mp4@1874.44,0041,0.9805,0.0091,-0.0063,0,1.868,34.21,22.97,2.752,1.746,38.21,3.262,2.994,pocket
2026-12-15_02-22-11.mp4@1884.45,0041,0.3746,0.0109,-0.0073,0,0.6529,22.08,15.36,1.564,4.259,38.3,2.781,16.74,pocket
2026-12-15_02-22-11.mp4@1955.29,0041,0.7199,0.0114,-0.0072,0,1.335,20.01,13.96,2.04,2.897,37.19,3.868,1.998,pocket
2026-12-15_02-22-11.mp4@1973.40,0041,0.9805,0.0088,-0.0075,0,2.093,42.68,27.7,2.872,1.37,38.8,2.867,3.007,pocket
```

## مرفق: C:\Users\User\PlatoVision-data\work-2026-12-15\astra-rails\rails.csv

```
set,key,match,power,sx,sy,order,rail,in_angle,speed_in,spin_in,local_err,depth_err,hit_along_err,in_err_drawn,out_err_drawn
dev,2026-12-04_20-01-41.mp4@29.60,1,0.5049,-0.5783,-0.0055,1,right,1.109,899,0.7964,0.4537,-8.939,0.5572,0.1304,0.3212
dev,2026-12-04_20-01-41.mp4@53.57,1,0.7362,0.6011,-0.0079,1,right,25.53,1884,-0.8278,1.178,1.214,1.191,0.9899,0.5089
dev,2026-12-04_20-01-41.mp4@53.57,1,0.7362,0.6011,-0.0079,2,bottom,57.17,1472,-0.5592,-0.2245,-3.288,12.1,0.5089,-0.8248
dev,2026-12-04_20-01-41.mp4@53.57,1,0.7362,0.6011,-0.0079,3,left,34.72,1062,-0.819,0.2732,-0.8844,-16.31,-0.8248,0.7615
dev,2026-12-04_20-01-41.mp4@98.95,1,0.4397,0.0088,-0.0079,1,right,4.369,814.2,-0,0.01295,3.012,-0.07308,0.01142,0.005349
dev,2026-12-04_20-01-41.mp4@122.83,1,0.9805,0.0112,-0.0075,1,bottom,3.653,2291,-0,0.01328,-3.24,-0.01891,-0.02267,0.02864
dev,2026-12-04_20-01-41.mp4@135.34,1,0.5896,0.0091,-0.0063,1,right,5.808,1248,-0,-0.02564,-3.419,-0.338,0.02086,-0.03984
dev,2026-12-04_20-01-41.mp4@184.12,1,0.873,0.0109,-0.0073,1,bottom,1.021,1942,-0,-0.004871,-6.479,-0.2285,-0.01889,0.007938
dev,2026-12-04_20-01-41.mp4@196.84,1,0.6124,0.0101,-0.0063,1,left,35.97,1268,-0,-0.127,1.532,0.5635,-0.04167,-0.07617
dev,2026-12-04_20-01-41.mp4@218.14,1,0.5635,0.0109,-0.0073,1,right,6.476,1316,-0,-0.02144,0.8742,0.09752,0.001301,-0.02176
dev,2026-12-04_20-01-41.mp4@252.72,1,0.57,0.0085,-0.0029,1,right,10.9,1146,-0,0.03519,-0.4021,0.4843,0.05885,-0.005361
dev,2026-12-04_20-48-25.mp4@25.26,2,0.6417,0.0091,-0.0063,1,left,5.032,1330,-0,-0.01775,-5.395,-0.2142,0.04723,-0.05029
dev,2026-12-04_20-48-25.mp4@41.94,2,0.7101,0.6011,-0.0079,1,bottom,11.26,1239,-0.8278,-0.2205,-5.27,0.7724,-0.01516,-0.2063
dev,2026-12-04_20-48-25.mp4@103.99,2,0.6873,0.0109,-0.0073,1,bottom,12.47,1448,-0,0.01093,1.627,-0.3385,-0.001215,0.01171
dev,2026-12-04_20-48-25.mp4@165.73,2,0.5603,0.0091,-0.0063,1,left,1.18,1270,-0,-0.2142,10.22,-0.5843,-0.1183,-0.1339
dev,2026-12-04_21-37-53.mp4@48.00,3,0.5081,0.0091,-0.0063,1,left,8.514,941.9,-0,-0.01807,-3.569,-0.5383,-0.09387,0.04575
dev,2026-12-04_21-37-53.mp4@221.73,3,0.9805,0.0091,-0.0063,1,right,6.169,2308,-0,-0.09172,-3.631,-1.393,-0.1682,0.02278
dev,2026-12-04_21-37-53.mp4@252.52,3,0.772,0.0109,-0.0073,1,top,0.6097,1964,-0,0.01961,-3.335,0.01414,-0.01093,0.02699
dev,2026-12-04_21-37-53.mp4@470.46,3,0.9805,0.0101,-0.0063,1,right,28.2,2009,-0,0.07603,-11.25,7.013,0.062,0.002498
dev,2026-12-04_21-37-53.mp4@490.61,3,0.9805,0.0112,-0.0075,1,left,16.26,2053,-0,-0.01032,5.659,2.176,0.04965,-0.04579
dev,2026-12-04_21-37-53.mp4@490.61,3,0.9805,0.0112,-0.0075,2,right,11.16,1635,0.1936,-0.419,3.478,-4.506,-0.04579,-0.4002
dev,2026-12-04_21-52-42.mp4@179.07,4,0.6645,0.0109,-0.0073,1,bottom,0.8971,1419,-0,0.003023,-3.561,-0.3343,-0.05061,0.03741
dev,2026-12-04_21-52-42.mp4@238.30,4,0.9837,0.0091,-0.0063,1,bottom,7.761,2029,-0,-0.01632,-6.866,0.5445,-0.06321,0.02699
dev,2026-12-04_21-52-42.mp4@364.48,4,0.6287,0.0091,-0.0063,1,right,42.76,1354,-0,-0.08737,-5.498,-5.155,0.003361,-0.09249
dev,2026-12-04_21-52-42.mp4@419.29,4,0.5472,0.0091,-0.0063,1,left,0.01867,1120,-0,0.1083,-161.4,-0.08121,0.1512,0.007561
dev,2026-12-04_21-52-42.mp4@438.49,4,0.9186,0.6011,-0.0079,1,top,18.27,1694,-0.8278,-0.1697,7.643,2.515,0.0003667,-0.1701
dev,2026-12-04_21-52-42.mp4@518.21,4,0.5212,0.0091,-0.0063,1,right,0.02861,1260,-0,1.178,65.44,-0.007255,0.01409,1.169
dev,2026-12-04_21-52-42.mp4@538.48,4,0.772,0.0117,-0.0075,1,top,4.833,1626,-0,-0.01807,-5.112,-0.6292,-0.03322,0.004535
dev,2026-12-04_21-52-42.mp4@654.21,4,0.9805,-0.5798,-0.0055,1,left,61.1,2047,0.7985,0.4184,-3.87,-7.444,-0.009491,0.4274
dev,2026-12-04_21-52-42.mp4@654.21,4,0.9805,-0.5798,-0.0055,2,bottom,28.03,1492,0.8792,0.03451,2.749,11.04,0.4274,-0.2563
dev,2026-12-04_21-52-42.mp4@654.21,4,0.9805,-0.5798,-0.0055,3,right,53.41,1258,0.5956,0.4905,2.793,-20.5,-0.2563,0.6643
dev,2026-12-04_21-52-42.mp4@818.41,4,0.9805,-0.5798,-0.0055,1,left,36.23,2341,0.7985,0.1498,-11.27,-9.292,-0.1041,0.2265
dev,2026-12-04_21-52-42.mp4@818.41,4,0.9805,-0.5798,-0.0055,2,bottom,48.76,1835,0.6573,0.4876,3.667,29.84,0.2265,0.3086
dev,2026-12-04_21-52-42.mp4@818.41,4,0.9805,-0.5798,-0.0055,3,right,40.63,1376,0.7533,0.1416,4.423,-23.98,0.3086,-0.1298
dev,2026-12-04_21-52-42.mp4@818.41,4,0.9805,-0.5798,-0.0055,4,left,43.86,1156,0.6911,0.03827,2.074,14.98,-0.1298,0.1967
dev,2026-12-04_22-09-55.mp4@23.02,5,0.8827,0.0091,-0.0063,1,bottom,17.69,1944,-0,-0.03841,1.448,-1.236,-0.1136,0.04271
dev,2026-12-04_22-09-55.mp4@94.63,5,0.8078,0.0091,-0.0063,1,bottom,8.979,2232,-0,0.04062,4.786,-0.8379,0.009919,0.03373
dev,2026-12-04_22-09-55.mp4@184.52,5,0.9577,0.6011,-0.0079,1,bottom,5.972,2007,-0.8278,-0.2338,-4.593,0.4666,-0.001277,-0.2325
dev,2026-12-04_22-09-55.mp4@358.94,5,0.5635,0.0118,-0.0073,1,left,9.444,1142,-0,0.02332,2.293,-0.1712,0.04357,-0.006712
dev,2026-12-04_22-09-55.mp4@372.49,5,0.7003,0.0098,-0.0075,1,top,25.72,1689,-0,0.06921,-4.417,-2.316,-0.03642,0.09151
dev,2026-12-04_22-09-55.mp4@455.21,5,0.8306,-0.5853,-0.0055,1,left,34.41,1805,0.8061,-0.2646,4.089,2.588,-0.02874,-0.244
dev,2026-12-04_22-09-55.mp4@455.21,5,0.8306,-0.5853,-0.0055,2,bottom,50.39,1598,0.6411,0.1251,0.008069,-8.43,-0.244,0.3408
dev,2026-12-04_22-09-55.mp4@455.21,5,0.8306,-0.5853,-0.0055,3,right,39.83,1287,0.7666,-0.07066,-5.049,7.804,0.3408,-0.2954
dev,2026-12-04_22-09-55.mp4@706.72,5,0.785,0.6011,-0.0079,1,right,31.15,1708,-0.8278,0.3499,-6.751,3.454,-0.08225,0.4074
dev,2026-12-04_22-09-55.mp4@706.72,5,0.785,0.6011,-0.0079,2,bottom,52.46,1399,-0.6141,-0.3094,-5.572,0.9508,0.4074,-0.6604
dev,2026-12-04_22-09-55.mp4@706.72,5,0.785,0.6011,-0.0079,3,left,38.21,963.3,-0.7824,0.1099,-3.591,-9.112,-0.6604,0.5507
dev,2026-12-04_22-09-55.mp4@859.09,5,0.9805,-0.5803,-0.0047,1,left,32.48,2002,0.7992,-0.03304,-10.44,-7.037,-0.02755,-0.01344
dev,2026-12-04_22-09-55.mp4@859.09,5,0.9805,-0.5803,-0.0047,2,bottom,51.67,1576,0.6207,0.3155,2.082,21.82,-0.01344,0.3309
dev,2026-12-04_22-09-55.mp4@859.09,5,0.9805,-0.5803,-0.0047,3,right,38.81,1531,0.7757,-0.05264,-4.526,-20.28,0.3309,-0.3022
dev,2026-12-04_22-09-55.mp4@859.09,5,0.9805,-0.5803,-0.0047,4,left,42.62,1024,0.6778,0.0286,-1.573,19.71,-0.3022,0.3976
dev,2026-12-04_22-09-55.mp4@965.33,5,0.9805,-0.5796,-0.0053,1,left,41.38,2073,0.7982,0.165,-5.725,-5.379,-0.01198,0.1743
dev,2026-12-04_22-09-55.mp4@965.33,5,0.9805,-0.5796,-0.0053,2,bottom,44.85,1871,0.7069,0.2246,3.814,17.1,0.1743,0.08519
dev,2026-12-04_22-09-55.mp4@965.33,5,0.9805,-0.5796,-0.0053,3,right,43.41,1516,0.7237,0.1264,3.024,-16.37,0.08519,0.03369
dev,2026-12-04_22-09-55.mp4@965.33,5,0.9805,-0.5796,-0.0053,4,left,45.58,1088,0.7127,0.0409,-0.47,14.52,0.03369,0.0005319
dev,2026-12-04_22-09-55.mp4@1046.62,5,0.6906,0.6011,-0.0079,1,right,8.649,1498,-0.8278,-0.2038,-1.917,1.05,0.1601,-0.3572
dev,2026-12-04_22-09-55.mp4@1046.62,5,0.6906,0.6011,-0.0079,2,bottom,69.9,1274,-0.5065,-0.07295,1.343,-14.58,-0.3572,0.3168
dev,2026-12-04_22-09-55.mp4@1046.62,5,0.6906,0.6011,-0.0079,3,left,20.41,932,-0.6635,0.2748,3.037,7.621,0.3168,0.01107
dev,2026-12-04_22-09-55.mp4@1046.62,5,0.6906,0.6011,-0.0079,4,right,27.33,553.7,-0.4634,-0.09713,1.156,-5.301,0.01107,-0.118
dev,2026-12-05_08-43-38.mp4@16.32,6,0.7394,0.0091,-0.0063,1,left,44.05,1454,-0,-0.01457,-4.915,-4.726,0.01327,-0.03058
dev,2026-12-05_08-43-38.mp4@119.71,6,0.7296,0.0193,-0.0129,1,left,24.63,1448,-0,-0.01475,-5.444,-1.94,0.0575,-0.05777
dev,2026-12-05_08-43-38.mp4@240.74,6,0.772,0.0091,-0.0063,1,top,15.38,1582,-0,-0.004719,-0.3358,-0.2117,0.006738,-0.009537
dev,2026-12-05_08-43-38.mp4@650.96,6,0.9674,0.6011,-0.0079,1,right,34.66,2249,-0.8278,0.4019,5.531,-3.633,0.07456,0.3477
dev,2026-12-05_09-02-24.mp4@13.98,7,0.5081,0.0117,-0.0079,1,left,18.02,939.5,-0,0.001793,-3.305,1.37,0.02955,-0.01933
dev,2026-12-05_09-02-24.mp4@31.70,7,0.4691,0.0112,-0.0075,1,left,24.34,871.1,-0,0.03456,0.2111,-0.5613,-0.1376,0.1379
dev,2026-12-05_09-02-24.mp4@75.83,7,0.8697,0.0091,-0.0063,1,right,5.268,2095,-0,-0.1136,-7.59,0.5406,-0.2045,0.02547
dev,2026-12-05_09-02-24.mp4@115.90,7,0.5147,0.0101,-0.0063,1,right,7.626,1421,-0,0.1045,-2.173,-0.02295,0.0918,0.04063
dev,2026-12-05_09-02-24.mp4@124.01,7,0.7948,0.0085,-0.0036,1,bottom,2.728,1727,-0,-0.003774,0.9218,-0.2442,-0.02695,0.01454
dev,2026-12-05_09-02-24.mp4@180.34,7,0.8795,0.0091,-0.0063,1,top,3.821,2147,-0,0.001363,,,,
dev,2026-12-05_09-02-24.mp4@213.29,7,0.4919,0.0091,-0.0063,1,right,31.21,1005,-0,-0.228,2.152,1.159,-0.1989,0.01132
dev,2026-12-05_09-02-24.mp4@249.62,7,0.5342,0.0101,-0.0063,1,right,6.599,1025,-0,0.007971,-4.517,-2.054,-0.1668,0.1234
dev,2026-12-05_09-02-24.mp4@618.04,7,0.7199,0.0109,-0.0073,1,left,39.6,1611,-0,0.08581,-0.2413,0.5553,0.007051,0.07714
dev,2026-12-05_09-02-24.mp4@618.04,7,0.7199,0.0109,-0.0073,2,top,56.27,1128,-0.2852,0.0341,5.22,-7.816,0.07714,-0.05715
dev,2026-12-05_09-02-24.mp4@618.04,7,0.7199,0.0109,-0.0073,3,right,36.04,740.1,-0.5199,0.2434,0.4498,10.18,-0.05715,0.2976
dev,2026-12-05_21-55-22.mp4@87.60,8,0.9609,0.6028,-0.0083,1,right,37.08,1312,-0.8302,0.2869,0.4507,-0.9889,-0.135,0.3857
dev,2026-12-05_21-55-22.mp4@87.60,8,0.9609,0.6028,-0.0083,2,bottom,48.08,2211,-0.6718,-0.2407,2.035,4.412,0.3857,-0.5461
dev,2026-12-05_21-55-22.mp4@182.91,8,0.7622,-0.5788,-0.0047,1,left,20.2,1677,0.7971,0.0215,-10.52,-3.93,-0.004139,0.02289
dev,2026-12-05_21-55-22.mp4@182.91,8,0.7622,-0.5788,-0.0047,2,bottom,60.07,1509,0.4986,-0.07834,-5.067,8.899,0.02289,-0.1052
dev,2026-12-05_21-55-22.mp4@182.91,8,0.7622,-0.5788,-0.0047,3,right,31.64,1080,0.7306,0.3056,-2.249,-2.439,-0.1052,0.3859
dev,2026-12-05_21-55-22.mp4@318.41,8,0.9805,0.6022,-0.006,1,right,40.91,2095,-0.8293,0.331,-6.41,5.349,-0.01229,0.3411
dev,2026-12-05_21-55-22.mp4@318.41,8,0.9805,0.6022,-0.006,2,bottom,45.25,1625,-0.7081,-0.1979,-5.261,-2.022,0.3411,-0.4735
dev,2026-12-05_21-55-22.mp4@318.41,8,0.9805,0.6022,-0.006,3,left,43.09,1406,-0.7279,-0.1337,0.4948,-7.878,-0.4735,0.1948
dev,2026-12-05_21-55-22.mp4@388.11,8,0.7362,0.6007,-0.0079,1,right,12.84,1531,-0.8273,-0.02854,-2.23,-1.077,0.0007465,-0.02822
dev,2026-12-05_21-55-22.mp4@427.54,8,0.8274,-0.5798,-0.0055,1,left,10.25,1740,0.7985,0.1852,-10.34,-1.672,0.03093,0.1561
dev,2026-12-05_21-55-22.mp4@464.87,8,0.9805,-0.5829,-0.0056,1,left,14.56,2104,0.8028,0.2065,-5.463,-1.806,-0.02663,0.231
dev,2026-12-05_21-55-22.mp4@486.19,8,0.9805,0.604,-0.0077,1,right,48.77,2039,-0.8318,0.3276,-3.27,4.39,0.1033,0.2429
dev,2026-12-05_21-55-22.mp4@486.19,8,0.9805,0.604,-0.0077,2,bottom,39,1761,-0.7807,-0.03211,0.2251,-2.9,0.2429,-0.2314
dev,2026-12-05_21-55-22.mp4@486.19,8,0.9805,0.604,-0.0077,3,left,47.08,1394,-0.6806,-0.2386,1.47,0.3455,-0.2314,-0.08349
dev,2026-12-05_21-55-22.mp4@530.81,8,0.9805,0.5953,-0.0058,1,right,38.56,1955,-0.8198,0.3442,-8.774,6.797,-0.007457,0.3499
dev,2026-12-05_21-55-22.mp4@530.81,8,0.9805,0.5953,-0.0058,2,bottom,47.19,1657,-0.684,-0.09953,2.374,-14.38,0.3499,-0.3906
dev,2026-12-05_21-55-22.mp4@954.69,8,0.9805,-0.5821,-0.0061,1,right,35.96,2085,0.8017,0.06869,-9.951,-6.344,0.07293,0.01488
dev,2026-12-05_21-55-22.mp4@954.69,8,0.9805,-0.5821,-0.0061,2,top,48.99,1842,0.6553,0.3279,1.224,18.81,0.01488,0.3049
dev,2026-12-05_21-55-22.mp4@991.59,8,0.9805,0.5954,-0.0063,1,left,34.07,2071,-0.82,0.1779,4.621,-2.616,0.05297,0.1395
dev,2026-12-05_21-55-22.mp4@991.59,8,0.9805,0.5954,-0.0063,2,top,50.33,1737,-0.6407,-0.3511,5.473,2.137,0.1395,-0.48
dev,2026-12-05_21-55-22.mp4@991.59,8,0.9805,0.5954,-0.0063,3,right,39.66,1560,-0.7659,0.02028,-0.886,-1.836,-0.48,0.3664
dev,2026-12-05_21-55-22.mp4@991.59,8,0.9805,0.5954,-0.0063,4,left,43.14,1007,-0.6841,-74.18,,,,
dev,2026-12-05_21-55-22.mp4@1093.80,8,0.6743,0.6011,-0.0079,1,left,15.97,1853,-0.8278,-0.2529,-4.784,1.297,-0.01368,-0.2405
dev,2026-12-05_21-55-22.mp4@1093.80,8,0.6743,0.6011,-0.0079,2,top,63.04,1398,-0.5035,0.01362,2.405,-15.25,-0.2405,0.2876
dev,2026-12-05_21-55-22.mp4@1271.42,8,0.5863,0.0091,-0.0063,1,right,11.6,1139,-0,-0.01397,-3.728,-0.02183,0.06605,-0.05945
dev,2026-12-05_21-55-22.mp4@1328.45,8,0.9805,0.0088,-0.0075,1,top,0.9905,2051,-0,0.00269,2.601,0.0434,0.003848,5.539e-05
dev,2026-12-05_21-55-22.mp4@1348.65,8,0.7036,0.0091,-0.0063,1,left,35.31,1519,-0,-0.09516,3.253,2.167,-0.03643,-0.05248
dev,2026-12-05_21-55-22.mp4@1386.05,8,0.9805,0.0112,-0.0075,1,top,18.69,1900,-0,0.01521,4.03,-0.06091,0.0639,-0.03057
dev,2026-12-05_21-55-22.mp4@1397.60,8,0.9805,0.0101,-0.0063,1,top,0.4792,1944,-0,0.001211,6.74,-0.194,-0.01286,0.009931
dev,2026-12-05_21-55-22.mp4@1437.45,8,0.9805,0.0088,-0.0075,1,top,8.509,1877,-0,-0.00127,7.493,1.167,0.0003214,-0.001537
dev,2026-12-05_21-55-22.mp4@1462.27,8,0.544,0.6011,-0.0079,1,right,18.18,1030,-0.8278,0.1133,1.94,-0.009607,0.07347,0.04836
dev,2026-12-05_21-55-22.mp4@1495.89,8,0.9805,0.0109,-0.0073,1,top,11.53,2049,-0,-0.001275,-4.173,-0.9692,-0.01535,0.009346
dev,2026-12-05_21-55-22.mp4@1515.44,8,0.9805,-0.5829,-0.0056,1,bottom,54.15,2021,0.8028,0.1581,-5.6,-6.061,0.1597,0.02089
dev,2026-12-05_21-55-22.mp4@1515.44,8,0.9805,-0.5829,-0.0056,2,right,34.39,2032,0.8237,-0.01897,-9.849,3.154,0.02089,-0.05542
dev,2026-12-05_21-55-22.mp4@1515.44,8,0.9805,-0.5829,-0.0056,3,left,40.12,1546,0.6446,0.04389,1.003,3.25,-0.05542,0.112
dev,2026-12-05_21-55-22.mp4@1515.44,8,0.9805,-0.5829,-0.0056,4,right,34.4,856.6,0.4491,0.6063,-0.0396,-0.7772,0.112,0.5048
dev,2026-12-05_21-55-22.mp4@1515.44,8,0.9805,-0.5829,-0.0056,5,top,55.71,460.8,0.5545,0.181,,,,
dev,2026-12-05_21-55-22.mp4@1669.97,8,0.9805,0.6007,-0.0079,1,right,51.22,2050,-0.8273,0.1779,-7.886,8.563,-0.08117,0.2462
dev,2026-12-05_21-55-22.mp4@1669.97,8,0.9805,0.6007,-0.0079,2,bottom,36.9,1858,-0.8016,-0.04607,-0.7639,-12.03,0.2462,-0.2177
dev,2026-12-05_21-55-22.mp4@1703.76,8,0.9805,0.0091,-0.0063,1,bottom,3.59,1892,-0,0.002648,-4.211,0.3751,0.01244,-0.005796
dev,2026-12-06_10-15-39.mp4@23.34,9,0.7199,0.0091,-0.0063,1,left,14.7,1350,-0,-0.03581,-3.657,-1.299,-0.03933,-0.007738
dev,2026-12-06_10-15-39.mp4@69.85,9,0.5016,0.0109,-0.0073,1,top,0.2251,889.8,-0,0.02634,26.04,-0.05805,0.03906,9.371e-05
dev,2026-12-06_10-15-39.mp4@115.32,9,0.557,0.0085,-0.0034,1,right,6.252,1061,-0,0.06023,2.667,-0.9559,-0.1747,0.1793
dev,2026-12-06_10-15-39.mp4@127.20,9,0.6319,0.0091,-0.0063,1,right,10.47,1272,-0,0.2618,-0.1635,-0.3627,-0.01997,0.2784
dev,2026-12-06_10-15-39.mp4@140.80,9,0.7557,0.0091,-0.0063,1,bottom,6.827,1744,-0,0.0005216,-1.087,-0.3549,-0.01552,0.0111
dev,2026-12-06_10-15-39.mp4@181.30,9,0.5342,0.0101,-0.0063,1,top,8.379,1232,-0,-0.04423,-1.159,-0.3148,-0.1088,0.03035
dev,2026-12-06_10-15-39.mp4@238.08,9,0.544,0.0102,-0.0044,1,right,1.227,1138,-0,-0.03545,3.163,1.737,0.2891,-0.231
dev,2026-12-06_10-21-59.mp4@55.94,10,0.8111,0.0101,-0.0063,1,bottom,15.57,1664,-0,-0.002517,2.549,-1.398,-0.06528,0.0435
dev,2026-12-06_10-28-33.mp4@31.00,11,0.4397,0.0109,-0.0073,1,left,0.01535,870.8,-0,-0.0565,59.08,-0.4091,-0.08332,0.0001514
dev,2026-12-06_10-28-33.mp4@107.01,11,0.9805,-0.5829,-0.0056,1,left,20.08,2114,0.8028,-0.4039,6.015,1.63,-0.03042,-0.3842
dev,2026-12-06_10-28-33.mp4@107.01,11,0.9805,-0.5829,-0.0056,2,bottom,60.47,1652,0.499,-0.2997,3.827,-5.077,-0.3842,0.1448
dev,2026-12-06_10-28-33.mp4@107.01,11,0.9805,-0.5829,-0.0056,3,right,31.4,1527,0.7281,0.4374,-2.532,-0.7167,0.1448,0.2902
dev,2026-12-06_10-28-33.mp4@330.82,11,0.9805,0.0101,-0.0063,1,right,5.817,1942,-0,0.02364,8.233,0.763,-0.009029,0.02992
dev,2026-12-06_10-28-33.mp4@370.92,11,0.5244,0.0101,-0.0063,1,right,9.864,935.8,-0,-0.03836,-0.1032,0.3505,0.007513,-0.04217
dev,2026-12-06_10-28-33.mp4@413.57,11,0.5635,0.0088,-0.0075,1,left,6.794,1123,-0,-0.07819,-4.373,0.7639,0.03944,-0.1061
dev,2026-12-06_10-28-33.mp4@432.44,11,0.5081,0.0091,-0.0063,1,top,14.75,850.5,-0,0.007687,4.082,0.6232,-0.02151,0.02276
dev,2026-12-06_10-28-33.mp4@532.45,11,0.4886,0.0117,-0.0079,1,right,1.949,999.7,-0,0.008216,1.865,1.004,0.1508,-0.09493
dev,2026-12-06_10-28-33.mp4@532.45,11,0.4886,0.0117,-0.0079,2,left,1.311,503.8,-0.02303,-41.95,,,,
dev,2026-12-06_10-28-33.mp4@544.40,11,0.9674,0.0118,-0.0073,1,top,1.157,1934,-0,0.0101,14.9,0.3065,-0.02116,0.02443
dev,2026-12-06_10-28-33.mp4@567.69,11,0.8078,0.0097,-0.0088,1,bottom,33.08,2118,-0,-0.01984,0.9225,-0.9327,-0.07348,0.06895
dev,2026-12-06_10-28-33.mp4@622.61,11,0.9805,0.0112,-0.0075,1,right,34.09,1966,-0,-0.05272,1.221,1.058,0.03498,-0.09566
dev,2026-12-06_10-42-44.mp4@7.39,12,0.6026,0.0101,-0.0063,1,right,9.594,1208,-0,0.003557,-5.678,-0.7299,0.02748,-0.01534
dev,2026-12-06_10-42-44.mp4@111.23,12,0.8404,0.0091,-0.0063,1,top,15.9,1860,-0,0.0147,-2.214,0.4771,-0.01893,0.02805
dev,2026-12-06_10-42-44.mp4@124.93,12,0.5765,0.0101,-0.0063,1,right,23.99,1174,-0,0.01239,-1.059,-0.6373,-0.04016,0.04374
dev,2026-12-06_10-42-44.mp4@134.71,12,0.8143,0.0109,-0.0073,1,bottom,10.7,1731,-0,0.002352,0.8714,-0.532,-0.02086,0.0168
dev,2026-12-06_10-42-44.mp4@230.84,12,0.7329,0.0091,-0.0063,1,bottom,2.496,1765,-0,0.0003491,5.439,-0.05318,-0.04014,0.02756
dev,2026-12-06_10-42-44.mp4@245.12,12,0.759,0.6011,-0.0079,1,bottom,7.015,1455,-0.8278,-0.2266,-3.096,0.4835,0.01671,-0.2427
dev,2026-12-06_10-42-44.mp4@261.97,12,0.7394,0.0091,-0.0063,1,top,10.34,1621,-0,0.01115,0.7787,-0.276,-0.02721,0.02986
dev,2026-12-06_10-42-44.mp4@817.39,12,0.9805,0.6026,-0.0083,1,top,12.42,2329,-0.8299,-0.2544,1.028,-0.395,-0.05779,-0.2005
dev,2026-12-06_10-42-44.mp4@817.39,12,0.9805,0.6026,-0.0083,2,right,66.3,1760,-0.5062,-0.05522,-0.8106,-3.329,-0.2005,0.1693
dev,2026-12-06_10-42-44.mp4@817.39,12,0.9805,0.6026,-0.0083,3,bottom,24.41,1195,-0.6916,0.3341,-0.9693,3.101,0.1693,0.1887
dev,2026-12-06_10-42-44.mp4@817.39,12,0.9805,0.6026,-0.0083,4,left,59.49,730.4,-0.5127,85.06,,,,
dev,2026-12-06_10-42-44.mp4@1007.16,12,0.9805,0.6011,-0.0079,1,right,36.83,2149,-0.8278,0.3505,-1.202,0.8074,0.02232,0.3334
dev,2026-12-06_10-42-44.mp4@1007.16,12,0.9805,0.6011,-0.0079,2,bottom,48.36,1855,-0.669,-0.1759,-5.339,8.245,0.3334,-0.4618
dev,2026-12-06_10-42-44.mp4@1315.11,12,0.6612,0.6011,-0.0079,1,right,26.54,1523,-0.8278,0.4431,1.533,-0.8839,-0.04209,0.4723
dev,2026-12-06_22-29-46.mp4@23.23,13,0.9805,0.0091,-0.0063,1,left,24.66,2054,-0,-0.09797,0.8384,-0.9557,-0.2921,0.1221
dev,2026-12-06_22-29-46.mp4@42.10,13,0.9805,0.0091,-0.0063,1,right,32.69,2109,-0,0.08366,3.035,-3.179,-0.08146,0.1818
dev,2026-12-06_22-29-46.mp4@42.10,13,0.9805,0.0091,-0.0063,2,left,25.29,1393,-0.3102,-0.114,-4.036,5.171,0.1818,-0.3303
dev,2026-12-06_22-29-46.mp4@72.11,13,0.5375,0.0091,-0.0063,1,left,12.51,1006,-0,0.004557,2.617,0.8842,0.07587,-0.04938
dev,2026-12-06_22-29-46.mp4@129.71,13,0.5603,0.0091,-0.0063,1,left,6.647,1346,-0,-0.01582,-1.441,-0.6717,-0.1029,0.05449
dev,2026-12-06_22-29-46.mp4@190.22,13,0.8078,0.0102,-0.0044,1,bottom,2.829,1513,-0,0.006703,-6.667,-0.6824,-0.02136,0.02117
dev,2026-12-06_22-29-46.mp4@205.98,13,0.5603,0.0091,-0.0063,1,right,31.81,1124,-0,0.2546,-3.508,2.491,0.1142,0.1158
dev,2026-12-06_22-29-46.mp4@215.84,13,0.9805,0.0091,-0.0063,1,bottom,13.96,1786,-0,0.0237,-4.581,1.143,-0.0005201,0.02401
dev,2026-12-06_22-29-46.mp4@427.82,13,0.9805,0.6011,-0.0079,1,left,37.46,2115,-0.8278,0.3069,-7.674,5.848,0.01742,0.294
dev,2026-12-06_22-29-46.mp4@427.82,13,0.9805,0.6011,-0.0079,2,top,47.85,1688,-0.6751,-0.227,-0.4704,-10.36,0.294,-0.4766
dev,2026-12-06_22-29-46.mp4@427.82,13,0.9805,0.6011,-0.0079,3,right,41.4,1420,-0.7474,0.08789,-0.628,4.456,-0.4766,0.4164
dev,2026-12-06_22-29-46.mp4@445.59,13,0.9805,0.6011,-0.0079,1,left,25.67,2039,-0.8278,5.765,-18.38,8.04,-0.0475,5.797
dev,2026-12-06_22-29-46.mp4@445.59,13,0.9805,0.6011,-0.0079,2,top,61.67,1772,-0.5605,-0.03769,0.3879,38.61,5.797,-6.474
dev,2026-12-06_22-29-46.mp4@669.35,13,0.9805,-0.5788,-0.0047,1,right,44.68,2376,0.7971,0.1617,-5.249,-5.378,-0.04827,0.1996
dev,2026-12-06_22-29-46.mp4@669.35,13,0.9805,-0.5788,-0.0047,2,top,42.29,1782,0.7378,0.1859,6.88,18.56,0.1996,0.03479
dev,2026-12-06_22-29-46.mp4@829.83,13,0.9805,0.6011,-0.0079,1,right,47.08,2197,-0.8278,0.1615,-6.853,6.225,-0.08975,0.2338
dev,2026-12-06_22-29-46.mp4@829.83,13,0.9805,0.6011,-0.0079,2,bottom,40.27,2131,-0.7649,-0.1517,-3.566,-6.975,0.2338,-0.3188
dev,2026-12-06_22-29-46.mp4@882.87,13,0.9805,0.6011,-0.0079,1,right,48.17,1980,-0.8278,0.2472,-0.616,0.2727,-0.005197,0.2506
dev,2026-12-06_22-29-46.mp4@882.87,13,0.9805,0.6011,-0.0079,2,bottom,39.47,1634,-0.7747,-0.05222,2.657,-0.8874,0.2506,-0.2431
dev,2026-12-06_22-29-46.mp4@882.87,13,0.9805,0.6011,-0.0079,3,left,46.79,1607,-0.684,-0.243,-4.127,4.411,-0.2431,-0.07653
dev,2026-12-06_22-29-46.mp4@930.57,13,0.9805,0.6011,-0.0079,1,right,31.36,2396,-0.8278,0.5334,-1.206,2.852,0.4236,0.233
dev,2026-12-06_22-29-46.mp4@930.57,13,0.9805,0.6011,-0.0079,2,bottom,52.5,1812,-0.6161,-0.2441,-7.622,8.197,0.233,-0.5102
dev,2026-12-06_22-29-46.mp4@930.57,13,0.9805,0.6011,-0.0079,3,left,38.21,1505,-0.7831,0.1286,-5.27,-13.69,-0.5102,0.4702
dev,2026-12-06_22-29-46.mp4@930.57,13,0.9805,0.6011,-0.0079,4,right,42.2,1178,-0.6734,-0.2952,-3.104,15.61,0.4702,-0.8709
dev,2026-12-06_22-29-46.mp4@977.34,13,0.9805,-0.5788,-0.0047,1,left,36.35,2312,0.7971,0.1321,-10.84,-8.396,-0.03946,0.1613
dev,2026-12-06_22-29-46.mp4@977.34,13,0.9805,-0.5788,-0.0047,2,bottom,48.71,1856,0.6581,0.376,2.643,26.08,0.1613,0.2426
dev,2026-12-06_22-29-46.mp4@977.34,13,0.9805,-0.5788,-0.0047,3,right,40.77,1618,0.753,0.06852,4.795,-19.79,0.2426,-0.1447
dev,2026-12-06_22-29-46.mp4@977.34,13,0.9805,-0.5788,-0.0047,4,left,43.89,1179,0.6924,0.009657,2.212,9.974,-0.1447,0.1859
dev,2026-12-06_22-57-55.mp4@40.22,14,0.5733,0.0101,-0.0063,1,left,1.32,1134,-0,0.03632,-11.57,-1.519,-0.4052,0.3106
dev,2026-12-06_22-57-55.mp4@51.41,14,0.4593,0.0091,-0.0063,1,top,8.066,927.1,-0,0.01142,-2.086,0.193,-0.0291,0.03127
dev,2026-12-06_22-57-55.mp4@65.74,14,0.4202,0.0036,0.0427,1,left,1.229,869.2,-0,0.06091,-10.86,-0.341,0.01512,0.05056
dev,2026-12-06_22-57-55.mp4@84.98,14,0.6482,0.0118,-0.0073,1,left,9.082,1378,-0,-0.08616,1.228,0.3059,-0.01098,-0.0784
dev,2026-12-06_22-57-55.mp4@317.07,14,0.9805,0.6011,-0.0079,1,right,60.85,2150,-0.8278,0.1593,1.007,-2.237,-0.008314,0.1667
dev,2026-12-06_22-57-55.mp4@317.07,14,0.9805,0.6011,-0.0079,2,bottom,28.52,1649,-0.8799,0.1139,-3.142,6.765,0.1667,0.00144
dev,2026-12-06_22-57-55.mp4@317.07,14,0.9805,0.6011,-0.0079,3,left,53.21,1254,-0.6005,-0.4981,-4.586,-6.039,0.00144,-0.5209
dev,2026-12-06_22-57-55.mp4@361.15,14,0.9805,0.0093,-0.0079,1,bottom,22.06,1920,-0,-0.02861,0.6328,-0.6169,-0.01632,-0.01691
dev,2026-12-06_22-57-55.mp4@361.15,14,0.9805,0.0093,-0.0079,2,left,74.63,1063,-0.2646,-0.05689,0.1068,2.13,-0.01691,-0.03943
dev,2026-12-06_22-57-55.mp4@407.73,14,0.9805,0.6011,-0.0079,1,bottom,15.74,1889,-0.8278,-0.2392,-6.932,2.104,0.003427,-0.2423
dev,2026-12-06_22-57-55.mp4@407.73,14,0.9805,0.6011,-0.0079,2,left,63.27,1421,-0.5035,-0.0515,0.02242,-16.54,-0.2423,0.2244
dev,2026-12-06_22-57-55.mp4@646.66,14,0.7785,0.6011,-0.0079,1,right,51.22,1855,-0.8278,0.2299,1.941,-2.38,0.001335,0.2294
dev,2026-12-06_22-57-55.mp4@646.66,14,0.7785,0.6011,-0.0079,2,bottom,36.94,1486,-0.8017,-0.04358,-0.6519,6.611,0.2294,-0.2141
dev,2026-12-06_22-57-55.mp4@646.66,14,0.7785,0.6011,-0.0079,3,left,48.29,1186,-0.6648,-0.3307,-3.036,-7.597,-0.2141,-0.1815
dev,2026-12-06_22-57-55.mp4@1233.96,14,0.9805,-0.5803,-0.0047,1,left,38.6,2293,0.7992,0.07411,-1.466,-1.817,-0.07504,0.1302
dev,2026-12-06_22-57-55.mp4@1233.96,14,0.9805,-0.5803,-0.0047,2,bottom,47.06,1825,0.6803,0.1841,-8.707,-4.008,0.1302,0.0855
dev,2026-12-06_22-57-55.mp4@1233.96,14,0.9805,-0.5803,-0.0047,3,right,42.03,1591,0.7406,-0.002582,-1.542,11.5,0.0855,-0.08774
dev,2026-12-06_22-57-55.mp4@1293.27,14,0.9805,0.6011,-0.0079,1,right,62.97,1960,-0.8278,0.1438,-0.6792,1.077,0.004682,0.1395
dev,2026-12-06_22-57-55.mp4@1293.27,14,0.9805,0.6011,-0.0079,2,bottom,26.59,1446,-0.8953,0.2361,-6.38,3.256,0.1395,0.1417
dev,2026-12-06_22-57-55.mp4@1293.27,14,0.9805,0.6011,-0.0079,3,left,54.39,1215,-0.5856,-0.4627,0.1924,-8.139,0.1417,-0.6107
dev,2026-12-06_22-57-55.mp4@1293.27,14,0.9805,0.6011,-0.0079,4,top,36.72,517.2,-0.7968,0.05151,2.92,-7.786,-0.6107,0.4824
dev,2026-12-06_22-57-55.mp4@1293.27,14,0.9805,0.6011,-0.0079,5,right,48.63,152.9,-0.6616,-0.1398,,,,
dev,2026-12-06_22-57-55.mp4@1344.97,14,0.9805,-0.5798,-0.0055,1,left,50.3,2041,0.7985,0.1711,0.2996,-1.173,-0.06329,0.2241
dev,2026-12-06_22-57-55.mp4@1344.97,14,0.9805,-0.5798,-0.0055,2,bottom,37.69,1290,0.7895,0.03609,-3.238,0.03339,0.2241,-0.1234
dev,2026-12-06_22-57-55.mp4@1449.80,14,0.9805,-0.5798,-0.0055,1,left,50.43,1947,0.7985,0.2006,2.744,2.891,-0.007167,0.2062
dev,2026-12-06_22-57-55.mp4@1758.60,14,0.9805,-0.5783,-0.0055,1,left,59.68,1934,0.7964,0.1903,2.165,2.95,-0.02421,0.2128
dev,2026-12-06_22-57-55.mp4@1758.60,14,0.9805,-0.5783,-0.0055,2,bottom,29.56,1347,0.8682,-0.113,1.838,-1.247,0.2128,-0.2568
dev,2026-12-07_08-43-09.mp4@5.16,15,0.7524,0.0078,-0.0049,1,right,6.813,1551,-0,-0.0121,-7.712,-1.08,-0.02493,0.004967
dev,2026-12-07_08-43-09.mp4@12.71,15,0.7557,0.0101,-0.0063,1,top,0.5688,1490,-0,0.02025,-2.563,-0.1293,-0.02748,0.03879
dev,2026-12-07_08-43-09.mp4@19.99,15,0.7199,0.0112,-0.0079,1,right,5.66,1516,-0,0.03707,-6.23,1.238,0.09303,-0.02697
dev,2026-12-07_08-43-09.mp4@30.56,15,0.7948,0.0091,-0.0063,1,bottom,3.788,1744,-0,0.003739,2.977,-0.3296,-0.01891,0.01656
dev,2026-12-07_08-43-09.mp4@235.34,15,0.886,0.0091,-0.0063,1,bottom,15.79,1724,-0,-0.008411,2.097,-0.3841,-0.05581,0.03094
dev,2026-12-07_08-43-09.mp4@248.22,15,0.5114,0.0091,-0.0063,1,top,18.34,1007,-0,-0.02133,-2.712,0.7921,-0.08509,0.03946
dev,2026-12-07_08-43-09.mp4@268.59,15,0.9805,-0.5788,-0.0047,1,bottom,12.41,2157,0.7971,0.2894,7.018,1.493,0.02108,0.2698
dev,2026-12-07_08-43-09.mp4@268.59,15,0.9805,-0.5788,-0.0047,2,right,66.28,1963,0.4738,0.04527,-0.1905,-4.725,0.2698,-0.2563
dev,2026-12-07_08-43-09.mp4@268.59,15,0.9805,-0.5788,-0.0047,3,top,24.45,1266,0.6566,0.3043,-3.522,-3.675,-0.2563,0.5199
dev,2026-12-07_08-43-09.mp4@268.59,15,0.9805,-0.5788,-0.0047,4,left,59.46,829.3,0.5035,0.03326,,,,
dev,2026-12-07_08-43-09.mp4@599.59,15,0.9805,-0.5803,-0.0047,1,right,3.267,2014,0.7992,0.2892,-2.583,-0.1006,0.004016,0.2851
dev,2026-12-07_08-43-09.mp4@599.59,15,0.9805,-0.5803,-0.0047,2,top,75.04,1830,0.4835,0.277,2.449,18.84,0.2851,-0.0234
dev,2026-12-07_08-43-09.mp4@599.59,15,0.9805,-0.5803,-0.0047,3,left,14.69,1440,0.5983,0.3099,-2.49,-8.171,-0.0234,0.3699
dev,2026-12-07_08-43-09.mp4@707.22,15,0.6221,-0.5788,-0.0047,1,right,19.5,1469,0.7971,0.06831,0.9243,0.4171,0.04465,0.03919
dev,2026-12-07_08-43-09.mp4@707.22,15,0.6221,-0.5788,-0.0047,2,top,60.48,1203,0.4917,0.0269,0.5437,-0.2233,0.03919,-0.01835
dev,2026-12-07_08-43-09.mp4@815.64,15,0.9414,0.6007,-0.0079,1,right,50.89,1903,-0.8273,0.2269,2.319,-3.775,-0.05165,0.2703
dev,2026-12-07_08-43-09.mp4@815.64,15,0.9414,0.6007,-0.0079,2,bottom,37.22,1745,-0.7987,0.0365,-5.83,11.52,0.2703,-0.1573
dev,2026-12-07_08-43-09.mp4@815.64,15,0.9414,0.6007,-0.0079,3,left,48.21,1519,-0.6669,-0.2732,-1.196,-20.1,-0.1573,-0.1767
dev,2026-12-07_08-43-09.mp4@815.64,15,0.9414,0.6007,-0.0079,4,right,48.83,809.3,-0.7496,-0.005414,,,,
dev,2026-12-07_08-43-09.mp4@815.64,15,0.9414,0.6007,-0.0079,5,top,44.93,409.8,-0.6045,-0.009494,,,,
dev,2026-12-07_09-07-45.mp4@16.35,16,0.9805,0.0122,-0.0068,1,top,9.231,1960,-0,-0.05279,-0.4704,-0.3223,-0.08282,0.004091
dev,2026-12-07_09-07-45.mp4@71.88,16,0.684,0.0086,-0.0039,1,right,2.858,1335,-0,0.2399,-11.12,-0.147,0.2312,0.08572
dev,2026-12-07_09-07-45.mp4@83.97,16,0.6221,0.0101,-0.0063,1,bottom,2.251,1108,-0,-0.01974,-7.324,-0.5852,-0.002114,-0.01836
dev,2026-12-07_09-07-45.mp4@144.87,16,0.9837,0.0085,-0.0034,1,right,16.56,2537,-0,0.0461,4.333,-0.7885,0.0606,0.003582
dev,2026-12-07_09-07-45.mp4@175.50,16,0.8241,0.0101,-0.0063,1,bottom,0.9585,1609,-0,-0.005205,-10.06,-0.0442,-0.0005219,-0.004867
dev,2026-12-07_09-07-45.mp4@188.36,16,0.6612,0.0091,-0.0063,1,left,29.88,1426,-0,-0.06301,2.226,0.1391,-0.1257,0.08786
dev,2026-12-07_09-07-45.mp4@201.11,16,0.7362,0.0091,-0.0063,1,bottom,16.72,1375,-0,-0.01325,-4.82,-1.595,-0.05213,0.02357
dev,2026-12-07_09-07-45.mp4@236.16,16,0.6417,0.0091,-0.0063,1,bottom,4.266,1153,-0,-0.01397,-0.06413,-0.04954,-0.002239,-0.01233
dev,2026-12-07_09-07-45.mp4@251.04,16,0.8632,0.0091,-0.0063,1,bottom,5.802,1846,-0,-0.004575,-10.56,-1.43,-0.03401,0.01864
dev,2026-12-07_09-07-45.mp4@264.43,16,0.5147,-0.5828,-0.0061,1,right,0.1795,1015,0.8026,0.203,0.344,0.2994,0.04562,0.1568
dev,2026-12-07_09-07-45.mp4@294.12,16,0.8893,0.0109,-0.0073,1,bottom,4.542,1702,-0,-0.00319,-6.375,-0.337,0.005913,-0.007204
dev,2026-12-07_09-07-45.mp4@351.84,16,0.9805,-0.5796,-0.0053,1,left,57.59,2036,0.7982,0.1802,-3.704,-5.672,-0.006194,0.1857
dev,2026-12-07_09-07-45.mp4@351.84,16,0.9805,-0.5796,-0.0053,2,bottom,31.41,1487,0.8518,-0.08329,0.5475,10.18,0.1857,-0.2134
dev,2026-12-07_09-07-45.mp4@351.84,16,0.9805,-0.5796,-0.0053,3,right,51.62,1443,0.622,0.3791,1.141,-14.48,-0.2134,0.5417
dev,2026-12-07_09-07-45.mp4@465.16,16,0.6775,0.0091,-0.0063,1,right,2.321,1635,-0,0.05293,-7.118,0.4777,0.1013,-0.01567
dev,2026-12-07_09-07-45.mp4@528.51,16,0.9805,0.0101,-0.0063,1,left,10.41,2709,-0,-0.05489,6.271,-1.342,-0.07788,-0.001211
dev,2026-12-07_09-07-45.mp4@564.13,16,0.9805,0.0101,-0.0063,1,right,42.48,1903,-0,-0.01973,-3.561,2.941,-0.06806,0.06324
dev,2026-12-07_09-07-45.mp4@564.13,16,0.9805,0.0101,-0.0063,2,bottom,52.65,1535,-0.273,0.2108,-0.4294,-5.687,0.06324,0.1339
dev,2026-12-07_09-07-45.mp4@564.13,16,0.9805,0.0101,-0.0063,3,left,40.53,1001,-0.5288,0.3717,-4.901,9.126,0.1339,0.2616
dev,2026-12-07_09-07-45.mp4@564.13,16,0.9805,0.0101,-0.0063,4,right,39.68,649.6,-0.6435,30.78,,,,
dev,2026-12-07_09-07-45.mp4@610.23,16,0.9805,-0.5796,-0.0053,1,left,64.93,2147,0.7982,0.1602,1.956,2.813,-0.06306,0.2192
dev,2026-12-07_09-07-45.mp4@610.23,16,0.9805,-0.5796,-0.0053,2,bottom,24.76,1621,0.9069,0.09119,-0.1654,-0.708,0.2192,-0.09923
dev,2026-12-07_09-07-45.mp4@700.84,16,0.9805,0.6011,-0.0079,1,right,49.48,1929,-0.8278,0.1664,-1.148,1.265,0.01834,0.1515
dev,2026-12-07_09-07-45.mp4@700.84,16,0.9805,0.6011,-0.0079,2,bottom,38.32,1810,-0.7864,-0.07529,-5.219,3.674,0.1515,-0.1923
dev,2026-12-07_09-07-45.mp4@746.37,16,0.9805,0.6011,-0.0079,1,left,77.72,1871,-0.8278,0.03213,0.3733,2.059,0.01132,0.02047
dev,2026-12-07_09-07-45.mp4@791.17,16,0.4007,0.0109,-0.0073,1,right,17.89,724,-0,0.02193,1.104,0.4485,0.01693,0.009833
dev,2026-12-07_09-07-45.mp4@834.67,16,0.4267,0.0091,-0.0063,1,right,11.48,769.9,-0,-0.001045,0.3733,-0.2382,-0.03934,0.02607
dev,2026-12-07_09-07-45.mp4@1010.90,16,0.9414,0.0091,-0.0063,1,right,43.91,1938,-0,0.02601,1.724,1.547,-0.0008072,0.02638
dev,2026-12-07_09-07-45.mp4@1127.48,16,0.9805,-0.5803,-0.0047,1,left,67.07,2392,0.7992,0.128,1.381,3.295,-0.01503,0.1423
dev,2026-12-07_09-07-45.mp4@1127.48,16,0.9805,-0.5803,-0.0047,2,bottom,22.76,1667,0.9212,0.2178,-5.343,-2.425,0.1423,0.09295
dev,2026-12-07_11-28-31.mp4@15.68,17,0.8404,0.0091,-0.0063,1,bottom,16.06,1514,-0,-0.007828,-0.6362,-1.212,-0.04811,0.02612
dev,2026-12-07_11-28-31.mp4@32.25,17,0.5798,0.0088,-0.0075,1,left,10.49,1114,-0,-0.02992,3.251,0.1884,-0.04744,0.002195
dev,2026-12-07_11-32-25.mp4@30.56,18,0.6059,0.0091,-0.0063,1,right,6.973,1051,-0,-0.1648,-1.605,1.014,0.1342,-0.258
dev,2026-12-07_11-32-25.mp4@61.96,18,0.9805,0.0091,-0.0063,1,left,6.65,2094,-0,0.01526,,,,
dev,2026-12-07_11-32-25.mp4@155.52,18,0.8208,0.0091,-0.0063,1,bottom,11.89,1579,-0,0.007189,-6.08,1.241,-6.834287597949832e-05,0.00715
dev,2026-12-07_11-32-25.mp4@172.60,18,0.6156,0.0106,-0.0063,1,bottom,21.14,1077,-0,0.001564,-1.399,-0.8193,-0.01602,0.01306
dev,2026-12-07_12-37-03.mp4@5.70,19,0.7362,0.0101,-0.0063,1,left,6.121,1483,-0,0.02042,-2.887,-0.08521,-0.02298,0.03615
dev,2026-12-07_12-37-03.mp4@18.49,19,0.4202,0.0091,-0.0063,1,right,24.89,929.8,-0,0.06941,0.5651,-0.3468,0.02055,0.05474
dev,2026-12-07_12-37-03.mp4@89.47,19,0.6059,0.0088,-0.0075,1,left,16.77,1239,-0,0.01565,0.4574,0.5048,0.08976,-0.04706
dev,2026-12-07_12-37-03.mp4@161.95,19,0.5863,0.0091,-0.0063,1,right,39.3,1153,-0,-0.01847,-2.517,1.908,-0.05422,0.04769
dev,2026-12-07_12-37-03.mp4@174.26,19,0.5831,0.0091,-0.0063,1,right,25.13,1099,-0,-0.009968,-4.627,-2.416,-0.04521,0.01851
dev,2026-12-07_12-37-03.mp4@201.43,19,0.4788,0.0102,-0.0044,1,right,41.47,1136,-0,-0.382,2.349,-1.309,-1.415,1.349
dev,2026-12-07_12-37-03.mp4@279.98,19,0.5342,0.0091,-0.0063,1,left,36.29,1061,-0,-0.08045,-4.905,-1.272,0.3695,-0.5321
dev,2026-12-07_17-16-52.mp4@40.24,20,0.4463,0.0093,-0.0075,1,right,22.95,1146,-0,-0.03352,-2.177,0.5752,-0.07032,0.01805
dev,2026-12-07_17-16-52.mp4@269.71,20,0.658,0.0091,-0.0063,1,left,14.49,1355,-0,-0.02767,1.065,0.423,0.0596,-0.06649
dev,2026-12-07_17-16-52.mp4@373.17,20,0.5603,0.0085,-0.0034,1,right,16.28,1549,-0,-0.02069,-3.691,-1.037,-0.009189,-0.01426
dev,2026-12-07_17-16-52.mp4@590.14,20,0.57,0.0109,-0.0073,1,left,27.56,1234,-0,-0.2271,-6.424,2.992,-0.06236,-0.1531
dev,2026-12-07_17-16-52.mp4@599.88,20,0.7231,0.0109,-0.0073,1,left,36.28,1358,-0,0.05913,1.13,-0.4595,0.03142,0.02083
dev,2026-12-07_17-16-52.mp4@693.48,20,0.9805,0.0109,-0.0073,1,right,59.94,2028,-0,0.01288,-0.4415,-0.1289,0.002932,0.009046
dev,2026-12-07_19-48-10.mp4@10.91,21,0.9055,0.0073,-0.0048,1,top,19.36,1869,-0,-0.002838,3.607,1.042,-0.04141,0.02677
dev,2026-12-07_19-48-10.mp4@220.62,21,0.5342,0.0109,-0.0073,1,left,10.76,1059,-0,-0.01606,0.1464,-0.4851,-0.02337,-0.000594
dev,2026-12-07_19-48-10.mp4@237.20,21,0.7915,-0.5803,-0.0047,1,bottom,6.113,1646,0.7992,0.2078,-0.6354,-0.6215,-0.05195,0.2626
dev,2026-12-07_19-48-10.mp4@333.47,21,0.8795,0.0091,-0.0063,1,bottom,12.5,2051,-0,0.01481,-2.351,0.1588,-0.008034,0.0204
dev,2026-12-07_19-48-10.mp4@347.16,21,0.798,0.0091,-0.0063,1,top,9.107,1457,-0,0.01193,-4.763,0.9058,0.005896,0.007776
dev,2026-12-07_19-48-10.mp4@366.40,21,0.6319,0.6011,-0.0079,1,right,53.72,2014,-0.8278,0.2961,3.888,-5.029,0.1133,0.1993
dev,2026-12-07_19-48-10.mp4@470.39,21,0.5831,0.0091,-0.0063,1,left,4.419,1104,-0,-0.005027,0.6574,0.7865,0.0985,-0.07184
dev,2026-12-07_19-48-10.mp4@571.64,21,0.8534,0.0091,-0.0063,1,bottom,5.192,1971,-0,-0.00575,1.641,-0.07646,-0.02263,0.00959
dev,2026-12-07_19-48-10.mp4@595.01,21,0.5375,0.0091,-0.0063,1,left,22.35,1088,-0,0.03718,0.1072,-0.2363,0.01428,0.02677
dev,2026-12-07_19-48-10.mp4@764.22,21,0.8176,0.0091,-0.0063,1,bottom,25.48,1711,-0,0.05919,2.566,1.693,0.04255,0.03306
dev,2026-12-07_19-48-10.mp4@1052.23,21,0.9805,0.6007,-0.0079,1,bottom,9.953,1969,-0.8273,-0.3201,-10.98,1.472,-0.1287,-0.1984
dev,2026-12-07_19-48-10.mp4@1052.23,21,0.9805,0.6007,-0.0079,2,left,68.55,1750,-0.505,-0.002706,-3.361,-17.4,-0.1984,0.2157
dev,2026-12-07_19-48-10.mp4@1052.23,21,0.9805,0.6007,-0.0079,3,top,21.97,948.3,-0.6726,0.3205,4.978,2.504,0.2157,0.1433
dev,2026-12-07_20-37-44.mp4@38.07,22,0.5114,0.0091,-0.0063,1,right,22.53,1047,-0,-0.02756,-2.488,-1.928,-0.1723,0.09913
dev,2026-12-07_20-37-44.mp4@67.53,22,0.9805,-0.5788,-0.0047,1,left,55.74,2102,0.7971,0.08452,-4.866,-8.206,-0.05522,0.1326
dev,2026-12-07_20-37-44.mp4@67.53,22,0.9805,-0.5788,-0.0047,2,bottom,33.15,2021,0.8364,-0.09629,-5.411,7.421,0.1326,-0.1839
dev,2026-12-07_21-44-56.mp4@146.67,23,0.7655,0.0091,-0.0063,1,bottom,12.17,1561,-0,-0.0134,-5.339,0.6291,-0.06763,0.03355
dev,2026-12-07_21-44-56.mp4@159.29,23,0.557,0.0091,-0.0063,1,left,21.33,1216,-0,0.03156,-2.768,-0.04201,-0.1441,0.1366
dev,2026-12-07_21-44-56.mp4@221.55,23,0.645,0.0091,-0.0063,1,left,12.4,1421,-0,-0.1567,-5.849,0.6507,-0.1668,-0.04329
dev,2026-12-07_21-44-56.mp4@245.68,23,0.5733,-0.5798,-0.0055,1,right,9.884,1354,0.7985,0.1906,-6.867,2.884,0.506,-0.3575
dev,2026-12-07_21-44-56.mp4@339.70,23,0.6678,0.0103,-0.005,1,bottom,3.854,1333,-0,-0.03092,4.659,-0.1543,-0.0962,0.03436
dev,2026-12-07_21-44-56.mp4@349.87,23,0.5049,0.0084,-0.0036,1,right,14.31,1126,-0,-0.0185,-5.91,-2.118,-0.176,0.1046
dev,2026-12-07_21-44-56.mp4@427.40,23,0.5831,0.0091,-0.0063,1,right,7.234,1156,-0,0.03214,2.135,1.068,0.1079,-0.04193
dev,2026-12-07_21-44-56.mp4@516.99,23,0.9251,0.0091,-0.0063,1,top,7.949,1909,-0,-0.0008193,4.154,-0.4544,0.002931,-0.002748
dev,2026-12-07_21-44-56.mp4@653.91,23,0.9805,0.6011,-0.0079,1,right,41.45,2014,-0.8278,0.2373,-1.742,1.548,0.00309,0.2343
dev,2026-12-07_21-44-56.mp4@653.91,23,0.9805,0.6011,-0.0079,2,bottom,44.76,1747,-0.7129,-0.1889,-3.791,2.117,0.2343,-0.3796
dev,2026-12-07_21-44-56.mp4@653.91,23,0.9805,0.6011,-0.0079,3,left,43.43,1379,-0.724,-0.105,-0.9446,-10.38,-0.3796,0.1642
dev,2026-12-07_21-44-56.mp4@839.52,23,0.6971,0.6007,-0.0079,1,left,23.07,1500,-0.8273,0.4665,1.551,0.7745,0.1632,0.3578
dev,2026-12-07_21-44-56.mp4@839.52,23,0.6971,0.6007,-0.0079,2,top,58.13,1183,-0.5349,-0.04817,4.366,-0.7964,0.3578,-0.4675
dev,2026-12-07_21-44-56.mp4@958.33,23,0.8339,-0.5803,-0.0047,1,top,3.048,2054,0.7992,0.2308,-0.7576,-0.1748,-0.0395,0.27
dev,2026-12-07_21-44-56.mp4@958.33,23,0.8339,-0.5803,-0.0047,2,left,75.31,1484,0.4839,0.03382,1.268,14.19,0.27,-0.25
dev,2026-12-07_21-44-56.mp4@958.33,23,0.8339,-0.5803,-0.0047,3,bottom,14.65,1016,0.5964,0.2685,-1.993,-9.619,-0.25,0.474
dev,2026-12-07_22-05-56.mp4@50.59,24,0.5472,0.008,-0.0058,1,left,23.17,1064,-0,0.002446,-4.3,2.68,0.07449,-0.05353
dev,2026-12-07_22-05-56.mp4@65.91,24,0.4886,-0.5796,-0.0053,1,right,4.618,952.8,0.7982,0.3092,2.573,0.9419,0.1291,0.1832
dev,2026-12-07_22-05-56.mp4@142.11,24,0.9805,0.0091,-0.0063,1,right,74.07,2374,-0,0.01605,-1.153,2.327,-0.0584,0.0785
dev,2026-12-07_22-05-56.mp4@172.28,24,0.9837,-0.5758,-0.0056,1,top,2.746,1918,0.793,0.2304,2.696,0.1061,-0.001544,0.2319
dev,2026-12-07_22-05-56.mp4@259.55,24,0.6645,0.0083,-0.0047,1,left,20.88,1336,-0,-0.01162,1.148,-0.6387,0.005731,-0.01576
dev,2026-12-07_22-05-56.mp4@344.54,24,0.7524,0.0078,-0.0032,1,bottom,8.327,1706,-0,-0.004184,4.329,0.4176,-0.02804,0.01512
dev,2026-12-07_22-05-56.mp4@444.38,24,0.6189,0.0091,-0.0063,1,left,22.26,1200,-0,-0.002409,-6.31,-2.344,0.02451,-0.02046
dev,2026-12-07_22-05-56.mp4@475.64,24,0.8893,-0.5783,-0.0055,1,bottom,1.223,1792,0.7964,0.1945,-9.716,-0.2244,-0.0548,0.2504
dev,2026-12-07_22-05-56.mp4@673.70,24,0.7134,0.6007,-0.0079,1,right,26.43,1520,-0.8273,0.375,-4.03,1.995,0.00253,0.3745
dev,2026-12-07_22-05-56.mp4@855.42,24,0.9805,-0.5803,-0.0047,1,left,59.46,2378,0.7992,0.2011,-4.135,-7.313,0.00042,0.2013
dev,2026-12-07_22-05-56.mp4@855.42,24,0.9805,-0.5803,-0.0047,2,bottom,29.72,1553,0.8667,-0.08554,-1.335,9.429,0.2013,-0.2251
dev,2026-12-07_22-26-08.mp4@35.91,25,0.6319,0.0091,-0.0063,1,top,10.1,1103,-0,0.004982,-2.205,-0.1112,0.01134,-0.00283
dev,2026-12-07_22-26-08.mp4@51.13,25,0.8534,0.0088,-0.0075,1,bottom,20.15,1680,-0,-0.02076,-8.275,-3.422,-0.02166,-0.005175
dev,2026-12-07_22-26-08.mp4@120.20,25,0.4658,0.0093,-0.008,1,right,27.73,846,-0,0.1142,0.306,-0.3348,-0.1724,0.3202
dev,2026-12-07_22-26-08.mp4@152.27,25,0.9805,0.0076,-0.0047,1,left,53.01,2149,-0,-0.03127,-1.867,-3.248,-0.1295,0.1251
dev,2026-12-07_22-26-08.mp4@152.27,25,0.9805,0.0076,-0.0047,2,bottom,39.92,1604,0.2202,0.02594,3.991,9.289,0.1251,-0.1267
dev,2026-12-07_22-26-08.mp4@152.27,25,0.9805,0.0076,-0.0047,3,right,55.77,1180,0.534,-0.006714,-2.429,-23.47,-0.1267,0.1284
dev,2026-12-07_22-26-08.mp4@323.95,25,0.9805,-0.5788,-0.0047,1,top,0.1737,2209,0.7971,0.191,4.842,-0.2403,-0.1052,0.2974
dev,2026-12-07_22-26-08.mp4@323.95,25,0.9805,-0.5788,-0.0047,2,left,78.23,1795,0.4862,0.05569,0.8239,10.69,0.2974,-0.2507
dev,2026-12-07_22-26-08.mp4@323.95,25,0.9805,-0.5788,-0.0047,3,bottom,11.59,1466,0.5759,0.2918,3.144,-6.469,-0.2507,0.4982
dev,2026-12-07_22-26-08.mp4@360.86,25,0.9805,0.6007,-0.0079,1,right,64.14,2113,-0.8273,0.09816,1.58,-2.893,0.02345,0.07655
dev,2026-12-07_22-26-08.mp4@360.86,25,0.9805,0.6007,-0.0079,2,bottom,25.48,1621,-0.9035,0.09981,-0.3734,4.573,0.07655,0.03368
dev,2026-12-07_22-26-08.mp4@360.86,25,0.9805,0.6007,-0.0079,3,left,54.97,1352,-0.5814,-0.453,0.03425,-6.563,0.03368,-0.4871
dev,2026-12-07_22-26-08.mp4@534.75,25,0.9805,-0.5788,-0.0047,1,right,19.6,2111,0.7971,0.03694,8.443,3.023,0.005433,0.03346
dev,2026-12-07_22-26-08.mp4@534.75,25,0.9805,-0.5788,-0.0047,2,top,60.45,2130,0.4926,0.03523,7.111,-0.9808,0.03346,-0.003418
dev,2026-12-07_22-26-08.mp4@605.33,25,0.9805,0.6011,-0.0079,1,right,66.14,2337,-0.8278,0.1151,-2.369,5.552,0.03515,0.08253
dev,2026-12-07_22-26-08.mp4@605.33,25,0.9805,0.6011,-0.0079,2,bottom,23.63,1615,-0.917,-0.2148,4.367,-5.322,0.08253,-0.2868
dev,2026-12-07_22-26-08.mp4@626.86,25,0.9837,0.6011,-0.0079,1,left,45.33,2052,-0.8278,5.415,,,,
dev,2026-12-07_22-26-08.mp4@626.86,25,0.9837,0.6011,-0.0079,2,bottom,43.77,1395,-0.6788,-0.02107,,,,
dev,2026-12-07_22-26-08.mp4@626.86,25,0.9837,0.6011,-0.0079,3,right,51.11,928.7,-0.5033,0.02107,,,,
dev,2026-12-07_22-26-08.mp4@664.17,25,0.9805,0.0091,-0.0063,1,left,42.53,2294,-0,-0.07212,-10.19,-9.941,-0.06537,0.007671
dev,2026-12-07_22-26-08.mp4@664.17,25,0.9805,0.0091,-0.0063,2,bottom,52.68,1707,0.2728,0.003165,-5.914,15.58,0.007671,-0.005875
dev,2026-12-07_22-26-08.mp4@664.17,25,0.9805,0.0091,-0.0063,3,right,40.28,1082,0.5283,-0.2291,-3.727,-10.49,-0.005875,-0.2284
dev,2026-12-07_22-26-08.mp4@696.40,25,0.9805,0.0091,-0.0063,1,left,42.79,1893,-0,-0.05767,1.037,1.479,0.04806,-0.1174
dev,2026-12-07_22-26-08.mp4@696.40,25,0.9805,0.0091,-0.0063,2,bottom,52.34,1604,0.2716,-0.1628,-6.45,-13.23,-0.1174,-0.02176
dev,2026-12-07_22-26-08.mp4@696.40,25,0.9805,0.0091,-0.0063,3,right,40.85,987.8,0.529,-0.3272,-2.481,15.63,-0.02176,-0.3159
dev,2026-12-08_00-41-13.mp4@193.95,26,0.9805,0.0091,-0.0063,1,left,38.77,1996,-0,0.06611,0.355,-0.1207,0.02012,0.04141
dev,2026-12-08_00-41-13.mp4@344.78,26,0.5114,0.6007,-0.0079,1,top,7.233,934.8,-0.8273,-0.2262,4.583,-0.9375,-0.02866,-0.1986
dev,2026-12-08_00-41-13.mp4@460.15,26,0.7199,0.0083,-0.0047,1,left,9.704,1472,-0,-0.002915,-2.926,0.5138,0.05046,-0.03766
dev,2026-12-08_00-41-13.mp4@608.19,26,0.9805,0.0085,-0.0034,1,right,2.473,2048,-0,-0.0232,4.053,0.3009,0.0124,-0.03163
dev,2026-12-08_00-41-13.mp4@633.73,26,0.9805,0.0091,-0.0063,1,left,1.398,2089,-0,0.03936,-4.02,-1.219,-0.2371,0.2
dev,2026-12-08_00-41-13.mp4@725.16,26,0.8339,0.0109,-0.0073,1,bottom,16.31,1512,-0,-0.01428,2.729,0.6877,-0.004993,-0.01076
dev,2026-12-08_00-41-13.mp4@850.30,26,0.6254,0.0112,-0.0079,1,left,39.42,1772,-0,-0.174,-4.63,3.514,-0.2123,0.0857
dev,2026-12-08_00-41-13.mp4@863.96,26,0.7329,0.0088,-0.0079,1,bottom,18.89,1249,-0,0.004432,-6.084,1.201,-0.03502,0.02945
dev,2026-12-08_00-41-13.mp4@880.23,26,0.5798,0.0101,-0.0063,1,right,33.42,1138,-0,0.1153,3.003,-3.348,-0.1286,0.2719
dev,2026-12-08_09-17-55.mp4@32.62,27,0.9805,0.0109,-0.0073,1,right,42.73,2345,-0,0.0944,-9.778,-8.62,0.07305,0.005345
dev,2026-12-08_09-17-55.mp4@53.00,27,0.9805,0.0109,-0.0073,1,right,40.27,2151,-0,-0.03096,,,,
dev,2026-12-08_10-25-06.mp4@143.72,28,0.9805,0.0109,-0.0073,1,right,35.66,2174,-0,0.03005,-6.303,3.171,-0.1356,0.194
dev,2026-12-08_10-25-06.mp4@143.72,28,0.9805,0.0109,-0.0073,2,bottom,61.04,1477,-0.3003,0.03874,-3.997,-2.1,0.194,-0.1863
dev,2026-12-08_10-25-06.mp4@143.72,28,0.9805,0.0109,-0.0073,3,left,30.48,1290,-0.5049,0.3096,-0.9073,-3.525,-0.1863,0.4642
dev,2026-12-08_10-25-06.mp4@143.72,28,0.9805,0.0109,-0.0073,4,right,31.45,797.8,-0.5263,-0.06163,2.371,11.48,0.4642,-0.6239
dev,2026-12-08_10-25-06.mp4@189.29,28,0.7883,0.0091,-0.0063,1,right,33.96,1772,-0,-0.06694,2.392,-1.384,-0.02743,-0.0332
dev,2026-12-08_10-25-06.mp4@189.29,28,0.7883,0.0091,-0.0063,2,bottom,63.01,1179,-0.3061,0.04239,1.128,2.332,-0.0332,0.08066
dev,2026-12-08_10-25-06.mp4@189.29,28,0.7883,0.0091,-0.0063,3,left,28.22,818.1,-0.4976,0.312,0.1901,0.2093,0.08066,0.2465
dev,2026-12-08_10-25-06.mp4@189.29,28,0.7883,0.0091,-0.0063,4,right,29.62,450.5,-0.499,-0.07178,0.8288,3.957,0.2465,-0.3668
dev,2026-12-08_12-54-53.mp4@34.80,29,0.8111,0.0106,-0.0063,1,bottom,12.75,1894,-0,-0.005846,-0.9089,0.03188,-0.03197,0.01642
dev,2026-12-08_12-54-53.mp4@44.87,29,0.5081,0.0091,-0.0063,1,left,10.22,1037,-0,0.004814,-0.5234,0.3915,0.03494,-0.01928
dev,2026-12-08_12-54-53.mp4@56.49,29,0.5375,0.6011,-0.0079,1,left,2.532,1062,-0.8278,-0.229,2.267,0.2586,0.02803,-0.2577
dev,2026-12-08_12-54-53.mp4@77.66,29,0.9837,0.0106,-0.0063,1,left,8.742,2097,-0,0.005564,8.345,3.571,0.4308,-0.2898
dev,2026-12-08_12-54-53.mp4@89.78,29,0.9837,0.6007,-0.0079,1,left,11.93,1862,-0.8273,-0.1278,-7.941,1.628,-0.01981,-0.1094
dev,2026-12-08_12-54-53.mp4@110.69,29,0.9805,0.0088,-0.0075,1,bottom,11.86,1815,-0,-0.00601,-7.849,-1.295,0.02629,-0.02424
dev,2026-12-08_13-01-23.mp4@55.42,30,0.8078,0.0085,-0.0034,1,bottom,0.2208,1625,-0,-0.004144,2.77,-0.1498,-0.00585,-0.0001941
dev,2026-12-08_13-01-23.mp4@132.31,30,0.9805,0.0109,-0.0073,1,left,39.29,2495,-0,-0.2404,-1.816,-0.9809,0.02129,-0.2644
dev,2026-12-08_13-01-23.mp4@192.66,30,0.9805,0.0091,-0.0063,1,left,58.05,1971,-0,0.1002,-3.237,-4.438,0.02038,0.077
dev,2026-12-08_13-01-23.mp4@192.66,30,0.9805,0.0091,-0.0063,2,bottom,33.82,1129,0.1916,-0.04864,-3.662,4.057,0.077,-0.1079
dev,2026-12-08_13-01-23.mp4@289.78,30,0.6515,0.0109,-0.0073,1,right,2.461,1427,-0,0.004592,2.277,0.503,0.08098,-0.05039
dev,2026-12-08_13-01-23.mp4@315.56,30,0.6026,0.0109,-0.0073,1,left,37.34,1324,-0,0.1379,-3.457,2.602,0.03768,0.09187
dev,2026-12-08_13-01-23.mp4@391.28,30,0.4495,0.0076,-0.0046,1,left,24.66,876.9,-0,-0.03915,1.359,-0.6707,-0.01691,-0.02672
dev,2026-12-08_13-01-23.mp4@446.39,30,0.9805,0.6007,-0.0079,1,left,5.886,2050,-0.8273,-0.2576,4.289,-0.9065,-0.05319,-0.206
dev,2026-12-08_13-01-23.mp4@446.39,30,0.9805,0.6007,-0.0079,2,top,72.5,1503,-0.5088,-0.1745,4.522,-12.08,-0.206,0.04637
dev,2026-12-08_13-01-23.mp4@446.39,30,0.9805,0.6007,-0.0079,3,right,17.49,1700,-0.6451,0.3079,-8.018,11.07,0.04637,0.2443
dev,2026-12-08_13-01-23.mp4@489.36,30,0.8795,0.6007,-0.0079,1,bottom,1.386,2452,-0.8273,-0.2238,-4.008,-0.1796,-0.06192,-0.1618
dev,2026-12-08_13-01-23.mp4@489.36,30,0.8795,0.6007,-0.0079,2,left,76.98,1339,-0.5152,-0.007484,-0.4177,-5.21,-0.1618,0.1608
dev,2026-12-08_13-01-23.mp4@489.36,30,0.8795,0.6007,-0.0079,3,top,12.93,1078,-0.6161,0.3277,-2.474,4.312,0.1608,0.1953
dev,2026-12-08_13-01-23.mp4@734.94,30,0.7915,-0.5783,-0.0055,1,right,36.09,1647,0.7964,0.1539,3.125,1.995,-0.06587,0.2025
dev,2026-12-08_13-01-23.mp4@734.94,30,0.7915,-0.5783,-0.0055,2,top,48.89,1471,0.6554,0.3436,2.089,-1.233,0.2025,0.1799
dev,2026-12-08_13-01-23.mp4@734.94,30,0.7915,-0.5783,-0.0055,3,left,40.69,1215,0.7543,0.02456,-0.975,0.224,0.1799,-0.1436
dev,2026-12-08_13-01-23.mp4@785.52,30,0.9805,-0.5803,-0.0047,1,right,63.67,2484,0.7992,0.2017,-4.023,-7.144,0.07535,0.1317
dev,2026-12-08_13-01-23.mp4@785.52,30,0.9805,-0.5803,-0.0047,2,top,25.88,1722,0.8982,-0.1804,-1.715,8.18,0.1317,-0.2776
dev,2026-12-08_13-01-23.mp4@785.52,30,0.9805,-0.5803,-0.0047,3,left,54.77,1292,0.5794,0.4952,2.634,-11.48,-0.2776,0.7306
dev,2026-12-08_13-01-23.mp4@828.46,30,0.9805,-0.5783,-0.0055,1,right,30.58,2212,0.7964,0.1392,3.884,2.491,0.02886,0.1187
dev,2026-12-08_13-01-23.mp4@828.46,30,0.9805,-0.5783,-0.0055,2,top,52.89,2050,0.6014,0.4274,-4.216,-11.18,0.1187,0.3166
dev,2026-12-08_13-01-23.mp4@828.46,30,0.9805,-0.5783,-0.0055,3,left,37.89,1513,0.7846,-0.07969,2.055,16.93,0.3166,-0.3366
dev,2026-12-08_13-01-23.mp4@828.46,30,0.9805,-0.5783,-0.0055,4,right,42.03,1166,0.6705,0.02278,-3.734,-22.17,-0.3366,0.4354
dev,2026-12-08_13-01-23.mp4@828.46,30,0.9805,-0.5783,-0.0055,5,left,36.76,337.9,0.4865,0.428,,,,
dev,2026-12-08_13-01-23.mp4@875.47,30,0.9805,-0.5829,-0.0067,1,bottom,11.29,2572,0.8028,0.2233,-8.386,-1.729,-0.003717,0.2266
dev,2026-12-08_13-01-23.mp4@875.47,30,0.9805,-0.5829,-0.0067,2,right,67.39,1820,0.4798,0.08967,-1.254,22.01,0.2266,-0.1616
dev,2026-12-08_13-01-23.mp4@875.47,30,0.9805,-0.5829,-0.0067,3,top,23.16,1148,0.6545,0.2266,0.02169,-8.747,-0.1616,0.3702
dev,2026-12-08_13-01-23.mp4@875.47,30,0.9805,-0.5829,-0.0067,4,left,60.47,665.8,0.4895,0.04997,0.01223,30.27,0.3702,-0.3779
dev,2026-12-08_13-57-03.mp4@4.00,31,0.9805,0.0101,-0.0063,1,right,9.88,2154,-0,0.04445,-5.532,1.157,0.03944,0.01695
dev,2026-12-08_13-57-03.mp4@17.55,31,0.9121,0.0109,-0.0073,1,bottom,1.686,1834,-0,-0.0005322,-7.838,-0.4577,-0.03057,0.02021
dev,2026-12-08_13-57-03.mp4@32.87,31,0.645,0.0091,-0.0063,1,left,35.65,2271,-0,-0.2287,3.819,2.243,-0.09386,-0.1163
dev,2026-12-08_13-57-03.mp4@66.10,31,0.4397,0.0101,-0.0063,1,left,9.628,836.3,-0,0.03079,-3.218,-0.4231,0.01997,0.01739
dev,2026-12-08_13-57-03.mp4@120.11,31,0.7427,0.0085,-0.0034,1,left,4.282,1614,-0,-0.03502,-3.463,0.4144,0.04252,-0.06333
dev,2026-12-08_13-57-03.mp4@132.63,31,0.8599,0.0109,-0.0073,1,bottom,12.26,1730,-0,0.00794,-8.698,1.794,0.002773,0.005985
dev,2026-12-08_13-57-03.mp4@213.65,31,0.9805,0.0091,-0.0063,1,left,21.3,2177,-0,0.08939,-10.16,2.257,-0.3197,0.3226
dev,2026-12-08_13-57-03.mp4@227.77,31,0.8664,0.0101,-0.0063,1,bottom,5.465,1712,-0,0.002559,2.748,-0.1366,0.01323,-0.006391
dev,2026-12-08_13-57-03.mp4@254.43,31,0.5407,0.0118,-0.0073,1,right,39.7,1190,-0,-0.08793,-0.7176,-1.034,-0.06483,-0.008534
dev,2026-12-08_13-57-03.mp4@254.43,31,0.5407,0.0118,-0.0073,2,top,56.16,674.4,0.2849,-0.03232,1.667,4.648,-0.008534,-0.02222
dev,2026-12-08_13-57-03.mp4@254.43,31,0.5407,0.0118,-0.0073,3,left,36.17,320.4,0.5202,-0.3899,-0.6685,-5.743,-0.02222,-0.3785
dev,2026-12-08_13-57-03.mp4@332.99,31,0.5831,0.0091,-0.0063,1,right,28.11,1089,-0,0.02917,1.352,0.9069,0.009763,0.0175
dev,2026-12-08_13-57-03.mp4@407.02,31,0.5863,-0.5788,-0.0047,1,right,3.545,1303,0.7971,0.1989,6.707,-0.2289,0.01685,0.1814
dev,2026-12-08_13-57-03.mp4@472.66,31,0.9479,-0.5783,-0.0055,1,top,0.9173,1776,0.7964,0.2175,5.096,-0.02228,0.001083,0.2163
dev,2026-12-08_13-57-03.mp4@498.93,31,0.8208,0.0091,-0.0063,1,top,3.968,1581,-0,0.007286,1.6,0.1608,0.01801,-0.004963
dev,2026-12-08_13-57-03.mp4@603.22,31,0.7524,-0.5783,-0.0055,1,right,31.91,1942,0.7964,0.4095,-3.333,-1.717,0.2724,0.2145
dev,2026-12-08_13-57-03.mp4@603.22,31,0.7524,-0.5783,-0.0055,2,top,51.68,1459,0.6144,0.4593,4.946,14.42,0.2145,0.2307
dev,2026-12-08_13-57-03.mp4@603.22,31,0.7524,-0.5783,-0.0055,3,left,38.75,1203,0.7749,-0.084,-2.016,-16.24,0.2307,-0.2981
dev,2026-12-08_13-57-03.mp4@746.74,31,0.9186,0.6011,-0.0079,1,top,4.736,2065,-0.8278,-0.2461,8.833,-0.7922,-0.01545,-0.231
dev,2026-12-08_13-57-03.mp4@746.74,31,0.9186,0.6011,-0.0079,2,right,73.64,1628,-0.5107,-0.0641,2.068,-1.434,-0.231,0.1816
dev,2026-12-08_13-57-03.mp4@746.74,31,0.9186,0.6011,-0.0079,3,bottom,16.39,1177,-0.6382,0.3345,0.8056,5.354,0.1816,0.1786
dev,2026-12-08_13-57-03.mp4@1026.01,31,0.9805,-0.5796,-0.0053,1,left,39.42,2458,0.7982,0.1369,2.271,2.247,0.04874,0.1004
dev,2026-12-08_13-57-03.mp4@1026.01,31,0.9805,-0.5796,-0.0053,2,bottom,46.39,1824,0.688,0.2557,-4.409,-7.838,0.1004,0.1653
dev,2026-12-08_13-57-03.mp4@1026.01,31,0.9805,-0.5796,-0.0053,3,right,42.4,1296,0.7354,0.07216,0.7705,13.49,0.1653,-0.07514
dev,2026-12-08_13-57-03.mp4@1026.01,31,0.9805,-0.5796,-0.0053,4,left,44.9,1162,0.705,0.01918,-0.1739,-15.73,-0.07514,0.1111
dev,2026-12-08_15-11-36.mp4@163.56,34,0.9805,0.0109,-0.0073,1,top,53.75,2001,-0,0.1203,3.273,-3.604,0.05545,0.05394
dev,2026-12-08_15-11-36.mp4@163.56,34,0.9805,0.0109,-0.0073,2,right,39.13,1611,-0.2161,0.2014,-5.701,11.13,0.05394,0.1353
dev,2026-12-08_15-11-36.mp4@163.56,34,0.9805,0.0109,-0.0073,3,left,33.03,1147,-0.5326,-0.07036,2.422,-11.13,0.1353,-0.2343
dev,2026-12-08_15-11-36.mp4@163.56,34,0.9805,0.0109,-0.0073,4,right,25.71,479.6,-0.2934,0.04683,0.6902,6.459,-0.2343,0.2466
dev,2026-12-08_15-11-36.mp4@392.98,34,0.9805,0.0088,-0.0075,1,left,46.76,2885,-0,-0.02269,4.552,-4.532,0.007406,-0.03177
dev,2026-12-08_15-11-36.mp4@392.98,34,0.9805,0.0088,-0.0075,2,top,47.41,1429,-0.2528,-0.002331,-3.695,13.12,-0.03177,0.03633
dev,2026-12-08_15-11-36.mp4@392.98,34,0.9805,0.0088,-0.0075,3,right,46.64,1235,-0.5358,0.2182,-0.4321,-16.74,0.03633,0.1849
dev,2026-12-08_15-11-36.mp4@392.98,34,0.9805,0.0088,-0.0075,4,left,45.08,520.9,-0.7108,-0.04229,-0.1788,20.21,0.1849,-0.2673
dev,2026-12-08_15-11-36.mp4@407.48,34,0.9805,0.0101,-0.0063,1,left,46.75,2076,-0,-0.001826,4.339,-4.762,-0.02071,0.02331
dev,2026-12-08_15-11-36.mp4@407.48,34,0.9805,0.0101,-0.0063,2,top,47.45,1558,-0.2529,0.02454,-3.592,13.72,0.02331,-0.003846
dev,2026-12-08_15-11-36.mp4@407.48,34,0.9805,0.0101,-0.0063,3,right,46.62,1177,-0.5356,0.2075,-0.5448,-17.57,-0.003846,0.2108
dev,2026-12-08_15-11-36.mp4@407.48,34,0.9805,0.0101,-0.0063,4,left,45.08,534.5,-0.7106,0.002266,-0.1946,21.48,0.2108,-0.2569
dev,2026-12-08_16-55-43.mp4@318.19,35,0.9805,0.0109,-0.0073,1,right,59.33,1986,-0,-0.08523,-4.6,7.644,-0.02299,-0.05828
dev,2026-12-08_16-55-43.mp4@318.19,35,0.9805,0.0109,-0.0073,2,bottom,32.33,1433,-0.184,0.08795,-3.374,-7.763,-0.05828,0.1315
dev,2026-12-11_19-56-46.mp4@26.87,38,0.8827,0.0073,-0.0048,1,bottom,4.413,1839,-0,-0.002847,-8.948,-0.8057,-0.007425,0.002149
dev,2026-12-11_19-56-46.mp4@73.60,38,0.6938,0.0109,-0.0073,1,bottom,4.916,1360,-0,-0.00267,-8.869,0.2625,-0.04648,0.02888
dev,2026-12-11_19-56-46.mp4@143.86,38,0.7362,0.0091,-0.0063,1,bottom,8.389,1614,-0,0.01162,-8.669,1.059,-0.007747,0.01693
dev,2026-12-11_19-56-46.mp4@165.78,38,0.8567,0.0107,-0.0067,1,bottom,18.62,1780,-0,0.004185,1.902,0.08069,0.04573,-0.0285
dev,2026-12-11_19-56-46.mp4@185.57,38,0.8274,0.0088,-0.0075,1,right,55.1,1608,-0,-0.0911,-3.66,5.589,0.02525,-0.1215
dev,2026-12-11_19-56-46.mp4@185.57,38,0.8274,0.0088,-0.0075,2,bottom,37.3,933.3,-0.2085,-0.1145,-4.105,-5.8,-0.1215,-0.02652
dev,2026-12-11_19-56-46.mp4@278.18,38,0.9805,0.6007,-0.0079,1,right,31.78,2110,-0.8273,0.4425,-2.957,1.296,-0.05995,0.4848
dev,2026-12-11_19-56-46.mp4@278.18,38,0.9805,0.6007,-0.0079,2,bottom,52.12,1561,-0.6201,-0.09869,-0.07076,1.892,0.4848,-0.52
dev,2026-12-11_19-56-46.mp4@278.18,38,0.9805,0.6007,-0.0079,3,left,38.64,1417,-0.78,0.2034,-2.262,-3.817,-0.52,0.5268
dev,2026-12-11_19-56-46.mp4@278.18,38,0.9805,0.6007,-0.0079,4,right,42.4,1107,-0.6769,0.005189,3.183,15.39,0.5268,-0.6391
dev,2026-12-11_19-56-46.mp4@304.04,38,0.9055,0.0109,-0.0073,1,bottom,9.415,2104,-0,-0.007833,-5.224,-1.223,-0.02361,0.008427
dev,2026-12-11_19-56-46.mp4@322.98,38,0.9805,0.0109,-0.0073,1,left,29.21,1979,-0,0.09012,3.954,-3.331,-0.06988,0.1747
dev,2026-12-11_19-56-46.mp4@340.66,38,0.9805,-0.5798,-0.0055,1,left,53.56,2086,0.7985,0.1289,-4.718,-6.762,-0.0009748,0.131
dev,2026-12-11_19-56-46.mp4@340.66,38,0.9805,-0.5798,-0.0055,2,bottom,34.97,1452,0.8181,-0.01332,-8.702,4.075,0.131,-0.1083
dev,2026-12-11_19-56-46.mp4@340.66,38,0.9805,-0.5798,-0.0055,3,right,49.54,1398,0.6491,0.3386,-2.844,-1.577,-0.1083,0.413
dev,2026-12-11_19-56-46.mp4@372.10,38,0.9805,0.6007,-0.0079,1,right,33.34,2142,-0.8273,0.32,-7.033,5.642,0.1279,0.2282
dev,2026-12-11_19-56-46.mp4@372.10,38,0.9805,0.6007,-0.0079,2,bottom,50.88,1921,-0.6352,-0.2824,2.35,-14.31,0.2282,-0.4997
dev,2026-12-11_19-56-46.mp4@372.10,38,0.9805,0.6007,-0.0079,3,left,39.33,1676,-0.7704,0.08216,-7.445,15.43,-0.4997,0.427
dev,2026-12-11_19-56-46.mp4@392.30,38,0.9805,0.0101,-0.0063,1,left,48.92,1776,-0,-0.03223,-4.615,-5.579,-0.06188,0.04269
dev,2026-12-11_19-56-46.mp4@392.30,38,0.9805,0.0101,-0.0063,2,bottom,44.85,1864,0.242,-0.04109,2.872,13.59,0.04269,-0.09345
dev,2026-12-11_19-56-46.mp4@392.30,38,0.9805,0.0101,-0.0063,3,right,49.81,1162,0.5365,-0.1931,-1.848,-22.13,-0.09345,-0.112
dev,2026-12-11_19-56-46.mp4@404.92,38,0.9837,0.0091,-0.0063,1,left,48.62,2126,-0,0.01885,-5.653,-6.297,0.01015,0.006541
dev,2026-12-11_19-56-46.mp4@404.92,38,0.9837,0.0091,-0.0063,2,bottom,45.16,1703,0.2435,-0.03538,-6.035,6.004,0.006541,-0.04378
dev,2026-12-11_19-56-46.mp4@404.92,38,0.9837,0.0091,-0.0063,3,right,49.42,1194,0.5367,-0.198,0.6515,-0.6613,-0.04378,-0.1585
dev,2026-12-11_19-56-46.mp4@404.92,38,0.9837,0.0091,-0.0063,4,left,47.55,531.2,0.7402,43.26,,,,
dev,2026-12-11_19-56-46.mp4@446.50,38,0.7622,0.0091,-0.0063,1,left,11.89,1713,-0,-0.1093,4.608,0.751,-0.004897,-0.106
fresh,0040@94.73,40,0.759,0.6007,-0.0079,1,left,3.762,1419,-0.808,-0.2285,-20.89,-2.173,-0.2667,0.04999
fresh,0040@247.86,40,0.9805,0.0109,-0.0073,1,bottom,5.233,2288,-0,-0.00234,-6.22,-0.6442,-0.03798,0.01937
fresh,0040@247.86,40,0.9805,0.0109,-0.0073,2,right,86.46,1747,0.05588,-70.58,,,,
fresh,0040@267.00,40,0.9805,0.6011,-0.0079,1,right,52.32,3018,-0.8085,-0.05692,0.3612,-1.285,-0.1231,0.04824
fresh,0040@267.00,40,0.9805,0.6011,-0.0079,2,bottom,35.9,1897,-0.8105,-0.02897,-2.056,3.326,0.04824,-0.04989
fresh,0040@373.17,40,0.9805,-0.5803,-0.0047,1,top,6.023,1840,0.805,0.05356,-6.072,-0.7386,-0.02214,0.07523
fresh,0040@398.37,40,0.9805,0.6007,-0.0079,1,right,69.13,2074,-0.808,0.1267,0.6491,-1.125,0.09341,0.03715
fresh,0040@398.37,40,0.9805,0.6007,-0.0079,2,bottom,20.9,1748,-0.9268,-0.005124,-0.4365,1.902,0.03715,-0.03785
fresh,0040@398.37,40,0.9805,0.6007,-0.0079,3,left,58.65,1316,-0.6128,-0.006608,-3.598,1.634,-0.03785,0.02312
fresh,0040@398.37,40,0.9805,0.6007,-0.0079,4,top,32.69,599.6,-0.8253,64.19,,,,
fresh,0040@464.95,40,0.9805,0.6007,-0.0079,1,right,59.7,2344,-0.808,-0.1419,-1.923,1.989,-0.1697,0.01096
fresh,0040@464.95,40,0.9805,0.6007,-0.0079,2,bottom,29.37,2056,-0.8667,-0.08648,3.574,-4.968,0.01096,-0.07422
fresh,0040@464.95,40,0.9805,0.6007,-0.0079,3,left,52.72,1602,-0.6268,-0.02713,-2.51,11.85,-0.07422,0.04305
fresh,0040@464.95,40,0.9805,0.6007,-0.0079,4,top,37.93,1006,-0.7773,34.55,,,,
fresh,0041@727.80,41,0.9805,0.0091,-0.0063,1,bottom,10.68,2473,-0,0.03435,0.2475,-0.3314,0.007317,0.02932
fresh,0041@1738.54,41,0.8469,-0.5788,-0.0047,1,right,73.68,1660,0.8029,-62.92,,,,
fresh,0041@2141.94,41,0.9805,0.0109,-0.0073,1,left,32.53,2405,-0,-0.0243,3.475,-3.314,-0.07772,0.0994
fresh,0042@131.40,42,0.6971,0.6027,-0.0078,1,left,56.28,1307,-0.8107,0.02395,-2.686,2.739,-0.03785,0.02619
fresh,0042@131.40,42,0.6971,0.6027,-0.0078,2,top,32.55,792.3,-0.8419,-0.03107,1.653,-5.231,0.02619,-0.05295
fresh,0042@131.40,42,0.6971,0.6027,-0.0078,3,right,50.92,348.8,-0.6482,-0.1329,0.4211,6.711,-0.05295,-0.08798
fresh,0042@156.75,42,0.9805,0.6007,-0.0079,1,left,56.27,2046,-0.808,-0.01825,-6.351,8.163,-0.04977,0.0245
fresh,0042@188.27,42,0.6971,0.6007,-0.0079,1,right,55.01,1307,-0.808,0.03259,1.702,2.866,0.02003,0.00754
fresh,0042@188.27,42,0.6971,0.6007,-0.0079,2,top,37.46,658.4,-0.7048,-0.003508,3.405,-1.206,0.00754,-0.01478
fresh,0042@210.62,42,0.9805,0.6028,-0.0083,1,right,55,2010,-0.8108,0.04513,-7.165,-8.889,0.04983,-0.01386
fresh,0042@210.62,42,0.9805,0.6028,-0.0083,2,top,37.46,1337,-0.708,0.01133,-1.437,12.71,-0.01386,0.02917
fresh,0042@210.62,42,0.9805,0.6028,-0.0083,3,left,58.87,812.5,-0.5236,-0.00535,-2.294,-22.82,0.02917,-0.03961
fresh,0042@294.52,42,0.7394,0.3855,-0.0377,1,right,54.5,1405,-0.5141,0.0301,-2.247,-2.31,0.0285,-0.00324
fresh,0042@294.52,42,0.7394,0.3855,-0.0377,2,top,38.07,801.8,-0.3731,0.01765,-0.9075,3.308,-0.00324,0.02325
fresh,0042@319.83,42,0.9805,0.3399,-0.0802,1,right,54.51,1989,-0.4518,0.01406,-1.48,-1.689,0.01093,0.001378
fresh,0042@319.83,42,0.9805,0.3399,-0.0802,2,top,38.08,1423,-0.3032,0.004983,-0.1987,2.663,0.001378,0.004342
fresh,0042@319.83,42,0.9805,0.3399,-0.0802,3,left,58.12,828.8,-0.06479,0.01241,-0.5857,-4.94,0.004342,0.007673
fresh,0042@349.09,42,0.7687,0.386,-0.0745,1,left,55.75,1492,-0.5148,-0.07326,-3.535,3.899,-0.04628,-0.02858
fresh,0042@349.09,42,0.7687,0.386,-0.0745,2,top,36.54,835.2,-0.7735,-0.1712,0.7472,-7.301,-0.02858,-0.1547
fresh,0042@349.09,42,0.7687,0.386,-0.0745,3,right,48.9,452.4,-0.666,-0.06703,-0.7233,7.953,-0.1547,0.06881
fresh,0042@372.65,42,0.9805,0.3054,-0.0482,1,left,56.17,2015,-0.4047,0.007498,-8.485,11.4,-0.03436,0.08086
fresh,0042@372.65,42,0.9805,0.3054,-0.0482,2,top,36.13,1325,-0.6475,-0.2273,-1.255,-14.99,0.08086,-0.2937
fresh,0042@372.65,42,0.9805,0.3054,-0.0482,3,right,51.17,1042,-0.6275,-0.03057,0.6447,12.3,-0.2937,0.03557
fresh,0042@393.26,42,0.9805,0.4811,-0.1213,1,left,56.16,2029,-0.6446,-0.08691,-2.716,2.868,-0.03916,-0.1535
fresh,0042@393.26,42,0.9805,0.4811,-0.1213,2,top,34.53,1460,-0.8107,-0.02534,-1.03,-5.575,-0.1535,0.1341
fresh,0042@393.26,42,0.9805,0.4811,-0.1213,3,right,49.96,1133,-0.6576,0.02695,-1.615,9.504,0.1341,-0.1255
fresh,0042@446.75,42,0.9805,-0.3531,-0.0004,1,right,51.87,1964,0.4947,0.2449,-5.891,-6.121,0.05239,0.2029
fresh,0042@446.75,42,0.9805,-0.3531,-0.0004,2,top,40.37,1432,0.7391,0.01341,-4.919,9.411,0.2029,-0.2676
fresh,0042@446.75,42,0.9805,-0.3531,-0.0004,3,left,46.64,1107,0.692,-0.04904,0.3251,-7.468,-0.2676,0.04715
fresh,0042@446.75,42,0.9805,-0.3531,-0.0004,4,right,47.66,436.9,0.7375,-0.03086,,,,
fresh,0042@474.75,42,0.7915,-0.3654,-0.0805,1,left,49.99,1601,0.5115,-0.02667,-1.568,0.8952,-0.03657,0.04753
fresh,0042@474.75,42,0.7915,-0.3654,-0.0805,2,top,43.5,956.4,0.3511,-0.04204,2.271,-3.95,0.04753,-0.09948
fresh,0042@474.75,42,0.7915,-0.3654,-0.0805,3,right,51.41,528.3,0.1414,-0.07191,0.9089,4.95,-0.09948,0.04965
fresh,0042@656.39,42,0.9805,0.4077,-0.1079,1,right,56.18,2010,-0.5444,-0.1573,-0.4536,-0.2424,-0.02971,-0.0309
fresh,0042@656.39,42,0.9805,0.4077,-0.1079,2,bottom,35.75,1441,-0.7904,-0.07087,-0.458,-0.29,-0.0309,0.07026
fresh,0042@656.39,42,0.9805,0.4077,-0.1079,3,left,49.33,1108,-0.6633,-0.01494,-1.805,2.932,0.07026,-0.02101
fresh,0042@682.25,42,0.9805,0.3804,-0.0855,1,left,56.39,2020,-0.5071,0.02408,-4.255,-5.362,0.04432,-0.09225
fresh,0042@682.25,42,0.9805,0.3804,-0.0855,2,bottom,35.83,1412,-0.3732,0.01962,-0.1952,7.012,-0.09225,0.1327
fresh,0042@682.25,42,0.9805,0.3804,-0.0855,3,right,60.86,842.9,-0.1361,5.473,,,,
fresh,0042@713.11,42,0.9805,0.4111,-0.035,1,left,58.38,2026,-0.549,-0.01446,-3.649,-5.974,0.008168,-0.08036
fresh,0042@743.72,42,0.9805,-0.4757,-0.0133,1,right,50.71,2051,0.6621,-0.02143,1.976,-2.764,-0.01371,0.06249
fresh,0042@743.72,42,0.9805,-0.4757,-0.0133,2,bottom,42.64,1461,0.5244,-0.04816,2.049,3.44,0.06249,-0.2335
fresh,0042@743.72,42,0.9805,-0.4757,-0.0133,3,left,52.47,956.1,0.3352,-0.05556,-0.02215,-5.293,-0.2335,0.2261
fresh,0042@773.19,42,0.9805,-0.4054,-0.0599,1,left,46.53,2008,0.5661,0.1948,-2.954,-1.808,0.06727,0.08009
fresh,0042@831.32,42,0.8436,0.0112,-0.0075,1,top,17.9,1588,-0,-0.009357,2.219,-0.5425,0.003264,0.09141
fresh,0042@831.32,42,0.8436,0.0112,-0.0075,2,right,77.67,982,-0.1928,-0.002371,0.5851,7.373,0.09141,-0.1885
fresh,0042@831.32,42,0.8436,0.0112,-0.0075,3,bottom,12.19,333.3,-0.2713,0.0172,,,,
fresh,0042@849.77,42,0.9805,0.0091,-0.0063,1,top,19.78,1964,-0,-0.01929,4.339,-1.893,-0.02445,0.1015
fresh,0042@849.77,42,0.9805,0.0091,-0.0063,2,right,76.31,1466,-0.2136,-0.01007,-0.9791,20.66,0.1015,-0.2073
fresh,0042@849.77,42,0.9805,0.0091,-0.0063,3,bottom,13.59,834.2,-0.3021,-0.02058,-4.194,-7.678,-0.2073,0.1372
fresh,0042@881.24,42,0.9805,0.0091,-0.0063,1,top,21,2007,-0,0.01703,5.279,1.746,-0.0142,-0.06809
fresh,0042@923.31,42,0.9805,0.0112,-0.0075,1,top,20.18,2031,-0,-0.03921,-7.404,-3.212,-0.02834,-0.03778
fresh,0042@923.31,42,0.9805,0.0112,-0.0075,2,left,76.09,1347,0.218,-0.04222,,,,
fresh,0042@923.31,42,0.9805,0.0112,-0.0075,3,bottom,13.88,743,0.3082,0.03857,,,,
fresh,0042@976.15,42,0.9805,0.6011,-0.0079,1,bottom,19.25,2124,-0.8085,-0.001794,-12.79,-5.149,-0.03536,0.039
fresh,0042@976.15,42,0.9805,0.6011,-0.0079,2,right,80.73,1356,-0.5666,-0.02123,-0.4599,45.3,0.039,-0.01177
fresh,0042@976.15,42,0.9805,0.6011,-0.0079,3,top,9.085,723.3,-0.5335,-0.02964,1.957,-6.559,-0.01177,0.01767
fresh,0042@1007.27,42,0.9805,-0.5821,-0.0061,1,bottom,18.67,1961,0.8074,0.001697,-8.668,3.213,0.01412,-0.01456
```

