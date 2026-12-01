# Re-validating the recorded calibration data after the cushion-contact fix

The cushion-contact fix in `MotionTracker` removed a bias that, on simulated 60 fps tracks,
moved the measured outgoing angle by 3.8° on average. This note checks whether the recorded
live sessions in `live-calibration-data/sessions` carry that bias. No calibration number in
`ReboundCalibration.cpp` was changed.

## Method

`tools/tests/remeasure_contacts.cpp` (CMake target `remeasure_contacts`) reads every shot file,
rebuilds the table model from the stored table rectangle and pockets, and replays the stored cue
samples through `MotionTracker::observeCue` with the same acceptance rules as
`LivePhysicsCalibrator::observe`. For each contact found at the same wall and time (within 50 ms)
as the stored contact, it reports the change in incoming and outgoing angle and the isolated
rebound error of the built-in `ReboundCalibration` response (including side spin) against the
stored and the re-measured directions.

```powershell
.\build\Release\remeasure_contacts.exe .\live-calibration-data\sessions contacts.csv
```

As a control, the same replay was run with the tracker from `feat/spin-calibration` (before the
fix). Where the old tracker re-finds a stored contact, it reproduces the stored angles to within
0.01° in every session except `1796003619576392`. So the replay is faithful, and the differences
below come from the fix.

## Coverage

| | Count |
|---|---|
| Shot files read | 251 (89 had fewer than 6 samples or no table) |
| Stored contacts | 261 |
| Re-measured with the fixed tracker | 53 |
| Re-measured with the old tracker (control) | 79 |

Most contacts cannot be re-measured. When a shot ends, the recorder deletes every sample after
the last contact, so the final contact of each shot has no outgoing samples left. Only contacts
followed by another contact, or by samples up to rest, can be checked. The fixed tracker also
rejects 26 contacts the old tracker accepts. These contacts have too few samples on one side of the
rail inside the stricter timing window.

## Result

For the 53 contacts both trackers measure:

| | Mean | Mean absolute | Largest |
|---|---|---|---|
| Change in incoming angle | +0.01° | | 0.15° |
| Change in outgoing angle | +0.01° | 0.23° | 3.36° |
| Change in outgoing/incoming speed ratio | −0.8% | | |
| Isolated rebound error, stored → re-measured (absolute) | 3.80° → 3.83° | | |

By session (mean absolute outgoing-angle change, largest):

| Session | Contacts | Mean | Largest | Calibration use |
|---|---|---|---|---|
| 1795991526836984 | 1 | 0.00° | 0.00° | contact planes (first two sessions) |
| 1796003619576392 | 7 | 1.14° | 3.36° | contact planes (first two sessions) |
| 1796007983847125 | 9 | 0.03° | 0.09° | |
| 1796047050437257 | 5 | 0.02° | 0.04° | |
| 1796048336339701 | 7 | 0.03° | 0.08° | |
| 1796113462902239 | 9 | 0.07° | 0.19° | first side-cushion spin gain (0.466) |
| 1796129712323185 | 12 | 0.17° | 0.77° | |
| 1796134419408790 | 3 | 0.36° | 0.97° | |

## Conclusions

- The recorded 60 fps sessions show almost none of the simulated bias. In every session except
  one, the outgoing angle moves by less than 0.4° on average. The built-in response fits the
  re-measured directions as well as the stored ones.
- Session `1796113462902239`, the source of the first side-cushion spin gain, changes by at most
  0.19° on the 9 contacts that can be checked. Nothing here suggests that gain needs refitting.
- Session `1796003619576392` is the exception, with shifts up to 3.4° (shots 35 and 49). The old
  tracker does not reproduce the stored values exactly in this session either, so this data
  cannot separate the fix from differences in capture. It contributes to the contact-plane medians in
  `ReboundCalibration::contactBounds`. Those medians use impact positions, which the fix barely
  moves (incoming angles change by at most 0.15°).
- About 80% of stored contacts, including the final contact of every shot, cannot be checked
  this way, because the recorder does not keep the outgoing samples.
- From this change on, the recorder also writes up to 0.25 s of samples after the last accepted
  contact as `tail_point` rows. The fitting worker ignores them, and `remeasure_contacts` reads
  them, so contacts in new sessions can be fully checked.
