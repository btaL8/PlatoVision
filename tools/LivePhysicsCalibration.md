# PlatoVision live training calibration

Build `Release x64` in Visual Studio. Use this mode in practice with the tip centered and no spin. Video can measure motion, but a timestamped stream alone cannot reliably verify that the tip was centered.

## Start a training session

In the repository's PowerShell terminal, install the worker dependencies once.

```powershell
python -m venv .venv
.\.venv\Scripts\python.exe -m pip install -r .\tools\live-calibration-requirements.txt
```

Start the timestamped H.264 stream in the scrcpy directory as usual. Keep that PowerShell window open.

```powershell
.\adb.exe forward tcp:27184 localabstract:scrcpy
.\adb.exe shell "CLASSPATH=/data/local/tmp/scrcpy-server-manual.jar app_process / com.genymobile.scrcpy.Server 5.0.1 tunnel_forward=true audio=false control=false cleanup=false raw_stream=false send_device_meta=false send_dummy_byte=false send_stream_meta=false send_frame_meta=true video_codec=h264 video_bit_rate=16000000 max_fps=60"
```

Launch PlatoVision from the repository root in a second terminal.

```powershell
.\tools\Start-LivePhysicsCalibration.ps1 -Python .\.venv\Scripts\python.exe
```

The launcher opens the timestamped mode and runs the Python worker in a separate, lower-priority process. It checks for new shots every two minutes and runs one final check when PlatoVision closes. Each restart creates a new session. Use similar table layouts across sessions and vary the approach angle. The validation split keeps every shot from a session in a single partition.

## Measurements and validation

Files are stored in `live-calibration-data`. Each completed, usable shot is written as a separate CSV with source timestamps, an estimated launch time, aim and measured direction, measured cushion contacts, speeds in pixels per second, and the sampled center of the white ball. Uncertain tracks and contacts near other balls or pockets are excluded or cut to a verified prefix. No image recording is required.

`report.json` shows collection counts and fit status. `replay-baseline.csv` contains the current engine's per-contact error for usable recorded rebounds, including while the worker is collecting independent sessions. `holdout-baseline.csv` and `holdout-tested.csv` compare a proposed calibration with the unchanged engine on the same held-out shots. The raw shot files can be kept across app restarts.

`launch-diagnostics.csv` compares the aim with the recorded path and a fit to its early timed samples. The report retains the overall error and gives separate counts and angle statistics for wall-observed, power-observed and unconfirmed movement. An unconfirmed movement can be a real shot or a movement associated with ball placement or missed pre-release frames. Old shot CSVs remain readable. If a recorded cue center differs from its corresponding motion center by more than half the ball radius, the worker lists it under `suspect_cue_records`. These raw records stay available for diagnosis, and usable records are used for fitting and replay. Newly captured shots include the aim and power timestamps, the launch time bracket and whether a trustworthy rest position was observed.

The console reports the 0–100% reading when the charge marker is visible and counts decoded frames skipped by the latest-frame analysis loop. The recorded charge comes from before movement and expires when it is too old to assign to that launch. Power readings across the measurable range are logged when supported by the marker. Missing readings remain blank in the diagnostics. The console's decode, display and analysis rates measure different stages, and scrcpy's `max_fps=60` is a ceiling. Track sample intervals apply only to positions usable for measurement.

The report also summarizes wall offsets by bounce order. `wall-diagnostics.csv` includes power, angles and pre-/post-contact speeds. The grouped power study compares fits for early speed, complete stopping path and deceleration with simple baselines. These studies require repeated power levels across independent sessions. The existing validated charge model drives the preview within its coverage while additional observations are collected. Live calibration renders the white-ball path.

The worker uses SciPy robust least squares for wall planes and normal/tangential response. Scikit-learn grouped cross-validation selects candidates on training sessions. A separate holdout of newer sessions is replayed using the compiled `PhysicsEngine` and observed pockets. Initial validation needs at least three training sessions and two independent holdout sessions. A proposed correction also needs enough observations for that specific wall, angle range and rebound order. Stage two and stage three are evaluated only after the preceding stage passes.

An approved profile is loaded in this training mode for the matching layout and supported shot conditions. The original built-in response supplies the prediction outside that coverage. Profile versions are saved under `profiles`; `approved.profile` is written atomically. Removing that file disables the local profile. The conventional PlatoVision launch and the previous video-analysis workflows remain available.

The fitted normal and tangential coefficients are used to predict the outbound direction. The report also gives held-out outgoing-speed error in pixels per second and estimates deceleration on verified straight portions in table widths per second squared. These speed and deceleration estimates remain diagnostic until full-range stopping distances can be validated.

## Data recorded before the contact-measurement fix

Earlier builds could assign a sample from the wrong side of a cushion to the incoming or outgoing
fit. On simulated 60 fps tracks this biased the measured outgoing angle by 3.8° on average (up to
22°) and the outgoing speed by about 15%. The corrected tracker measures 0.35° and under 1%. Shot
CSVs and profiles produced by earlier builds carry that bias. Move the old `live-calibration-data`
folder aside and record new sessions before fitting a new profile.
