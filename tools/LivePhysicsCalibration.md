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

`report.json` shows collection counts and fit status. `holdout-baseline.csv` and `holdout-tested.csv` include per-shot launch, geometry, isolated rebound and cumulative endpoint errors from the existing C++ replay analyzer. The raw shot files can be kept across app restarts.

The worker uses SciPy robust least squares for wall planes and normal/tangential response. Scikit-learn grouped cross-validation selects candidates on training sessions. A separate holdout of newer sessions is replayed using the compiled `PhysicsEngine` and observed pockets. Initial validation needs at least three training sessions and two independent holdout sessions. A proposed correction also needs enough observations for that specific wall, angle range and rebound order. Stage two and stage three are evaluated only after the preceding stage passes.

An approved profile is loaded in this training mode for the matching layout and supported shot conditions. The original built-in response supplies the prediction outside that coverage. Profile versions are saved under `profiles`; `approved.profile` is written atomically. Removing that file disables the local profile. The conventional PlatoVision launch and the previous video-analysis workflows remain available.

The fitted normal and tangential coefficients are used to predict the outbound direction. The report also gives held-out outgoing-speed error in pixels per second and estimates deceleration on verified straight portions in table widths per second squared. These speed and deceleration estimates remain diagnostic until full-range stopping distances can be validated.
