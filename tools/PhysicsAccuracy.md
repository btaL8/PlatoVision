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
