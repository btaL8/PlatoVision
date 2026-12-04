# Rebound accuracy on the recorded live sessions

This note measures how well the built-in rebound response (`ReboundCalibration`, including side
spin) predicts the outgoing direction of every recorded cushion contact. No calibration value was
changed.

```powershell
.\build\Release\rebound_error_map.exe .\live-calibration-data\sessions > contacts.csv
python -I .\tools\tests\rebound_error_report.py contacts.csv
```

`rebound_error_map` reflects each measured incoming direction and applies the same response as
`PhysicsEngine`. The error is the predicted minus the measured outgoing angle from the cushion
normal. A positive error means the prediction leaves the rail too wide.

## Result (299 contacts in 225 shots)

| Contacts | n | Mean error | Median | 90th percentile |
|---|---|---|---|---|
| Known tip, all | 207 | 0.84° | 0.20° | 2.57° |
| Legacy centred-tip sessions | 135 | 0.60° | 0.14° | 1.90° |
| Dial-read side spin, with the spin response | 42 | 1.74° | 1.07° | 3.57° |
| Dial-read side spin, without the spin response | 42 | 7.45° | 7.51° | 14.01° |
| Unknown tip (spin label 0), not judged | 92 | 3.82° | 1.09° | 11.47° |

- The centred-tip response has almost no bias (−0.16°) on the end rails and first side-rail
  contacts.
- The side-spin response explains the measured spin effect. The median ratio of the needed to the
  modelled change is 1.00 (interquartile range 0.63–1.10) on the 42 dial-read contacts.
- The weakest known-tip groups are later contacts after a spin shot: the third contact at the left
  rail after the bottom rail (bias +3.5°, 4 contacts) and at the right rail after the bottom rail
  (mean error 2.8°, 6 contacts). These groups are too small to refit.
- Charge correlates with the remaining error (r = +0.43), but only 27 contacts have a readable
  charge.

## Unknown tips

A spin row with label 0 means the tip was neither read from the dial nor labelled. These shots are
already excluded from the centred-tip fit. They are 31% of all contacts and 38–64% of the shots in
the sessions that record spin. Their large wide-of-prediction errors (for example 5° in and 18° out)
show unrecorded side spin.

When the dial is on screen, the reader reads it on every frame of the 60 FPS reference video. The
recorder accepts a reading only if it was confirmed no more than 0.40 s before the cue moves. A shot
saved without a reading also stores `spin_age`. This is the time from the last confirmed dial
reading to the first moving frame, or −1 if the dial was not read on this layout.

The window was 0.20 s at first. The first 20 shots with a stored stale reading had ages of
0.27–0.35 s: the stroke hides the dial for about 0.3 s before the ball moves. On the 12 of them with
real side spin, the first rebound was off by 15.8° (median) without the reading and 2.5° with it,
better on 10 of 12. The window is now 0.40 s (`dialFreshSeconds`), and the tools and the fitter use a
stored stale reading within it.

## Guarding the reference shots

The `reference_shot_predictions` CTest replays the five shots in `tools/tests/video_spin_replays.csv`
and compares every field with `video_spin_replays.expected.csv`. A change of 0.05° fails the test.
After a reviewed calibration change, update the reference with:

```powershell
python -I .\tools\tests\check_replay_guard.py .\build\Release\PlatoVision.exe .\tools\tests\video_spin_replays.csv .\tools\tests\video_spin_replays.expected.csv --update
```

## Side-spin refit (December 2026)

The tables above compare unsigned angles from the normal. That hides a prediction that leaves the
rail on the wrong side of the normal: a ball measured at 4.8° that the model sent to −5.8° counts
as a 1° error instead of 10.6°. The refit therefore scores the angle between the predicted and the
measured outgoing directions (`signed_error_spin_deg`).

`tools/tests/fit_side_spin.py` reproduces `applySideSpin` exactly on the built-in spin-free
prediction and fits candidate models to the dial-read contacts. Every candidate is scored on each
session after fitting it on the others.

| Model | In-sample | Held-out | Change on each held-out session |
|---|---|---|---|
| Previous (gain 0.42, 0.466 on the first side contact, retention 0.83) | 2.45° | 2.45° | — |
| One retention factor refitted | 2.42° | 2.57° | worse on one session |
| Gains per contact order | 2.29° | 2.40° | mixed |
| **Check-spin scale at the first contact, gains per later contact** | **1.59°** | **1.72°** | **better or equal on all six** |

Spin that narrows the rebound (check) opposes the ball's motion along the rail and keeps about a
third of the running effect at the first contact (scale 0.335). Running spin was already accurate
(needed over modelled gain 1.00). The second and third contacts now use gains 0.389 and 0.239 in
place of 0.42 × 0.83ⁿ, which overstated the third contact by about half. The check scale blends in
over the first 5° from perpendicular, where nothing moves along the rail to oppose the spin.

