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
recorder accepts a reading only if it was confirmed no more than 0.20 s before the cue moves. From
this change on, a shot saved without a reading also stores `spin_age`. This is the time from the
last confirmed dial reading to the first moving frame, or −1 if the dial was not read on this
layout. After the next session, `rebound_error_report.py` reports these ages, which show whether the
readings expire before launch or the dial is not visible.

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
