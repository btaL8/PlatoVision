# Recording plan for the missing shot conditions

A rebound model can be checked only where shots were recorded. The recorded rebounds cover three
conditions: no side spin, full left and full right, all at mid height and almost all above 80%
charge (see "A physical cushion law and the data it needs" in [PhysicsAccuracy.md](PhysicsAccuracy.md)).
Spin strength, follow, draw and lower charge have no shots, so no fit can be validated there.

## Cells

Each cell is a tip position on the spin dial and a charge band:

- Side: full left (x below −0.45 dial radii), half left (−0.45 to −0.15), center, half right,
  full right. A full side setting reads about 0.6.
- Vertical: draw (y below −0.15), middle, follow (above 0.15).
- Charge: below 50%, 50–80%, 80% and above.

A cell is covered with 8 shots from at least 2 sessions, so a fit can be tested on a session it
did not see. Check the table at any time:

```powershell
.\x64\Release\PlatoVision.exe --coverage .\live-calibration-data
```

During live calibration the console prints the same table at start, and after every saved shot
a line such as:

```text
Coverage: half left, middle, >=80%: 3/8 shots, 1/2 sessions | Next: half right, middle, >=80%: 0/8 shots, 0/2 sessions
```

`not counted (no dial reading)` means the dial was not read at launch; keep the dial visible and
wait a moment after setting the tip. `no cushion contact` means the shot reached a ball or a
pocket before a rail.

## Order

The counter suggests the next cell in this order:

| Step | Cells | What it measures |
|---|---|---|
| 1 | center, middle at 50–80% and below 50% | rebound and path length across the charge range |
| 2 | half left and half right, middle, 80% and above | how the spin effect scales with tip offset |
| 3 | center follow and center draw, 80% and above | vertical spin at the rail |
| 4 | full left and full right, middle, 50–80% | side spin at lower speed |
| 5 | half left and half right, middle, 50–80% | |
| 6 | center follow and draw, 50–80% | |
| 7 | full side with follow or draw, 80% and above | combined spin |

Steps 1–3 are 6 cells, 48 shots. Record about 25 rebound shots per step in each of two sessions,
so every cell gets shots from both.

## Taking the shots

- Start training with the recording on: `.\tools\Start-LivePhysicsCalibration.ps1 -Python .\.venv\Scripts\python.exe -Record`.
- Close PlatoVision with its window, not by closing the terminal, so the recording is completed and
  imported.
- Set the tip on the dial and keep the dial visible until the stroke starts.
- Send the cue ball to a cushion before any other ball, with a clear path along the rail away
  from pockets. Shots that pass near a ball or a pocket are cut or not saved.
- Vary the approach: near-perpendicular, about 30° and about 45°, on all four rails. Use shots
  that reach two or three cushions when the charge allows.
- At low charge, start the cue ball closer to the rail so it reaches the cushion while moving.

## Stop shots: how far the ball runs

The path length (`shotTravelDistance` and `cushionTravelRetention` in `ReboundCalibration.cpp`) was
fitted on 81 tracked shots, 58 of them at 98% charge. Only 7 shots stopped on their own after a
rail, and only one of those was below 90% charge. Below 95% charge the new law was not better than the
old one on held-out recordings, so that range is the weak part.

A stop shot gives the answer directly: the place where the ball stopped, with no assumption about
how much farther a moving ball would have gone.

- Send the cue ball into open table so it stops on its own without touching any ball or pocket.
- Charge: about 8 shots in each of 30–50%, 50–70%, 70–90% and 90% and above.
- In each band, include shots that stop after 1, 2 and 3 rails, and a few that stop before any rail.
- Center tip, middle height. Spin changes the speed a rail keeps, so keep it off for these.
- Record the screen as for the rebound shots (`-Record`). The tracks come from the video:

```powershell
.uild\Release	rack_export.exe <recording.mp4> > .	rajectories\<recording>.csv
.\.venv\Scripts\python.exe -I .	ools	ests\cue_travel.py .	rajectories\*.csv --keep=1.0
.uild\Releaseit_ball_physics.exe .	rajectories\*.csv --engine-report <folder>
```

`cue_travel.py` holds out each recording in turn and prints the error by charge band, plus the
stopped shots on their own. Change the numbers only when every band with stop shots improves.

## After a session

```powershell
.\build\Release\rebound_error_map.exe .\live-calibration-data\sessions > contacts.csv
.\.venv\Scripts\python.exe -I .\tools\tests\fit_cushion_physics.py .\live-calibration-data\sessions contacts.csv
.\.venv\Scripts\python.exe -I .\tools\tests\data_coverage.py .\live-calibration-data\sessions
```

The physical law is compared with the built-in response on each held-out session. It replaces the
built-in response only where it is better on held-out sessions in a covered cell.