| Known-tip contacts (direction error) | Before | After |
|---|---|---|
| Dial-read side spin (91) | 2.45° mean, 1.77° median | **1.59° mean, 1.30° median** |
| Centred tip (168) | 0.61° | 0.61° (unchanged) |
| All (259) | 1.26° mean, 0.46° median | **0.95° mean, 0.30° median** |

On the five reference shots the mean isolated rebound error went from 1.22° to 1.18°, and the
end of the third leg moved closer to the recorded path (95.6 → 81.2 px and 3.2 → 1.5 px). The
spin-free rebound response did not change; no centred-tip group has a bias above 0.5°.

Large-angle check-spin shots remain sparse (three contacts above 40°). New sessions with check spin
at steep angles, away from the middle pockets, would tighten the first-contact check scale.

## Spin dial behind the cue

When the player aims away from the dial side, the cue shaft crosses the spin dial and the dial was
not read, so the shot lost its spin. `readSpinIndicator` now falls back to a second reading when the
whole-dial reading fails: it masks the pale shaft and its outline, fits the dial to its visible rim,
and fits the red ring to its visible pixels. The result is marked `partial`. Partial readings can
confirm a setting but cannot cancel one read on a clear dial. Readings that succeeded before are
unchanged.

On the 21,772 frames of the December 2 game recording (`dial_readings`), no previously read frame
changed and 45 more frames were read. The 36 frames before shot 8, where the shaft covered the dial,
read x = −0.580 (the usual left setting is −0.58 on a clear dial). Single frames next to a clear
reading agree with it within 0.03 ball radii. On synthetic dials crossed by a shaft the side offset
is within 0.005, and a fully covered marker gives no reading.

## Whole-path accuracy and later contacts (December 2026)

`tools/tests/path_error_report.py` replays every saved shot with a known tip from its launch and
reports the distance between predicted and observed contact points, in ball radii. Typical errors
were 0.32 at the first contact, 0.53 at the second and 0.78 at the third, with the 10% worst at
the third contact above 3 radii. Aim detection is not the cause (median 0.07°). Almost all of the
largest third-contact errors were side-spin shots whose second rebound was off by 4–6°.

`fit_side_spin.py` found two further patterns, both kept only because they improved every
held-out session or matched it within 0.01°:

- A second contact on the top rail keeps little of the spin effect (gain 0.091, seven contacts),
  while other second contacts keep 0.392.
- By the third contact running spin keeps less of its effect (0.138, 19 contacts) than check spin
  (0.275, five contacts).

Held-out direction error on dial-read spin contacts went from 1.64° to 1.36°. A gain falling with
the rebound angle fitted better in-sample but worse on held-out sessions, so it was not used.

| Third contact point, ball radii | Before | After |
|---|---|---|
| As the player sees it (detected aim), median | 0.78 | 0.62 |
| Mean | 1.34 | 1.16 |

First and second contact points are unchanged; they do not depend on these gains.

`fit_cushion_lines.py` tested shifting each modelled cushion line by the mean offset of observed
contacts. The offsets are consistent in sign (top −0.22, bottom −0.15, left −0.11 and right +0.08
ball radii), but on held-out sessions they improved five sessions and worsened five, so the lines
were not changed.

The engine now reflects at four cushions (it previously stopped after three) and the live preview
draws the leg after the fourth rebound. The recorder saves up to four contacts per shot so that the
fourth rebound can be measured; the fitting worker and the replay format still use the first three.

## A physical cushion law and the data it needs (December 2026)

`tools/tests/fit_cushion_physics.py` fits a planar cushion law with seven numbers shared by every
rail and contact order: restitution falling with approach speed, rail friction that removes at
most a fixed fraction of the contact slip (tangential speed plus spin) or a multiple of the normal
impulse, and side spin that decays on the cloth and changes at each rail. A 3D rigid-ball model
with contact height and swerve after the rail fitted worse and could not match the measured
directions and speeds together.

Scored on each session after fitting on the others (the built-in response was fitted on all of
them, so it is scored in-sample), on 331 contacts with a known tip:

| Direction error | Built-in | Planar law, held out |
|---|---|---|
| Mean | 0.95° | 0.93° |
| Median | 0.33° | 0.42° |
| 90th percentile | 2.64° | 2.69° |

The law is better on 6 sessions and worse on 8. It generalizes as well as the per-rail
response, but does not improve on it, so the engine is unchanged. The two models share their large
errors (correlation 0.61), and errors are three times larger with side spin (1.4° against 0.45°
centred).

