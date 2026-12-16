# PlatoVision

PlatoVision watches a billiards game streamed live from an Android phone and draws the predicted
cue-ball path (up to three cushions), the object-ball path, and a power-aware rolling distance on
top of the video.

```
phone ──scrcpy (H.264)──► tcp://127.0.0.1:27184 ──► capture thread (FFmpeg decode)
                                                    └─► analysis thread (TrajectoryPipeline)
                                                        └─► UI thread (OpenCV windows)
```

## Code map

| Area | Files |
|---|---|
| Stream decode, threads, CLI | `PlatoVision/main.cpp` |
| Per-frame pipeline and rendering | `TrajectoryPipeline.*` |
| Detection | `BallDetector.*`, `PocketDetector.*`, `AimDetector.*`, `TrajectoryPrecision.*` (sub-pixel cue center), `PreciseAim.*` (aim and ball centers from the game's own drawing) |
| Table and physics | `TableGeometry.*`, `PhysicsEngine.*`, `GameSimulation.*` (the game's own steps), `ReboundCalibration.*` (measured rebound corrections) |
| Whose turn it is | `TurnIndicator.*` (the «دورك» badge, and when the helps may show) |
| The live window | `LiveView.*` |
| Timed motion and cushion contacts | `MotionTracker.*` |
| Live calibration | `LivePhysicsCalibrator.*`, `tools/live_physics_calibration.py` ([guide](tools/LivePhysicsCalibration.md)) |
| Offline validation | `TrajectoryValidator.*`, `TrajectoryErrorAnalyzer.*` |
| Regression tests | `tests/` |

## Build

### Visual Studio (Windows)

Open `PlatoVision.slnx` and build `Release | x64`. OpenCV and FFmpeg come from vcpkg
(`C:\vcpkg`, `vcpkg integrate install`):

```powershell
vcpkg install opencv4:x64-windows ffmpeg:x64-windows
```

Ceres and Eigen are no longer required.

### CMake (Windows or Linux)

```bash
# Linux: sudo apt-get install libopencv-dev libavcodec-dev libavformat-dev libavutil-dev libswscale-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j
ctest --test-dir build --output-on-failure
```

On Windows (tested with Visual Studio 2026 and vcpkg in `C:\vcpkg`):

```powershell
cmake -S . -B build -G "Visual Studio 18 2026" -A x64 -DCMAKE_TOOLCHAIN_FILE=C:/vcpkg/scripts/buildsystems/vcpkg.cmake -DVCPKG_TARGET_TRIPLET=x64-windows
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

vcpkg copies the OpenCV and FFmpeg DLLs next to `build\Release\PlatoVision.exe`.

## Run

```text
PlatoVision                                  live preview of a raw H.264 stream
PlatoVision --scrcpy-timed                   live preview using scrcpy capture timestamps
PlatoVision --scrcpy-timed --live-calibrate <directory>
PlatoVision --validate-trajectories predicted.csv observed.csv [max_endpoint_px max_direction_deg]
PlatoVision --analyze-cue-replays replay.csv [--live-profile path]
PlatoVision --replay <recording.mp4> <directory> [--show]
```

The live window shows its lines and values on your own turn only, in a game of two or of teams:
while the bottom bar carries the «دورك» badge. On every other turn, and while the turn passes, both
halves are the game's own picture. Analysis, recording and logs go on the same. Press **T** in the
window to see the helps on every turn, and again to go back; `--all-turns` (or `-AllTurns` in
`tools\Start-LivePhysicsCalibration.ps1`) starts that way.

Add `--record <file.mp4>` to a live mode to save the phone video as received, without
re-encoding and with the capture timestamps. `tools\Record-Game.ps1` records a game to
`recordings\`, and `tools\Start-LivePhysicsCalibration.ps1 -Record` records a training session.
When a recorded game ends, both scripts analyze every frame of the recording again and save its
shots to `live-calibration-data` (`PlatoVision --replay`). The live analysis skips frames when it
falls behind and drops shots with too few samples; the replay keeps them, and replaces the live
session of the same game when it saved at least as many shots. Older recordings can be added with
`tools\Import-Recording.ps1 recordings\<file>.mp4`.

See [tools/LivePhysicsCalibration.md](tools/LivePhysicsCalibration.md) for starting scrcpy and the
training workflow.

## Tests

`tests/` uses a small built-in harness (no external framework). It covers the physics engine
(reflection, ghost-ball and cut angles, pockets, power-limited travel, three-cushion limit), table
geometry, path validation, the live profile format, cushion-contact measurement in
`MotionTracker` (a statistical check over 400 random rebounds with detection noise), and the
vision stack on synthetic table frames (pockets, cue ball, guide direction, full pipeline), and
the spin dial reader with its confirmation history.

CI builds and tests on Linux and on Windows (Visual Studio 2022 with vcpkg). The Windows job
reads its library list from `.github/vcpkg/vcpkg.json` and caches the built packages, so local
builds keep using the classic `C:\vcpkg` install.

## Analysis tools

Built with the CMake build (`-DPLATOVISION_BUILD_TOOLS=OFF` skips them):

```text
pipeline_benchmark <video> [max_frames] [--no-media-time] [--serial-aim]
remeasure_contacts <live-calibration-data/sessions> [contacts.csv]
rebound_error_map <live-calibration-data/sessions> > contacts.csv
replay_video <recording.mp4> <output directory> [--show]
overlay_snapshot <recording.mp4> <output prefix> <seconds>...
shot_outcome_check <recording.mp4>... > outcomes.csv
recorder_check <input.mp4> <output.mp4>
dial_readings <recording.mp4> <x> <y> <width> <height> > readings.csv
```

`pipeline_benchmark` times each stage of `TrajectoryPipeline` on a recorded video and prints a
digest of every drawn frame, so two builds or settings can be checked for identical output.
`remeasure_contacts` replays recorded shots through the current `MotionTracker` (see
[tools/CalibrationRevalidation.md](tools/CalibrationRevalidation.md)). `rebound_error_map` and
`tools/tests/rebound_error_report.py` measure the rebound response on every recorded contact, and
`tools/tests/fit_side_spin.py` refits the side-spin response with session cross-validation (see
[tools/PhysicsAccuracy.md](tools/PhysicsAccuracy.md)). `overlay_snapshot` saves the drawn preview at chosen times of a
recording. `shot_outcome_check` compares recorded games with the prediction at the moment of each
shot: the object ball's direction after a ball contact, and where the cue ball stops on
cushion-only shots. The `reference_shot_predictions` test fails
if any of the recorded reference shots is predicted differently.

`tools/shot_diagnosis.py` compares every owner stroke of the matches in `MatchLogs` with the line shown
before it and with the line the current engine draws: where they first part, by how much and the likeliest
cause. The launcher runs it after each recorded session; it writes to `MatchLogs/تشخيص` and only measures.
`PlatoVision --predict-strokes <in.csv> <out.csv>` plays strokes through the live program's own engine.
