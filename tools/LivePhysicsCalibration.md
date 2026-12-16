# PlatoVision live training calibration

Build `Release x64` in Visual Studio. Use this mode in practice to collect centered-tip and spin shots. Video measures the cue ball's motion. The collector can read the spin indicator from the phone capture or accept a manual label.

## Start a training session

In the repository's PowerShell terminal, install the worker dependencies once.

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r .\tools\live-calibration-requirements.txt
```

Start the timestamped H.264 stream in the scrcpy directory as usual. Keep that PowerShell window open.

```powershell
.\adb.exe forward tcp:27184 localabstract:scrcpy
.\adb.exe shell "CLASSPATH=/data/local/tmp/scrcpy-server-manual.jar app_process / com.genymobile.scrcpy.Server 5.0.1 tunnel_forward=true audio=false control=false cleanup=false raw_stream=false send_device_meta=false send_dummy_byte=false send_stream_meta=false send_frame_meta=true video_codec=h264 video_bit_rate=50000000 max_fps=120"
```

Launch PlatoVision from the repository root in a second terminal.

```powershell
.\tools\Start-LivePhysicsCalibration.ps1 -Python .\.venv\Scripts\python.exe
```

Add `-Record` to also save the phone video to `recordings\<date>_<time>.mp4`. The video is copied
as received, so recording adds almost no load. When PlatoVision closes, the recording is analyzed
again frame by frame and its shots replace this session's live shots, so shots that the live
analysis dropped are kept (see `tools\Import-Recording.ps1`).

Close PlatoVision with Esc or its window rather than Ctrl+C, so the recording is completed. If
PlatoVision ends before that, the launcher imports the partial `.part.mp4` up to its last complete
fragment.

The helps (lines, values, charge advice) show on your own turn only, once the «دورك» badge stood for
0.15 s, and go with the first frame without it. Press **T** for every turn, or start with
`-AllTurns`. Nothing else depends on it: frames, shots and recordings of the other turns are kept
as before.

A struck ball's line drawn faint, with `Line holds` in amber, marks a sensitive stroke: readings off
by no more than they usually are can send that ball more than 8 degrees another way. It is a warning: of 26 strokes drawn far off it
marks 14, and of 218 drawn right it marks 22. Change the
charge or the aim a little until the line is full.

At start the console prints which tip positions and charges the recorded rebounds already cover,
and each saved shot reports the condition it adds to and the next one needed. The order and how to
take the shots are in [RecordingPlan.md](RecordingPlan.md).

The launcher opens the timestamped mode and runs the Python worker in a separate, lower-priority process. It checks for new shots every two minutes and runs one final check when PlatoVision closes. Each restart creates a new session. Use similar table layouts across sessions and vary the approach angle. The validation split keeps every shot from a session in a single partition.

## Capture and check the frame rate

Use the timestamped scrcpy command above. It asks for up to 120 FPS at 50 Mbit/s; the phone's encoder
may deliver less, and the console's `Capture PTS FPS` shows what arrives. Set the game to its highest
frame rate and the phone's display to its highest refresh rate where those settings are available. If you also record the preview in OBS, select 60 under Settings → Video → Common FPS Values.

The live window follows the newest decoded picture in both preview and training. Training records every accepted capture timestamp. When analysis finishes, it takes the latest picture, so an expensive detection cannot hold up the phone stream. The Analysis window shows each prediction on the exact picture used to compute it. While the cue is moving, timed analysis checks its white core near the last measured position and regularly reacquires all balls at full resolution.

Compare **Capture PTS FPS**, **Analysis FPS** and **Display FPS** in the console during play. The first measures the incoming cadence, the second counts completed analyses, and the third counts live-window updates. **Changed image FPS** counts decoded pictures whose pixels changed anywhere on the screen. Each 60 FPS analysis has a 16.67 ms budget. The phone controls how frequently it sends new frames, especially on a stationary screen. If analysis falls behind, **Skipped by analysis** counts pictures passed over while the live window keeps updating. After a second without a new decoded source frame, the console reports how long it has been waiting.

Each training session writes `timing/frames.csv`. Each row contains the source timestamp in microseconds, exact repeated-image flag and an `analyzed` flag. Analyzed rows include host queue and analysis time, the cue center when detected, and the lateral spin used on each drawn prediction (negative for left, positive for right). The capture thread also checks the power bar on incoming pictures using the last verified table layout. A skipped picture can carry a raw `shot_power` value from 0 to 1. An empty field means the bar could not be read. These rows include stationary captures. The shot CSVs continue to store movement samples for fitting. After the session closes, `frame_sessions` in `report.json` reports the frame rate and largest timestamp gap separately for the source and for analyzed pictures. It also counts frames with a readable charge, including those skipped by full analysis, repeated pictures, missing sequence numbers and analyses over budget.

## Read the spin indicator

The preview reads the small white dial beside the portrait table automatically. It averages two adjacent readings for small marker jitter and follows a side change on the first readable frame. A briefly hidden dial retains the last offset for up to 400 ms, since the stroke hides it for about 0.3 s before the ball moves. For a different placement in live calibration mode, show the white spin indicator on the phone and press **S** in the preview. Drag a tight square around the entire circular indicator in the frozen image, then press Enter. Select the small indicator that stays visible while aiming when available. The box follows proportional video resizing. Select it again if the interface moves or rotates.

The collector looks for one red marker on a white disk in that box. Two consistent stationary frames and a fresh reading at launch are required. The CSV stores the capture time and tip coordinates in dial radii, with right and up positive. The report counts indicator, manual and unknown readings under `spin_sources`. A manual label takes precedence for one detected launch. Auto readings must fall within 0.08 radii of the center to enter the centered-tip fitter. The preview uses the horizontal offset continuously for the cue ball on all six cushion segments. Right and left shift the outgoing direction in opposite senses around the table. The initial aim stays fixed. Missing readings briefly retain the last fresh selection in calibration mode (up to 0.40 seconds), then the preview uses center. The vertical offset is recorded for analysis.

## Label spin before a shot

Focus the Analysis window and press the digit matching the tip position you selected on the phone:

```text
7 8 9  top
4 5 6  middle
1 2 3  bottom
```

For example, use 5 for center, 4 for left, and 9 for top-right. The label applies to the next detected launch only. The preview uses the indicated magnitude if the dial agrees with the key. Otherwise it uses a representative lateral offset of 0.6 radii for a side key. Use 0 to clear it. Unlabeled shots still contribute to coverage and diagnostics. When automatic readings are unavailable, label each centered shot with 5 if it should count toward the existing centered-tip calibration. The label gives direction and placement region, and a recording does not supply the exact tip offset or angular velocity.

## Measurements and validation

Files are stored in `live-calibration-data`. Each completed, usable shot is written as a separate CSV with source timestamps, an estimated launch time, aim and measured direction, measured cushion contacts, speeds in pixels per second, and the sampled center of the white ball. Uncertain tracks and contacts near other balls or pockets are excluded or cut to a verified prefix. No image recording is required.

`report.json` shows collection counts and fit status. `replay-baseline.csv` contains the current engine's per-contact error for usable recorded rebounds, including while the worker is collecting independent sessions. `holdout-baseline.csv` and `holdout-tested.csv` compare a proposed calibration with the unchanged engine on the same held-out shots. The raw shot files can be kept across app restarts.

`launch-diagnostics.csv` compares the aim with the recorded path and a fit to its early timed samples. The report retains the overall error and gives separate counts and angle statistics for wall-observed, power-observed and unconfirmed movement. An unconfirmed movement can be a real shot or a movement associated with ball placement or missed pre-release frames. Old shot CSVs remain readable. If a recorded cue center differs from its corresponding motion center by more than half the ball radius, the worker lists it under `suspect_cue_records`. These raw records stay available for diagnosis, and usable records are used for fitting and replay. Newly captured shots include the aim and power timestamps, the launch time bracket and whether a trustworthy rest position was observed.

The console reports the 0–100% reading when the charge marker is visible. The collector can recover a pull seen between two analyzed frames of a stationary aim. It keeps the original capture timestamp. The stroke hides the bar, the guide line and the spin dial 0.3–0.4 s before the ball moves, so a reading stays with the shot for up to 400 ms before first motion, the same limit as the dial. A reading taken after the last stationary cue sample is dropped. An aim confirmed at rest arms the shot for 600 ms. When that aim is more than 380 ms old, the shot is kept only with a charge or a dial reading, which only the player's own turn shows. Re-imported with the longer window alone, the 2026-12-02 20-30-08 recording gained ten shots with neither; none touched a rail, and the four that were tracked moved 90-180° away from the stored aim. On the December 3, 2026 recording the last still aim came 308–386 ms before first motion. The old limits (200 ms for the charge, 380 ms for the aim) kept 14 of its shots, only one of them with a charge. With the new limits the same recording keeps 18 shots, 16 with a charge. Fourteen of the 16 readings equal `track_export`'s. For the other two, `track_export` started its shot 0.5–0.9 s later and read no charge; in the frames their bar sits between those of the 0.65 and 0.98 shots. Three of the four added shots matched a tracked first motion, within 0.6° of the stored aim; the fourth had no matching track. Below the lowest measured pull of 40%, the preview estimates rolling distance from squared relative charge, joining the measured range at 40%. Power readings across the measurable range are logged when supported by the marker. Missing readings remain blank in the diagnostics. The console's decode, display and analysis rates measure different stages, and scrcpy's `max_fps=60` is a ceiling. Track sample intervals apply only to positions usable for measurement.

The report also summarizes wall offsets by bounce order. `wall-diagnostics.csv` includes power, angles and pre-/post-contact speeds. The grouped power study compares fits for early speed, complete stopping path and deceleration with simple baselines. These studies require repeated power levels across independent sessions. The existing validated charge model drives the preview within its coverage while additional observations are collected. Live calibration renders both the white-ball and black target paths before release. The collector still tracks the white ball and ends its clean record at an object-ball or pocket interaction.

The report's `cushion_segments` section lists all six physical segments at each of the first three bounce orders, including missing coverage. The per-contact CSV labels the segment, spin selection, signed incoming and outgoing angles, and speeds. With enough labeled shots, the spin study reports grouped-session angle error with and without the spin label. This is diagnostic and does not install a spin profile. Only explicitly centered new shots and legacy centered-protocol shots are eligible for the existing profile fitter.

The worker uses SciPy robust least squares for wall planes and normal/tangential response. Scikit-learn grouped cross-validation selects candidates on training sessions. A separate holdout of newer sessions is replayed using the compiled `PhysicsEngine` and observed pockets. Initial validation needs at least three training sessions and two independent holdout sessions. A proposed correction also needs enough observations for that specific wall, angle range and rebound order. Stage two and stage three are evaluated only after the preceding stage passes.

An approved profile is loaded in this training mode for the matching layout and supported shot conditions. The original built-in response supplies the prediction outside that coverage. Profile versions are saved under `profiles`; `approved.profile` is written atomically. Removing that file disables the local profile. The conventional PlatoVision launch and the previous video-analysis workflows remain available.

The worker tests whether the outgoing angle changes with charge when shots cover overlapping angles and multiple charge levels across sessions. A validated power-dependent profile interpolates the normal and tangential coefficients within the observed charge interval. Independent sessions must support the improvement at both lower and higher charge. Earlier constant-coefficient profiles remain readable. The report also gives held-out outgoing-speed error in pixels per second and estimates deceleration on verified straight portions in table widths per second squared. These speed and deceleration estimates remain diagnostic until full-range stopping distances can be validated.

## Check the recorded spin paths

The following command replays five reference shots. Four rows use the shot CSVs with the horizontal tip offset read from the matching pre-launch video frames. The OBS-right row uses the cue centers tracked in the video at 66.9–67.9 seconds. Its first rebound at the right cushion provides a check on the gain fitted at the left cushion.

```powershell
.\x64\Release\PlatoVision.exe --analyze-cue-replays .\tools\tests\video_spin_replays.csv
```

The signed `isolated_rebound_error_deg` compares the predicted outgoing direction at a wall with the recorded direction, using the measured incoming direction. The endpoint error also includes errors that accumulated earlier in the shot. The initial gain comes from two video-matched left-spin launches. The first side-cushion adjustment also uses nine launches with measured left and right offsets in session 1796113462902239. The retention estimate comes from two three-rail sequences, one in each spin direction. Other spin magnitudes use the same response scaled by the dial offset.

## Data recorded before the contact-measurement fix

Earlier builds could assign a sample from the wrong side of a cushion to the incoming or outgoing
fit. On simulated 60 fps tracks this biased the measured outgoing angle by 3.8° on average (up to
22°) and the outgoing speed by about 15%. The corrected tracker measures 0.35° and under 1%. Shot
CSVs and profiles produced by earlier builds carry that bias. Move the old `live-calibration-data`
folder aside and record new sessions before fitting a new profile.

Shot files now also keep up to 0.25 s of cue samples after the last accepted contact as
`tail_point` rows. The worker ignores them. They let `remeasure_contacts` measure that contact
again later (see [CalibrationRevalidation.md](CalibrationRevalidation.md)).

## Samples still on the cushion (December 4, 2026)

A slow ball, or one that arrives at a steep angle, can stay on the cushion for a frame or two and
slide along it before it leaves. Those samples lie on neither straight leg, but the short outgoing
fit took them in and tilted toward the rail. Shot 3 of the 2026-12-03 23-34-30 recording measured
44.3° where the video shows 40.0°, and a grazing rebound measured 74.8° against 70.1°. The tracker
now ignores samples within half a ball radius of the deepest point of the contact; the recorded
slides stayed within 0.3 radii. The outgoing direction comes from the samples past that point,
over the usual 0.094 s. Samples that slid after the first one inside that distance are dropped from
the incoming fit. Speeds still come from the whole fits. A slow ball can therefore be reported up
to 0.3 s after its contact instead of 0.19 s. A margin of one radius scored the same (0.17°) but
lost corner contacts whose second rail came 0.17 s later.

Checked against the cue ball tracked in the video of the seven recordings that have a live
session (`tools/tests/contact_vs_track.py`). The truth is a line through the tracked positions over
0.3 s, leaving out those within 0.6 radii of the rail.

| Outgoing angle, mean error | Before | After |
|---|---|---|
| All contacts (126) | 0.37° | 0.18° |
| Arriving at 1.1 table heights/s or more (65) | 0.32° | 0.10° |
| 0.8–1.1 (35) | 0.28° | 0.11° |
| 0.5–0.8 (22) | 0.66° | 0.48° |
| Below 0.5 (4) | 0.32° | 0.38° |

Incoming angles stay at 0.13°. Every recording improved, and 11 contacts improved by more than 1°
(the largest: 4.66° to 0.30°, 4.31° to 0.18°, 4.01° to 0.07°). On the stored samples the new tracker
matches 297 contacts against 296 (one lost, two gained). On the full video tracks it matches 131
against 128. With the current rebound laws, the engine's error against all 297 re-measured contacts
in 20 sessions goes from 1.49° to 1.29°.

On four contacts, one or two live samples right after the rail sat 5–7 px closer to it than the
video track. Two of them are the slowest bottom-rail shots of 23-34-30, and shot 8 measured 4.1°
narrow. The next section covers the cause and the fix.

Shot files recorded before this change keep the old outgoing directions. `remeasure_contacts`
shows the new ones, but stored samples stop shortly after the last contact. It can therefore miss a
slow contact that the live tracker now reports later.

## Detections that took in the shadow (December 4, 2026)

All of the samples that sat toward the rail had whole- or half-pixel coordinates. The center
refinement had not been applied to them. There were 16 such samples in the seven sessions that have a
video, and 40 of the 10,743 samples in all stored sessions. A replay of the recordings reproduced
all 16. Each came from the full-frame circle detection. In shot 8 that detection took over for four
frames after the bounce, while the recent samples still bent and the local track reported no
motion. The ball casts a shadow below it, and the circle took the shadow in. Fifteen of the 16
were within 7 radii of the bottom rail.
The detection sat 0.30–0.37 ball radii below the ball, with a radius of 19.0–21.2 px instead of
about 18. The refinement measures the white pixels within 1.05 detected radii. That aperture cut off
the top of the ball. The centroid moved 0.33–0.36 detected radii, just past the 0.33 limit, so the
detection was kept as it was.

`refineCueCenter` now measures again around the first centroid when it moves past that limit. It
keeps the second centroid if it lies within half a radius of the detection, which the 16 did
(0.33–0.39). On 17 replayed frames with an independent video position, detections 0.26–0.33 radii
off became 0.03–0.10 off. Detections further off keep the old result: 330 of the 472 refused first
passes in the replays, all from the full-frame detection.

The corrected samples exposed a second fault. The live table is built with each frame's detected
radius, and the residual limit scales with it. On a frame with a 20.1 px radius, shot 8 accepted
a split whose outgoing side began with a sample still approaching the rail, and measured 29.7°.
The tracker now rejects a split when a sample past the cushion clearance comes before one on the
cushion. The split that puts that sample on the incoming side measures the contact instead.

Re-measured on the stored samples of the same seven sessions, with the 16 samples replaced by what
the new refinement gives on the same frames (`tools/tests/contact_vs_track.py`):

| Outgoing angle, mean error | Before | After |
|---|---|---|
| All contacts (126) | 0.18° | 0.10° |
| Arriving at 1.1 table heights/s or more (65) | 0.10° | 0.06° |
| 0.8–1.1 (35) | 0.11° | 0.11° |
| 0.5–0.8 (22) | 0.48° | 0.12° |
| Below 0.5 (4) | 0.38° | 0.38° |

Contacts more than 2° off go from 2 to 0. By charge, 50–80% goes from 0.32° to 0.13°, 80% and
above from 0.10° to 0.07°, and below 50% stays at 0.19°. No recording got worse. Incoming angles
stay at 0.13°. All 190 contacts are still matched. Eight contacts changed. The seven with a video
line all moved toward it. Shots 7, 8 and 9 of 23-34-30 went from 22.2°, 20.3° and 35.5° to 24.4°,
24.5° and 36.0°, against 24.4°, 24.4° and 35.9° in the video. The eighth (19-30-04, shot 17, 28.0°
to 24.2°) has only two tracked points after the rail. Its live samples there lie on a 24.0–24.2°
line.

The stored samples do not show the radius fault, so the seven recordings were also replayed
through the live analysis with the old and the new code, each up to the last of the 16 samples.
The replays reproduced the 99 shots both have. No contact was lost or gained. Raw samples went from
14 to 0. Against the video (63 contacts with a line), the outgoing error went from 0.25° to 0.09°:
0.67° to 0.10° at 0.5–0.8 heights/s, 0.14° to 0.06° at 1.1 and above, unchanged at 0.8–1.1
(0.09°). By charge, 50–80% went from 0.46° to 0.10° and 80% and above from 0.12° to 0.06°. Shot 8
now measures 24.5° live.

Not fixed: the full-frame detection still takes in the shadow. The live table no longer takes each
frame's detected radius (next section).

## The drawn ball radius (December 4, 2026)

The circle fit to the cue ball does not give a steady radius. On a felt 697 pixels wide it reads
17.2–18.6 px on some frames, the edge of the white face inside the dark outline, and 19.9–22.3 px
on others, the outline or the shadow below it. The live table took each frame's value, so the
motion limits, the pocket gaps, the calibrator's thresholds and the `r` of the shot files moved
with it.

The game draws every ball at one size. The touching balls of the four opening racks in the
recordings sit 40.8–41.0 px apart, a radius of 20.4 px. The outer edge of the outline of 89 still
cue balls measured 20.67 px (median; 10–90%: 20.45–21.04), the same whether the fit on that frame
read about 18 or about 21. `TableGeometry::drawnBallRadius` scales 20.4/697 by the short side of
the felt rectangle. The live analysis now builds every table, the calibrator's cue, the moving-cue
reference, the profile match and the shot files with it, and so does `--analyze-cue-replays`. The
aim detection, the stick check and the steady-aim check keep the fitted radius, which sets the
scale of the pixels they look at. The center refinement keeps it on frames from the full
detection. On frames tracked locally it now gets the drawn radius, which those frames used to
inherit from the last full detection.

The steady radius exposed a tracker fault near corners. In shot 17 of 20-45-44 the ball left the
top rail and reached the side rail a few frames later. With 20.4 px the top-rail contact was
decided only on the frame after the side rail, and its straight leaving line was fitted through
that frame: 71.2° instead of the 74.1° of the video. The old code measured it in time only because
that frame's fit read 17.7 px, which kept the limits tight.

A leaving line is one straight leg. With the drawn radius, 173 of the 177 contacts in the seven
recordings had a leaving fit within 0.011 radii of its samples. That includes, in every recording,
all 125 contacts measured within 1° of the video. Four missed by 0.149–0.174 radii. Three were
corner contacts, with the next rail 0.14–0.16 s later. The fourth was a last contact bent by a
ball collision. Only shot 17's has a video line. Another moved from the old code's 38.8° to 22.8°.

The tracker now rejects a split whose leaving fit misses its samples by more than 0.05 radii. On
these recordings any limit from 0.012 to 0.148 makes the same decisions. A rejected contact is left
unmeasured, and the shot stops before it. When it is the first contact, the shot is not saved.

Re-measured on the stored samples of the seven sessions with a video:

| Outgoing angle against the video | Contacts | Mean error | More than 2° off |
|---|---|---|---|
| Old code | 126 | 0.10° | 0 |
| Drawn radius alone | 127 | 0.12° | 1 |
| Drawn radius and the leaving-fit limit | 124 | 0.10° | 0 |

Five contacts are no longer measured: two corner contacts (one is shot 17's), one the old code
decided late and measured wrong, one bent by a ball collision, and one with no video line. Three
are new. The reference replays (`video_spin_replays.expected.csv`) changed only in the visible
length of two paths, which scales with the radius: 276 to 324 px and 117 to 123 px.

The seven recordings were also replayed through the live analysis with the old and the new code,
over the same spans as the replays in the section above (`paired.py`, then a whole-shot
comparison). 97 shots are in both. Their 95 shared contacts measure the same:

| Outgoing angle against the video (mean error) | Contacts | Old | New |
|---|---|---|---|
| All | 62 | 0.09° | 0.09° |
| Arriving at 1.1 table heights/s or more | 29 | 0.07° | 0.07° |
| 0.8–1.1 | 18 | 0.09° | 0.09° |
| 0.5–0.8 | 14 | 0.10° | 0.10° |
| Below 0.5 | 1 | 0.51° | 0.51° |
| Charge 80% and above | 35 | 0.07° | 0.07° |
| Charge 50–80% | 21 | 0.10° | 0.10° |
| Charge below 50% | 4 | 0.25° | 0.25° |

No recording changed. No contact is more than 2° off in either. Incoming angles stay at 0.10° (76).
One shared contact moved by more than 0.2°: 11-38-07 at 751.2 s, 34.6° to 31.8°. It is a corner
with the next rail 0.17 s later, and it has no video line.

The new code saves fewer shots in these cases:

| Recording, launch | Old contacts | Why the new code drops them | Checked against the video |
|---|---|---|---|
| 11-38-07, 80.5 s | 1 | Leaving fit runs through the cue's hit on an object ball | Incoming 5.85° vs 5.62°; outgoing not measured |
| 20-30-08, 209.7 s | 1 | Same | Incoming 10.38° vs 10.78°; outgoing not measured |
| 20-30-08, 501.7 s | 2 | Corner: right rail, then bottom rail 0.16 s later; the first contact is rejected | First: incoming 27.22° vs 27.32°, outgoing not measured. Second: outgoing 53.91° vs 53.81° |
| 19-30-04, 534.3 s (contact 2 of 2) | 1 | The cue passed inside the calibrator's clearance around an object ball | Not measured (corner, next rail 0.15 s later) |

A replay with the leaving-fit limit switched off keeps the first three and still drops the fourth.
The calibrator ends a track when the path comes within the object ball's radius plus 1.15 cue radii
of an object ball. With 20.4 px instead of the 18.1 px fit stored for that shot, the clearance grew
by about 2.6 px.

In the corner shot the old outgoing angle of the first contact, 30.6°, disagrees by 4° with the
incoming angle of the second, 55.4° from the bottom rail (34.6° from the right rail). The second
contact, lost with it, was right.

The new code saves one shot the old code refused as "not straight": 19-30-04, 449.7 s. It measures
14.46° in and 10.09° out, against 14.58° and 10.30° in the video.

Timing on 3000 frames of 23-34-30 (1080×2460, `pipeline_benchmark`):
- The ball counts as moving on 9 fewer frames (250 vs 259), and the aim detection runs on 9 more
  (2734 vs 2725). That adds 63 ms of aim time over the 3000 frames, 0.02 ms a frame.
- Mean frame time was 12.3 ms before and 12.7 ms after in two runs, with p95 16.9 and 17.9 ms. A
  second pair of builds that also logged each frame gave 12.6 and 12.7 ms, with p95 17.7 ms in
  both.
- The aim detection takes 2.18 ms a call in both.

Not measured on the phone.

Not fixed:
- The physics engine still places a ball contact at the sum of the two fitted radii (cue about 18
  or 21 px, object ball about 20.5) instead of 40.8 px. Fixed in the next section.
- When the first contact of a shot is rejected, the contacts after it are lost too. In these
  replays one of them was correct.

## The ball contact (December 4, 2026)

The engine put a ball contact where the two centers were the sum of the two fitted radii apart.
Those radii change from frame to frame (previous section), so the contact did too.
`shot_outcome_check` with `PLATO_CONTACTS` and `PLATO_NEAR` lists it on every aimed frame around
the tracked contacts. It was 38.0–42.8 px: the median aim was 41.0 px. That is nine aims with a
ball-first prediction in five recordings, 113 frames, 70 of them one aim at 38.0 px.

What the recordings show (distances on a felt 697 px across, where touching balls are drawn 40.8
px apart):

**The touch happens at the drawn diameter.** The cue's passes near a resting ball were measured
frame by frame with a fresh circle fit of both balls, not from the tracks. The distance is from the
struck ball's center to the cue's straight line before the contact.

| Recording, shot | Distance | Cue speed | Struck ball |
|---|---|---|---|
| 11-38-07, 73 | 39.6 px | about 0.7 table heights/s | moved |
| 11-38-07, 13 | 37.5 px | about 0.8 | moved |
| 17-59-36, 17 | 34.9 px | about 0.35 | moved |
| 23-34-30, 39 | 38.5 px | about 0.9–1.5 | did not move |
| 17-59-36, 31 | 39.4 px | about 0.8–0.9 | did not move |
| 20-45-44, 42 | 40.2 px | about 1.2–1.6 | did not move |
| 11-38-07, 42 | 40.6 px | about 0.2–0.5 | did not move |

The speeds are rough: they come from frame-to-frame differences of the fitted centers. The game's
own aiming guide draws its hollow ring 39.7 px from the ball it will hit (median of 17 shots in six
recordings, quartiles 39.1–43.3). A smaller touch distance, such as the 35.5 px that fits the
directions best on its own, would miss the first two contacts. Three of the four passes that slipped
by within 40.8 px arrived at 0.8 table heights/s or faster. The fourth, at 40.6 px, is within the
measurement error.

**The struck ball leaves wider than the touch geometry, more so the faster the cue ball arrives.**
The distance that fits the struck balls' directions falls from about 38 px below 0.6 table
heights/s to about 32 px above 0.9. This fits a game that notices the touch a moment late, after
the cue center has run on into the overlap. That is a hypothesis about the game, not tested
further.

The engine now:
- puts every ball contact at twice the drawn radius;
- moves the cue center on along its path by its arriving speed times 0.015 s (since December 15,
  2026 only off a rail; see "Straight from the stroke, or off a rail first"), at most through the
  overlap, and sends the struck ball along the line of centers halfway along that run;
- takes the arriving speed from what it already knows before the shot: the charge gives the roll
  distance (`shotTravelDistance`), and the cloth slowing (`travelAfterImpact`) turns the distance
  still left at the contact into a speed (`ReboundCalibration::arrivalSpeed`);
- without a charge reading, takes 0.70 table heights/s, the median of these contacts.

The drawn cue ball (the ghost ball) stays where the balls first touch. The cue ball still leaves at
right angles to the struck ball, from that point.

`tools/tests/ball_contact_notice.py` scores this against the tracked first contacts, holding out
each recording in turn. It found 69 first contacts in the seven recordings and kept 34 in six. Left
out:
- 28 whose struck ball's samples were not on one line within 0.2 radii (not checked one by one;
  a wrong match, a second collision or a nearby rail can each do this);
- 4 nearly straight on (cut below 5°), where the direction carries almost no information about the
  distance;
- 2 at cuts of 131° and 138°, which are wrong-ball matches;
- 1 (23-34-30, shot 47) whose fitted incoming samples crossed a rail rebound.

"Touch" is the line of centers at the first touch (40.8 px), "constant" a single smaller distance
(fitted: 34.5–36.0 px), "notice" the engine's new rule (the delay fitted as 0.013–0.015 s in every
fold), and "no charge" the same rule at the training recordings' median speed. Mean error of the
struck ball's direction, in degrees:

| Held out | Contacts | Touch | Constant | Notice | No charge |
|---|---|---|---|---|---|
| All (median) | 34 | 5.28 (4.06) | 4.06 (3.15) | 3.18 (2.68) | 3.96 (3.07) |
| 11-38-07 | 15 | 6.08 | 4.10 | 3.10 | 4.06 |
| 17-59-36 | 3 | 5.73 | 4.14 | 2.13 | 3.75 |
| 19-30-04 | 4 | 2.25 | 3.57 | 3.40 | 3.78 |
| 20-30-08 | 1 | 5.76 | 2.15 | 0.04 | 1.20 |
| 20-45-44 | 7 | 6.59 | 2.97 | 3.96 | 3.56 |
| 23-34-30 | 4 | 2.56 | 6.70 | 3.49 | 5.33 |
| Arriving below 0.6 table heights/s | 14 | 4.71 | 4.73 | 4.19 | 4.59 |
| 0.6–0.9 | 13 | 4.35 | 2.31 | 1.82 | 2.24 |
| 0.9 and above | 7 | 8.14 | 5.94 | 3.71 | 5.90 |
| Charge below 60% | 4 | 3.38 | 5.60 | 4.09 | 5.43 |
| Charge 60–90% | 16 | 3.58 | 3.68 | 2.84 | 3.37 |
| Charge 90% and above | 14 | 7.77 | 4.05 | 3.32 | 4.22 |
| Cut 5–25° | 18 | 2.31 | 2.58 | 2.67 | 2.57 |
| Cut 25–45° | 11 | 7.05 | 5.22 | 3.24 | 4.94 |
| Cut 45–70° | 5 | 12.07 | 6.83 | 4.92 | 6.83 |

Against the touch geometry, the notice rule is better on 23 contacts and worse on 11. The speed the
engine knows before the shot follows the measured arriving speed: correlation 0.84, median 0.70
against 0.63 table heights/s.

The old engine's distances, taken as one fixed distance for all 34 contacts, score 4.17° mean
(3.20° median) at 38.0 px, 4.71° (3.96°) at 39.5, 5.28° (4.06°) at 40.8 and 6.00° (4.63°) at 42.4.
Nothing is fitted in these, so they are not held out. The new rule's 3.18° (2.68°) is held out.

A live replay could not check this further. `shot_outcome_check` reads no charge. In the full run
of 11-38-07 it followed only 11 struck balls, with errors of 15–40°, and one of them was the wrong
ball. That noise comes from the detected aim, not from the contact.

Timing: the speed lookup is the same bisection `travelAfterImpact` already runs twice per
prediction. One more takes 3.8 µs. A whole prediction of a cut shot with a charge took 18–34 µs,
measured while 14 replays ran on the same 12-core machine. The live analysis makes two
predictions per aimed frame, so the change adds about 8 µs to a 16.7 ms frame. Not measured on the
phone.

Not fixed or not measured:
- The engine draws every pass within 40.8 px as a touch. The game let four such passes through,
  three of them at 0.8 table heights/s or faster.
- It is worse than the touch geometry on:
  - cuts below 25° (2.67 vs 2.31°, 18 contacts);
  - charges below 60% (4.09 vs 3.38°, 4 contacts);
  - recordings 19-30-04 and 23-34-30 (4 contacts each).
- Some slow shots left narrower than the touch geometry allows (23-34-30 shot 34: as if the centers
  were 46.0 px apart, at 0.45 table heights/s). Friction throw could do this. It is not modeled.
- The cue ball's path after the contact was not re-measured. No follow or draw shots were recorded.

## Straight from the stroke, or off a rail first (December 15, 2026)

The engine's 0.015 s rule above was fitted on contacts that, as it turned out, nearly all came off a
rail first. In the owner's strokes of MatchLogs 0001-0038, 266 of 272 tracked first contacts came
off a rail. In 0040 all 16 did. In 0041, 38 of 39 came straight from the stroke, and that match
looked like a much shorter delay (3.75 ms best fit). Within 0014, which has both kinds, its straight
contacts fitted 0.8-2.1 ms and its rail contacts about 10.5 ms. The kind of contact, not the
session, splits them.

How far past the touch the line of centers that sets the struck ball's direction lies, in pixels
(contacts with a cut of 15-75 degrees; median, with the count in brackets):

| Contact | below 0.6 px/ms | 0.6-1.0 | 1.0-1.5 | 1.5-2.2 | 2.2 and above | Fit |
|---|---|---|---|---|---|---|
| Off a rail, 0001-0038 | 4.6 [37] | 7.7 [67] | 7.1 [34] | 16.0 [9] | 13.2 [1] | 2.4 px + 5.7 ms x speed |
| Off a rail, 0040 | | 8.9 [4] | | 14.9 [1] | | |
| Straight, 0041 | 0.3 [1] | 2.6 [5] | 3.9 [5] | 3.1 [13] | 3.5 [2] | 2.2 px + 0.55 ms x speed |

Off a rail the run grows with the speed, as the 0.015 s rule says. Straight from the stroke it
stays at 2-4 px at any speed.

The engine now turns a straight contact a fixed 2.3 px past the touch (of a 40.8 px contact distance,
so it scales with the felt), and leaves contacts off a rail on the 0.015 s rule. The 2.3 px was fitted by
Astra on the straight contacts of 0001-0038. Only 0014's can be read there (2.33 and 1.95 px; 0008's
are near-full hits, where a direction says almost nothing about the run), so the number is loosely
pinned.

It made the struck ball's line much better on most straight contacts. But it moved 6 strokes that
were under 1 degree past it, one of them by 21 degrees (0039@2982.13, below). The owner's rule was
that no change is adopted if it makes accurate cases worse, and Astra's final review rejected it on
that rule. The owner then put overall accuracy, fewer large errors and more balls potted first, and
accepted these losses, so it was adopted the same night. The tag `stable-2026-12-15` is the engine
before it. The 6 strokes stay on the list of things to improve.

Measured frame by frame (`fm/match.py` in the work folder): the angle of the struck ball's first
leg, drawn against tracked, median in degrees, by charge. Better and worse count changes of more
than 0.5 degrees. "Accurate" means under 1 degree.

| Strokes | Charge | n | Before | After | Better / worse | Accurate kept |
|---|---|---|---|---|---|---|
| 0001-0038 | all | 279 | 3.80 | 3.70 | 5 / 0 | 49/50 |
| | below 0.5 | 19 | 3.19 | 3.19 | 1 / 0 | 6/6 |
| | 0.5-0.8 | 136 | 3.51 | 3.51 | 2 / 0 | 15/16 |
| | 0.8 and above | 124 | 4.71 | 4.49 | 2 / 0 | 28/28 |
| 0041 (held out) | all | 35 | 4.62 | 1.14 | 22 / 3 | 6/8 |
| | below 0.5 | 11 | 0.81 | 0.94 | 3 / 2 | 5/6 |
| | 0.5-0.8 | 13 | 4.07 | 1.75 | 9 / 1 | 1/2 |
| | 0.8 and above | 11 | 13.83 | 1.14 | 10 / 0 | 0/0 |
| 0040 | all | 15 | 6.66 | 6.66 | 0 / 0 | 3/3 |
| 0039 (never fitted on; second opening) | all | 68 | 5.39 | 3.49 | 31 / 11 | 5/8 |
| | below 0.5 | 15 | 3.99 | 3.87 | 4 / 6 | 1/1 |
| | 0.5-0.8 | 26 | 5.32 | 3.48 | 12 / 3 | 1/2 |
| | 0.8 and above | 27 | 8.14 | 2.35 | 15 / 2 | 3/5 |

P90 went from 15.28 to 4.88 degrees in 0041 and from 14.50 to 10.29 in 0039. Strokes under 1 degree
went from 8 to 17 in 0041, from 8 to 14 in 0039 and from 50 to 51 in 0001-0038, and fell in no match
and no charge band. Six accurate strokes were lost on the way, and 22 were gained.

By contact kind and the cut at the touch (struck ball's first leg, median in degrees):

| Strokes | Contact | Cut | n | Before | After | Better / worse |
|---|---|---|---|---|---|---|
| 0041 | straight | below 15 | 13 | 1.62 | 0.62 | 6 / 1 |
| | straight | 15-45 | 15 | 4.62 | 0.43 | 11 / 2 |
| | straight | 45-75 | 5 | 10.80 | 2.59 | 5 / 0 |
| 0039 | straight | below 15 | 22 | 4.78 | 3.76 | 11 / 7 |
| | straight | 15-45 | 17 | 5.80 | 2.20 | 13 / 3 |
| | straight | 45-75 | 8 | 9.45 | 5.32 | 7 / 1 |
| 0039 | off a rail | all | 21 | unchanged | | 0 / 0 |

No match has a straight contact with a cut above 75 degrees at the touch. Straight contacts with side
spin (side above 0.3): 9 strokes in 0039 and 0041, all 9 better (0041 17.36 to 1.14, 0039 18.05 to
5.32). The accurate strokes that moved past 1 degree:
- 0014@876.70: 0.87 to 1.16;
- 0041@609.50: 0.39 to 1.76, still drawn into the side pocket it went into;
- 0041@1175.25: 0.48 to 4.88, on only 4 tracked points.
- 0039@2953.36 (charge 0.52): 0.22 to 1.98; 0039@1673.58 (charge 0.98, draw): 0.79 to 2.35;
- 0039@2982.13 (charge 0.98, cut 61 degrees at the touch): 0.53 to 21.55. This straight contact
  turned about 16.5 px past the touch, as the 0.015 s rule says for that speed (2.2 px/ms), not
  2.3 px. So a fixed run is right for most straight contacts but not all; what sets the run is
  still open.

8 of 0039's 11 worse strokes had a charge under 0.55.

Pocket verdicts (the struck ball's drawn path ends in the pocket it went into, or misses and it
missed):
- 0041: 48.8% to 69.8% right; 11 verdicts turned right, 2 turned wrong. Drawn into a pocket and
  went there: 17 of 18 before, 27 of 29 after.
- 0001-0038: 79.0% both before and after (one verdict turned right, one wrong).
- 0040: unchanged.
- 0039: 48.7% to 57.7%; 12 turned right, 5 turned wrong. Drawn into a pocket and went there: 19 of
  24 before, 27 of 32 after.

The power advice uses the same engine. With the fixed run, a straight contact's direction no longer
depends on the charge, so the advice could no longer pick an angle by power there (Astra). In 0040-0041 a charge inside the advised range put the ball
into the advised pocket 20 of 24 times before and 28 of 33 after. In 0001-0038: 76 of 107, then 77
of 108. In 0039: 11 of 14, then 20 of 24.

Tried and not kept:
- **A live learner of the delay per session, one for each kind of contact.** In simulation it
  helped, but on whole paths 0001-0038 got 27 strokes better and 42 worse, and lost 6 of 50 accurate
  ones. 0041's slow strokes went from 0.81 to 1.30 degrees: a delay can't give a fixed run.
- **The fitted line 2.4 px + 5.7 ms x speed for contacts off a rail.** 74 better and 62 worse, with
  15 of 50 accurate strokes lost in 0001-0038.
- **The cue ball's rail depth for the struck ball's rails as well.** Its legs after a rail moved
  less off the tracked path (0001-0038: 57 better, 26 worse; fresh strong strokes 6.3 to 3.5 px).
  But 4 of 18 accurate legs were lost, and two strokes drawn into the pocket the ball went into
  were drawn out of it (pocket verdicts 79.4% to 79.1%).

The live pipeline, replaying all of 0040 with the new rule, drew the same struck-ball lines on all
19 strokes (all of its contacts come off a rail). The full replay of 0041 was stopped before it
finished.

Timing: 680 strokes, each one prediction plus the power advice (40 predictions), took 0.405 s
before and 0.394 s after (median of six alternating runs, measured while replays ran). In
`pipeline_benchmark` (600 frames of 0041 from 1860 s, two alternating runs of each build, while
replays ran) the prediction stage went from 0.624 to 0.576 ms mean (P99 1.651 to 1.573) and the
whole frame from 26.3 to 24.9 ms mean (P99 46.9 to 42.9). The digest changed (38664a41abace43a to
cf9e837dee125e7a), as it must when straight contacts are drawn differently.

What is left on the cue ball's side is where it turns at a rail, not the angle it leaves at. In
0040-0042 (92 strokes) the legs after rails 1-3 are 0.04-0.06 degrees off and 3-5 px to the side.
That is enough to miss a ball: in 0042@881.24 the real ball turned 5.7 px earlier at rail 1 and
4.0 px deeper at rail 2 than drawn, so the next leg lay 11 px to the side. The line passed the 8-ball
at 44.3 px (touching is 40.8), and the cue ball hit it.

Counts: in 0001-0038, 279 strokes have a struck ball's first leg tracked on at least 4 points and
371 a known struck-ball result (pockets). In 0039, 84 owner strokes, 78 with a struck-ball track, 68
with a first leg on at least 4 points.

In a cut so thin that half the overlap is shorter than the run, the struck ball gets no speed and
neither its line nor the cue ball's after the touch is drawn. That holds for both rules. Of the 454
strokes drawn to a ball in 0001-0042, 10 have no struck-ball line (12 before this change, none lost).

What a next rule needs: a new recording, since 0039 is now spent. Astra's shortest test is 16
straight strokes over two sessions, at cuts of about 10, 35, 60 and 70 degrees and charges 0.40 and
0.98, with the cut side swapped between the sessions. Neither the charge nor the cut is to be
thresholded to rescue the strokes 0039 showed.

Not measured:
- straight contacts with a cut above 75 degrees at the touch, and what makes a fast straight
  contact like 0039@2982.13 turn far past the touch;
- straight contacts with side spin beyond the 9 above;
- the live preview on the phone.

## Nothing drawn for minutes (December 4, 2026)

Live session 2026-12-04 12:24 (recording `2026-12-04_12-24-47.mp4`, 160 s) drew nothing at all. Its
`timing/frames.csv` has no cue, aim or prediction in any of its 6,339 frames, and analysis took 2.4 ms
(median), as when no table is found. The game switched between the green table and a light
themed table, which the detector does not support.

The cause was the table search. At 36.8 s, as the screen switched themes, the largest felt-colored
area was a 64 x 59 px icon at the bottom right (961, 2363). Each later frame searched only around the
previous rectangle. That search kept finding the icon: it stayed inside the margin and kept its area.
So the green table was never searched for again, and with no pockets nothing else ran.

Fix (`TrajectoryPipeline::process`): when felt has fewer than six pockets, the next frame searches
the whole frame. Test: `table_is_found_again_after_felt_without_pockets`.

`pipeline_benchmark`, old vs new (`--csv` writes each frame's stages, table and pockets; `--from`
starts at a video time):

| Recording | Frames | Prediction old -> new | Digest |
|---|---|---|---|
| 2026-12-04_12-24-47 | 6,340 | 0 -> 1,241 (green table at 37-63 s and 122-129 s) | changed |
| 2026-12-04_12-16-43 | 16,168 | 10,255 -> 10,255 | identical |
| 2026-12-03_23-34-30 | 46,016 | 28,629 -> 28,629 | identical |

The full-frame search costs 3.9 ms (median, 5.1 ms p95) instead of 0.1 ms. It runs only on frames
without six pockets, where the rest of the analysis does not run. Frames on a found table are
unchanged, as the identical digests show. Not measured live yet.

Not fixed:
- The themed table is not detected, so it never draws.
- In the earlier session that day (12:16:43), analysis was slow from 355 s to 385 s: median 37-57 ms
  against 21 ms for the session, up to 155 ms, while aiming at a still cue ball. The same frames
  replayed alone took 10.4 ms median (max 21.7 ms), so the frame content is ruled out. One replay
  next to a full calibration-worker check (53 s) stayed fast, but the analyzed frames overlapped only
  the end of that check, so the worker is unlikely but not ruled out. Four replays in parallel
  doubled the mean (10 -> 22 ms), so load from another program is possible. No log shows the cause.

## Check spin at a second rail (December 4, 2026)

User report with phone clips (IMG_1315-1317): rebounds drawn wrong on shots played across the table
near a perpendicular. Session 1796383854061927 (recording `2026-12-04_14-30-53.mp4`), shots 26 and
27: right spin, the first rail (right) was drawn within 0.2 degrees. The ball then reached the left
rail moving against the spin and left it 5.2 and 5.5 degrees narrower than drawn.

`rebound_error_map` over all saved sessions (606 contacts) shows the spin's push along the rail
(gain per dial radius):

| Second contact, not the top rail | Rows | Sessions | Gain needed (median, range) | Engine |
|---|---|---|---|---|
| Running, within 5 degrees of the normal | 7 | 3 | 0.392 (0.382-0.431) | 0.3916 |
| Running, 15-35 degrees | 11 | 8 | 0.429 (0.299-0.515) | 0.3916 |
| Check, any angle | 5 | 4 | 0.228 (0.000-0.294) | 0.3916 |

The first rail's push does not explain the difference. Running second contacts needed 0.38-0.48
after first-rail gains from 0.11 to 0.44.

Fix (`applySideSpin`): check spin at a second contact off a side or bottom rail uses 0.228. It is
reached from the running gain over the first degree from the normal, so the line moves smoothly when
the aim crosses it. `tools/tests/second_contact_check.py`, each session held out in turn:

| Session | Shot | Before | After (gain fitted on the others) |
|---|---|---|---|
| 1796152234059784 | 8 | 6.67 | 3.70 |
| 1796319275519969 | 16 | 6.60 | 1.46 |
| 1796324534206069 | 13 | 2.74 | 1.78 |
| 1796383854061927 | 26 | 5.21 | 1.52 |
| 1796383854061927 | 27 | 5.51 | 1.22 |

Mean 5.35 -> 1.94 degrees, median 5.51 -> 1.52. A 2-degree blend scores 1.77, a 5-degree blend
4.52. Left out: 1796319275519969 shot 14 (engine error 39.8 degrees; it needed a gain of -0.98, a
tracking or matching fault). Engine before vs after on all 606 contacts: only these six change, mean
error 1.357 -> 1.318 degrees.

Not fixed or not measured:
- Five cases in four sessions: experimental. Charges 79-98%, arriving at 0.35-1.23 table heights/s;
  nothing below 79% charge.
- Shot 27 kept going: third and fourth rails 6.1 and 4.4 degrees narrower than drawn (check spin
  near the normal, 0.07 needed against about 0.26). Two rows in one session, not changed.
- Shots 7 and 24 of the same session (15.9 and 29.5 degrees) had no spin reading: the last dial
  reading was 15.7 and 16.3 s old. Using such old readings is not supported. Of three saved shots
  with one, one matched the ball, one did not (23-34-30 shot 27), and shot 24 is a tracking fault.

## Why a shot was not saved

The console prints a `Shot log` line, and `events.csv` in the session directory records it, whenever
a shot is not recorded, not saved, or saved with fewer contacts than were observed. Typical reasons:

- the cue moved without a guide line confirmed at rest (also expected on the opponent's shot);
- the launch path or a leg passes within the margin of a named pocket or an object ball;
- the measured incoming direction differs from the straight leg by more than 3 degrees;
- the track bends more than 0.35 ball radii, or has fewer than three samples on a leg.

## Match folders (MatchLogs)

Press **N** in the PlatoVision window when one match ends and the next begins in the same run. The
console answers `Match k of this run ended; its folder is written when PlatoVision closes.` Without
N, a whole run is one match.

When PlatoVision closes, the launcher waits for the replay import and for `track_export` (the
object-ball paths of the recording, which runs beside the import at below-normal priority and
prints `Extra wait for the object-ball paths: N s`). It then runs
`python -I tools\match_logs.py archive`, which writes one folder per match:

```
MatchLogs\قيم-0001\
  ملخص-القيم.txt     start and end, shots seen / saved / left out and why, what calibration still lacks
  مباشر\<session>\    the live session's logs, cut to this match, in their own formats
  إعادة\<session>\    the replay of the recording, cut at the same capture times
  مسارات\tracks.csv   object-ball paths from track_export, when the recording was tracked
  معايرة\             report.json and the coverage of the calibration data when archived
  الفيديو.mp4         a hard link to the recording, or الفيديو.txt with its path (not in the ZIP)
  match.json          sources, times, statuses and the content hash