The recorded shots explain why no refit gets past this: every known tip is at mid height (no
follow or draw), side spin is either 0 or a full 0.6 of the dial, and all but one shot with a
charge reading is above 80%. Deceleration on the first leg is 1.2 table heights/s² on fast shots
(still sliding) and 0.3 on slower ones (rolling), which is why a single drag value differed by 70%
between sessions. `tools/tests/data_coverage.py` lists the tip and charge cells that the recorded
shots cover; a model can be validated only in a covered cell.

## Side spin at later contacts fades with the rebound angle (December 3, 2026)

A tracked third rebound with running side spin at 24-34° from the normal left about 2.2° wider
than drawn: 6 of 7 such rebounds, in all three recordings that have one. The constant third-contact gain (0.138) was right
only near 45°. The live sessions, recorded separately from the videos, show the same curve, and so
do second contacts on the top rail (gain 0.091 before):

| Spin-free outgoing angle | ≤ 34° | 38-43° | 45-48° | ≥ 50° |
|---|---|---|---|---|
| Gain needed (slope per dial radius), most rows | 0.21-0.26 | 0.13-0.19 | 0.03-0.10 | ≤ 0 |

A few rows in each band are far off in either direction (for example 0.12 at 34° and 0.39-0.54 at
43-46°), which is why the fit minimizes the absolute error.

`tools/tests/later_contact_spin.py --top-second` fits one law to both sources: running spin
adds 0.240 up to 37°, falls to none at 50.5° and turns the other way beyond, at most half. Check
spin adds 0.315 at the third contact and 0.245 from the fourth on. Each live session and each
video recording is held out in turn; the fitted values change by at most 0.005 between folds.

| 81 rebounds, held out | Before | After |
|---|---|---|
| All, mean / median | 1.33° / 0.63° | 0.89° / 0.22° |
| Third contact, running (44) | 1.28° | 0.84° |
| Second contact on the top rail, running (13) | 1.35° | 0.55° |
| Third contact, check (9) | 1.05° | 0.62° |
| Fourth and later, check (12) | 1.06° | 0.88° |

The rows are better in each arriving-speed band (below 0.8, 0.8-1.1 and above 1.1 table heights/s).
On the engine's whole cue path (`fit_ball_physics --engine-report`), the median error after the
third rail goes from 0.61 to 0.49 ball radii at 50-80% power (90th percentile 1.84 to 0.82) and
from 1.60 to 1.31 above 80%; after the fourth rail from 1.38 to 1.00. Other rebounds are unchanged.
The two third contacts in the practice-video reference shots, both at 42-48°, where the old and new
gains are close, moved 0.15° and 0.25° the wrong way (`video_spin_replays.expected.csv`). Running
spin from the fourth contact on and check spin at a second top-rail contact have no measured case
and keep their gains.

`fit_ball_physics --engine-report` also prints a same-leg error, the distance to the drawn leg
with the same number of rails passed. The older figure takes the nearest point of the whole drawn
path, so a later leg that happens to cross the measured one can hide a miss.

## First rebounds near a perpendicular hit (December 3, 2026)

A first rebound with side spin whose spin-free outgoing angle is under about 7° was drawn wider
than the ball went, by 2.0-3.0° on average. All 15 such rebounds under 5° in four live sessions
were too wide. Near a
perpendicular hit the spin alone sets the outgoing angle, so these rebounds show the gain
directly. The gain each rebound needed rises smoothly with the spin-free angle, and the live and
tracked rows agree where both exist (7.7-10°):

| Spin-free outgoing angle | 0-2° | 2-4° | 4-6° | 7-8° | 8-10° | 13-16° |
|---|---|---|---|---|---|---|
| Running gain needed (slope per dial radius) | 0.35-0.36 | 0.38-0.44 | 0.41-0.46 | 0.48-0.51 | 0.46-0.61, most 0.48-0.55 | 0.52-0.58, one 0.74 |

Check spin needed 0.31-0.35 at 1-2° and 0.11-0.17 at 9-12°. The old law started both from the
base gain (0.42, or 0.466 on the side rails) and reached the full gains (running x1.14, check
x0.335) within 5°.

`tools/tests/first_contact_spin.py` keeps the full gains and fits where they start and how far
the blend runs: 0.365 at a perpendicular rebound, reaching the full gains at 9°, linear in the
outgoing slope. Each live session and each video recording is held out in turn; the fitted values
stay within 0.350-0.365 and 8.5-9°.

| 138 first rebounds with side spin, held out | Before | After |
|---|---|---|
| Spin-free angle 0-5° (24) | 1.91° | 0.60° (better on 22) |
| 5-10° (30) | 0.95° | 0.65° (better on 12, worse on 7) |
| Beyond 10° (84) | unchanged | unchanged |
| Charge 50-80% (35) / 80% and above (83) | 1.41° / 0.87° | 0.87° / 0.68° |
| Live (98) / tracked (40) | 1.27° / 0.70° | 0.91° / 0.56° |
| All, mean / median | 1.11° / 0.83° | 0.81° / 0.45° |

Every arriving-speed band improves. The video tracks have few near-perpendicular first rebounds,
because `track_export` often starts such a shot after the ball has already left the rail. Two
of them were checked against the video of the 20-45-44 recording. Shot 428.70 left at 13.6° in the
strobe picture (13.4° live, 15.7° drawn before, 14.0° now), and shot 473.07 at 16.0° in the
tracked positions (17.2° live, 19.0° before, 16.4° now). The reference replays are unchanged. No
first rebound below 50% charge is in the data yet.

## First rebounds beyond 28.7° slide along the rail (December 4, 2026)

A center-spin cue ball off the bottom rail at 30-32° from the normal was drawn 3-9° too wide
(session 1796331230322427, recording 2026-12-03 23-34-30). The end-rail law kept 0.68 of the
tangential slope only up to 29.24° and turned into a plain mirror by 31.24°. The ball kept 0.69-0.72
at every charge from 52% to 98%, as the side rails do at the same angle. On all four rails the share
of the slope a first rebound keeps follows one curve: 0.68 up to 28.66°, then
1.055 - 0.205 / tan(angle), as a ball that slides along the cushion loses a fixed share of its
normal speed from its tangential speed (0.74 at 33°, 0.79 at 38°, 0.86 at 46°, 0.91 at 55°).
`tools/tests/first_rebound_slope.py` fits it on 249 center-spin first rebounds (215 live in 16
sessions, 34 tracked in six recordings); every held-out session or recording gives the same
A = 1.055 and B = 0.205. The end rails now use this law at every angle. The side rails keep their
own curves below 26.66° and blend into it by 28.66°.

| Center spin, held out, incoming angle | Before | After |
|---|---|---|
| 28-33° (17) | 2.88° | 0.27° (all better) |
| 33-40° (6) | 1.50° | 0.05° |
| 40-50° (2) / 50° and wider (12) | 0.50° / 0.53° | 0.09° / 0.40° |
| Bottom rail, all angles (99) | 0.68° | 0.36° (better on 5, worse on none) |

The narrower side-rail rebounds showed that running side spin had been fitted on top of the old,
too wide curves: with them it matched, and on the new law running spin at 30-40° was drawn 0.6-1.4°
too narrow. Refitted together (`tools/tests/first_contact_spin.py --fit-taper`), running spin turns a
first rebound 1.14 times the base up to a spin-free outgoing angle of 20°, 1.24 times at 22.5°, and
0.016 of the base less per degree after that. This replaces the fade from 1.14 to 1.0 between 20° and
30°. The peak sits where the cushion starts to slide (28.66° in is 20.4° out). The values are the
same in 16 of 17 held-out folds. Against the old fade on the new law, running first rebounds go from
0.92° to 0.69° (130), and from 1.00° to 0.42° beyond 20° (51, better on 46).

The whole engine, old against new, on the same rows (`rebound_error_map` and
`fit_ball_physics --engine-report`):

| First contacts | Before | After |
|---|---|---|
| Live, center spin read from the dial (104) | 0.76° | 0.35° (better on 14, worse on none) |
| Live, older center-spin sessions (111) | 0.46° | 0.37° (better on 11, worse on 1) |
| Live, side spin from the dial (112) | 0.88° | 0.74° (better on 21, worse on 9) |
| Live, spin unknown (67) | 4.11° | 4.13° (8 and 8; these hide spin) |
| Tracked, six recordings (74) | 0.75° | 0.65° |
| Spun first rebounds, taper held out (152) | 0.80° | 0.67° |

Second and later contacts do not change. Of the tracked rows the new law never saw, the 23-34-30
recording gives two center-spin bottom-rail rebounds at 30.9° and 32.0°: 6.97° and 7.31° before,
0.44° and 0.26° now. Three of its running-spin rows on the right rail at 29-35° got worse by
0.11-0.17°. In the reference replays the first contacts average 0.50° both ways. The
three-rail shot ends 52 px from the ball instead of 80. The second leg of the right-rail shot is
0.96° off instead of 0.81°.

Not measured: an end-rail first rebound beyond 32.1°, and running spin on an end rail beyond
20° out. Both follow the side rails here. The two slowest bottom-rail shots (0.51 heights per
second) kept a little less of the slope (0.69) than the law (0.73) and are still 1.0-1.3° wide.
The video of those two shots shows both rebounds at 24.4°, which the law draws (24.4° and 24.5°). The live
samples right after the rail sat 6-7 px toward it. They came from a detection that took in the
ball's shadow. Re-measured with those samples corrected, the two rebounds are 24.4° and 24.5°
(see "Detections that took in the shadow" in [LivePhysicsCalibration.md](LivePhysicsCalibration.md)).