MatchLogs\قيم-0001.zip   the same logs without the video
```

Numbers continue across runs. A match whose session has no `end` row (crash, killed process) is
archived as incomplete; a match whose recording is not yet replayed waits for the replay and is
rebuilt in place when it appears. Nothing in `live-calibration-data` is changed.

Each session now writes two more files:

- `matches.csv`: `start` (first analysed frame), `boundary` (N), `end` with the reason
  (`user`, `stream-lost`, `stream-ended`, `analysis-failed`, `replay-finished`, `replay-failed`,
  or `unknown`).
- `motions.csv` (`plato-motions-v1`): every cue-ball motion, saved or not, with the aim, charge and
  spin known before it (empty when not read), the guide drawn for the last aim armed at rest, the
  observed path and rails, and the outcome (`saved N`, or why it was not saved or not recorded).
  An aim or guide older than 0.60 s (the time an aim stays armed) is left out.
  While the cue ball is lost, the detector sometimes reports an object ball instead (in
  2026-12-04_14-51-48, ball 10, 18.9 radii away). So a point more than 4 ball radii from the last
  one is held, and counts only when:
  - it was reachable at 300 radii per second;
  - the next point moves on from it by more than 0.2 radii;
  - the next point is not nearer the last accepted point than it.

  A motion starts only when the accepted position moves more than 0.16 radii. In that recording the
  log went from 35 motions to 25 for the 17 shots track_export found, every shot still with
  its motion. The other motions are cue-ball movements that are not shots (ball-in-hand drags,
  nudges, false launches); each states why it was not saved.

To analyse new matches, run:

```powershell
python -I tools\match_logs.py analyse --out MatchLogs
```

It reads folders and ZIPs, counts each match once (a folder and its ZIP are one match), and
analyses again a match whose logs changed or that became complete. For the cue ball it compares
each drawn rail with the observed one in order (a different rail is an explicit failure). For the
object ball it compares the first direction over 6 radii with the track_export shot launched
during the motion. A ball the guide said would be hit that never moves is an explicit failure.
Failures name the match and the motion number in its summary. Results go to
`MatchLogs\فهرس-التحليل.csv`, `MatchLogs\تحليل\قيم-NNNN.txt` and `.json`, and
`MatchLogs\تحليل\الملخص-التراكمي.txt`.
