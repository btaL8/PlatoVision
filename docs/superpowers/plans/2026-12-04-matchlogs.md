# MatchLogs Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** One folder per match (`MatchLogs\قيم-NNNN`) with live and replay logs side by side, every observed cue motion including rejected ones, the frozen prediction, an Arabic summary, a logs-only ZIP, and an analysis index that counts each match once.

**Architecture:** The engine writes two new per-session files from the calibrator's worker thread: `matches.csv` (start/boundary/end) and `motions.csv` (every motion plus its frozen prediction). A Python tool, `tools/match_logs.py`, reads `live-calibration-data` after the run and builds the match folders. It also analyses the finished folders against an index. The launcher calls it, and the existing data layout read by the worker (`sessions/`) is unchanged.

**Tech Stack:** C++20, OpenCV, the repo's `tests/Test.h` harness, Python 3.10 standard library only (`unittest`, `zipfile`, `hashlib`, `csv`, `json`), PowerShell 5.1.

**Spec:** `docs/superpowers/specs/2026-12-04-matchlogs-design.md`

**Execution order:** Tasks 1, 2, 3, 5, 6, 4, 7. The launcher (Task 4) calls the archiver built in Task 5.

## Global Constraints

**Engine and data**
- Live analysis must not slow down measurably. Report the per-frame median and p95 before and after, on the same recording.
- New disk writes happen only on the calibrator worker thread. The analysis and display threads only enqueue.
- Nothing in `live-calibration-data` is modified or deleted by the archiver, which only copies. The worker still reads only `sessions/`.

**Match folders**
- Folder `MatchLogs\قيم-NNNN`, with four digits, numbered from the highest existing folder or ZIP plus one.
- The ZIP `MatchLogs\قيم-NNNN.zip` holds everything in the folder except the video.
- Inside the folder:
  - `ملخص-القيم.txt` is UTF-8 with a BOM, written in Arabic.
  - Live files go in `مباشر\<session-id>\` and replay files in `إعادة\<session-id>\`. Original file names and formats are kept.
  - `مسارات\tracks.csv`, `معايرة\report.json`, `معايرة\coverage.txt`.
  - `الفيديو.mp4` is a hard link to the recording. If linking fails, write `الفيديو.txt` with the path instead.
  - `match.json` records format `matchlogs-v1`.

**Shot status and unknowns**
- Each motion gets exactly one status: «مقاسة بالكامل», «مقاسة جزئيًا», «تعذّر قياسها», «قيد الاكتمال». The counts must sum to the number of motions.
- A value that was not read is written «غير معروف». An empty coverage cell is «غير مقاس».

**Linking and angles**
- A live shot and a replay shot are the same shot when their launch times differ by at most 0.10 s.
- Angles are reported as 0 ≤ a < 360. The signed difference takes the shortest rotation, so going from 359° to 1° is +2°.

## Review Focus

1. **A run with no `-Record`** has no replay and no tracks. The summary must say so, not crash. Test in Task 5: `test_live_only_match_says_no_replay`.
2. **A run interrupted mid-match**, where `matches.csv` has no `end`, is archived «غير مكتمل» at the next launch. Its data is kept, and it is not archived twice. Test in Task 5: `test_session_without_end_is_incomplete_and_archived_once`.
3. **Arabic names inside the ZIP** must read back identically, so folder and ZIP hash the same. Test in Task 6: `test_folder_and_zip_count_once`.
4. **Old sessions** without `matches.csv` must be ignored, not archived as matches. Test in Task 5: `test_old_sessions_are_ignored`.
5. **A replay that saved fewer shots than live** must still appear in the match with the difference explained. Task 7 keeps it on disk, and the Task 5 test is `test_unused_replay_is_compared`.

---

### Task 1: Match marks in `matches.csv`, the N key, end reasons

**Files:**
- Create: `PlatoVision/MotionLog.h`, `PlatoVision/MotionLog.cpp`. Add both to `CMakeLists.txt` `PLATOVISION_SOURCES`, `PlatoVision/PlatoVision.vcxproj` and `.vcxproj.filters`.
- Modify: `PlatoVision/LivePhysicsCalibrator.h`, `PlatoVision/LivePhysicsCalibrator.cpp` (constructor, `State::run`, queue type, destructor).
- Modify: `PlatoVision/main.cpp`:
  - pass the source into the calibrator;
  - the `N`/`n` key calls `startNewMatch()` and prints `Match <k> of this run ended; its folder is written when PlatoVision closes.`;
  - call `setEndReason` after the display loop.
- Modify: `PlatoVision/VideoReplay.cpp`. `replayRecording` passes `"replay recording=<file name>"` and calls `setEndReason("replay-finished")`.
- Test: `tests/MatchLogTests.cpp`, added to `platovision_tests` in `CMakeLists.txt`.

**Interfaces:**
- Produces, in `LivePhysicsCalibrator`:
  - `explicit LivePhysicsCalibrator(std::filesystem::path output, std::string source = "live");`
  - `void startNewMatch() noexcept;` which any thread may call.
  - `void setEndReason(std::string reason);`
- `matches.csv` has the header `capture_time_s,local_time,event,detail`.
  - `local_time` is local `YYYY-MM-DDTHH:MM:SS`.
  - `event` is one of `start`, `boundary` or `end`.
  - `start` is written at the first observed frame, and its detail is the source string.
  - `boundary` is stamped with the next observed frame's time, and its detail is `key N`.
  - `end` is written by the destructor only if `start` was written, stamped with the last observed time. Its detail is the reason, or `unknown`.
- Source strings are `live`, `live recording=<file name>` and `replay recording=<file name>`.
- End reasons from main:
  - `user`: Esc or the window was closed.
  - `stream-lost`: capture failed.
  - `stream-ended`: capture finished without an error.
  - `analysis-failed`.

- [ ] **Step 1: Write the failing tests.** In `tests/MatchLogTests.cpp`, drive the calibrator like `recorder_logs_why_a_shot_was_not_recorded` does.
  - `match_marks_record_start_boundary_and_end`: source `"live recording=a.mp4"`, frames at t=0…0.5, `startNewMatch()` after t=0.2, then `setEndReason("user")`. Expect 4 lines:
    - the header;
    - `start` at 0.000 with detail `live recording=a.mp4`;
    - `boundary` at the first frame after the call, detail `key N`;
    - `end` at 0.500, detail `user`.
  - `match_end_without_reason_is_unknown`: expect the last row's detail to be `unknown`.
  - `no_match_marks_without_frames`: no `matches.csv` exists.
- [ ] **Step 2: Run and check it fails.** `cmake --build build --config Release --target platovision_tests` gives a compile error (no such constructor or member). That is the expected RED.
- [ ] **Step 3: Implement.**
  - The worker queue becomes `std::deque<std::variant<Shot, MotionRecord, MatchMark>>`, with `struct MatchMark { double time; std::string event, detail; };` in `MotionLog.h`. `MotionRecord` is defined in Task 2; declare it empty here.
  - Marks are pushed without waiting, so they never block the analysis thread.
  - The worker appends each mark to `matches.csv`. It writes the header when the file is new and flushes after every row.
  - `startNewMatch` sets a `std::atomic<bool>` that `observe` exchanges.
- [ ] **Step 4: Run and check it passes.** `build/Release/platovision_tests.exe` reports all passed. Build MSBuild Release x64 too.
- [ ] **Step 5: Commit.** `Write match start, boundary and end marks per session`.

### Task 2: Every cue motion in `motions.csv`

**Files:**
- Modify: `PlatoVision/MotionLog.h/.cpp` (record, accumulator, writer).
- Modify: `PlatoVision/LivePhysicsCalibrator.cpp` (feed the accumulator in `observe`, set reasons, worker writes and fills outcomes).
- Test: `tests/MatchLogTests.cpp`.

**Interfaces:**
- Produces, in `MotionLog.h`:
  - `struct MotionRecord { int id; double start, end; std::optional<double> aimDegrees, aimAge; std::optional<float> power; std::optional<cv::Point2f> spin; std::string spinSource; std::optional<double> dialAge, predictedAge; float radius; bool recorded; std::string outcome; std::vector<PredictedEvent> predicted; std::vector<MotionSample> path; std::vector<ObservedWall> walls; };`
  - `struct PredictedEvent { std::string path; int order; std::string kind; int wall; cv::Point2f point; };`
    - `path` is `cue` or `object`;
    - `kind` is `wall`, `ball`, `pocket` or `rest`;
    - `wall` is `wallIndex` 0–3, or -1.
  - `struct ObservedWall { int order; int wall; double time; cv::Point2f point; };`
  - `void writeMotion(std::ostream& out, const MotionRecord& record);`
- `motions.csv` starts with the line `plato-motions-v1`. Row types:
  - `motion,id,start_s,end_s,radius_px,aim_deg,aim_age_s,power,spin_x,spin_y,spin_source,dial_age_s,predicted_age_s,outcome`. An empty field means unknown. Commas inside `outcome` become `;`.
  - `predicted,id,path,order,kind,wall,x,y`
  - `point,id,time_s,x,y`
  - `wall,id,order,wall,time_s,x,y`
- **Segmentation.**
  - A motion starts at the first frame with `motion.moving`.
  - It ends when the cue has been still for ≥ 0.30 s and no shot is active, at `interrupt()`, or at destruction.
  - `end` is the last moving time.
  - A point is added when the cue has moved more than 0.04 radius since the last point, up to 2000 points.
  - A wall is added when `motion.contact` has `wallIndex` ≥ 0 and a later time than the previous wall.
- **Values at start.**
  - Aim: the last aim with `valid && confidence >= 0.70`, as `atan2(y, x)` in degrees normalized to [0, 360), with its age.
  - Power: the last power read, if no older than `powerFreshSeconds`.
  - Spin: `stableTip`, if no older than `dialFreshSeconds`, with source `dial`. Otherwise the field is empty and `dialAge` comes from `lastConfirmedDial`.
  - When a `Shot` is created from this motion, the shot's power, spin and key replace these and `recorded = true`. A key gives `spinSource = "key"`, with x from `keypadSideSpin` and y empty.
- **Outcome.**
  - Not recorded: the text of the `not recorded; …` event logged during the motion. If none was logged: `not recorded; no aim was confirmed at rest before the motion`.
  - Recorded: the worker remembers the result of each shot it popped (`saved N` or `not saved; …`, keyed by launch time) and uses the one whose launch time is in [start − 1.0, end]. If none matches: `recorded; outcome not found`.
  - A motion is enqueued only after its shot was finished, so the shot is always popped first.

- [ ] **Step 1: Write the failing tests.**
  - `motion_without_aim_is_logged_with_reason`: reuse the setup of `recorder_logs_why_a_shot_was_not_recorded`. Expect one `motion` row with:
    - empty aim, power and spin, which mean unknown;
    - outcome containing `not recorded; the cue moved without a guide line`;
    - at least 3 `point` rows.
  - `saved_shot_motion_links_to_shot_number`: reuse the `chargeAfterStroke` scene with launch 0.40. Expect:
    - outcome `saved 1`;
    - power 0.65;
    - one `wall` row with wall 1, the right rail;
    - aim_deg within 0.01 of `atan2(-150, 900)` normalized, which is 350.54°.
  - `motion_ends_at_interrupt`: a 0.3 s gap mid-motion closes the record. Expect `end_s` to be the last moving time before the gap.
- [ ] **Step 2: Run and check RED.** The tests fail because `motions.csv` is missing.
- [ ] **Step 3: Implement.** Write a `MotionLog` accumulator class in `MotionLog.cpp`:
  - `void observe(double t, cv::Point2f p, const TimedCueMotion& m, float radius, bool shotActive)`
  - `std::optional<MotionRecord> takeFinished()`
  - `void interrupt()`

  The calibrator owns it, sets the start values and reasons, and enqueues finished records.
- [ ] **Step 4: Run and check GREEN.** Run all tests, then MSBuild Release x64.
- [ ] **Step 5: Commit.** `Log every cue motion with its spin, charge, aim and path`.

### Task 3: Frozen prediction and the live timing check

**Files:**
- Modify: `PlatoVision/LivePhysicsCalibrator.h/.cpp` (`notePrediction`).
- Modify: `PlatoVision/TrajectoryPipeline.cpp`. After `predictCue`, when `calibration_ && mediaTime`, call `calibration_->notePrediction(seconds, prediction)`.
- Test: `tests/MatchLogTests.cpp`.

**Interfaces:**
- Produces: `void notePrediction(double timestamp, const PhysicsResult& prediction);`, called on the analysis thread only.
  - Only valid predictions are kept. The stored events are reused without reallocating.
  - Cue path: one event per segment end, up to and including the 3rd wall or the first ball or pocket.
  - Object path: up to its first 3 events.
  - Wall index comes from `contactNormal` through `wallIndex`.
  - At motion start, the events are copied into the record with `predictedAge = start − prediction time`.

- [ ] **Step 1: Write the failing test.** `motion_carries_the_last_prediction`: call `notePrediction` at t=0.25 with a hand-made `PhysicsResult`. Its cue path has two segments: a cushion with normal (−1,0) at (700,960), then a rest. Then run the moving scene. Expect:
  - `predicted,1,cue,1,wall,1,700,960`;
  - `predicted,1,cue,2,rest,-1,…`;
  - `predicted_age_s` ≈ start − 0.25.
- [ ] **Step 2: Run and check RED.**
- [ ] **Step 3: Implement** as in Interfaces.
- [ ] **Step 4: Run and check GREEN.** Run all tests plus ctest `reference_shot_predictions`, whose digest must be unchanged.
- [ ] **Step 5: Measure the live timing.** Run `PlatoVision --replay recordings/2026-12-04_14-51-48.mp4 <scratch>` with the exe from master before Task 1, then with the new exe. Compare wall time per frame. Then run `pipeline_benchmark` on the same file, median and p95 per frame. Write both numbers into the commit message.
- [ ] **Step 6: Commit.** `Freeze the drawn prediction with each motion`.

### Task 4: Kept replays and launcher wiring

**Files:**
- Modify: `tools/Import-Recording.ps1`. When the replay is not used, move its session folders to `live-calibration-data\unused-replays\` instead of deleting `$staging`, then remove the empty staging folder. Print `Kept the live session …; the replay is in unused-replays for comparison.`
- Modify: `tools/Start-LivePhysicsCalibration.ps1`:
  1. Before starting the engine, run `match_logs.py archive` to adopt orphans.
  2. Pass the recording name to the engine with `--record` (it already does).
  3. After the engine exits, if a recording exists, start `build\Release\track_export.exe` (or `x64\Release` when present) on it, hidden, at BelowNormal priority, with stdout to `live-calibration-data\tracks\<recording base>.csv`.
  4. Run the import, then the final worker pass.
  5. Wait for `track_export`, then run `match_logs.py archive --engine-exit $engineResult --engine $enginePath`.
  6. Exit with the engine's code if it is non-zero, otherwise with the worker's code.
  7. Print how long each step took, in seconds.
- Modify: `.gitignore`. Add `/MatchLogs/`.

- [ ] **Step 1:** Make the edits.
- [ ] **Step 2: Verify.** Run `powershell -NoProfile -Command "[ScriptBlock]::Create((Get-Content -Raw tools/Start-LivePhysicsCalibration.ps1)) | Out-Null"` and the same for the import script. Both must parse.
- [ ] **Step 3: Verify for real.** Run `Import-Recording.ps1` on `recordings\2026-12-04_14-51-48.mp4` against a copy of the data directory made with `-Directory`. Pass a `-Replace` session holding more shots than the replay will save, so the replay goes to `unused-replays` and not to deletion.
- [ ] **Step 4: Commit.** `Keep unused replays and archive matches from the launcher`.

### Task 5: Archiver `tools/match_logs.py archive`

**Files:**
- Create: `tools/match_logs.py`, `tools/tests/test_match_logs.py`.
- Modify: `CMakeLists.txt`. Add `add_test(NAME match_logs COMMAND Python3::Interpreter -I -m unittest discover -s ${CMAKE_CURRENT_SOURCE_DIR}/tools/tests -p test_match_logs.py)` inside the existing Python3 block, which needs only the interpreter.

**Interfaces:**
- Produces, consumed by Task 6:
  - `FORMAT = "matchlogs-v1"`
  - `read_session(path: Path) -> Session | None`, which returns None without `matches.csv`. `Session` holds `id`, `dir`, `kind` (`live`/`replay`), `recording`, `marks`, `shots: dict[int, float]` (field 13 of the `shot` line), `motions: list[Motion]` and `events`.
  - `split_matches(session: Session) -> list[MatchRange]`, where `MatchRange` holds `start_s`, `end_s`, `start_local`, `end_local`, `complete: bool` and `reason: str`.
  - `next_number(out: Path) -> int`
  - `link_shots(live: dict[int, float], replay: dict[int, float], tolerance=0.10) -> list[tuple[int | None, int | None, float]]`
  - `content_hash(files: dict[str, bytes]) -> str`. Paths are relative with `/`. The hash excludes `match.json` and `الفيديو.*`.
  - `archive(data: Path, out: Path, engine_exit: int | None = None, engine: Path | None = None) -> list[Path]`
- **Complete** means the `end` detail is `user` or `replay-finished` and `engine_exit` is 0 or None. Otherwise the match is incomplete, with an Arabic reason:
  - no `end`: «أُغلق البرنامج قبل حفظ نهاية المباراة»;
  - `stream-lost`: «انقطع البث»;
  - and so on for the other reasons.
- **Status rules.**
  - «مقاسة بالكامل»: saved (live or replay) with power and spin known.
  - «مقاسة جزئيًا»: saved with something unknown, and the reason lists what.
  - «تعذّر قياسها»: not saved in either run, and the reason is the outcome text.
  - «قيد الاكتمال»: not saved, the match is incomplete, and a recording exists without a replay.
- **`no_profile_passed`.** List every failed stage from `report.json` `stages`: number, reason, and the numeric fields. Map each reason string to its threshold by reading `score_stage` in `tools/live_physics_calibration.py`. Add the line «التقرير يغطي كل البيانات حتى هذا القيم».
- **Tracks.** If `<data>\tracks\<recording base>.csv` exists, each `shot` row whose `launch_s` falls inside the match goes into the match's `مسارات\tracks.csv`, together with that shot's `ball`, `pos` and `end` rows. Otherwise the summary says «مسارات الكرات المستهدفة: غير متاحة» and gives the reason.
- **Coverage.** `<engine> --coverage <data>` stdout goes to `معايرة\coverage.txt`. Without an engine, write «غير متاح: لم يُعطَ مسار البرنامج».

- [ ] **Step 1: Write the failing tests.** In `test_match_logs.py`, build synthetic `live-calibration-data` trees in a `tempfile.TemporaryDirectory`, using small helper writers for `matches.csv`, `motions.csv`, `N.csv` (two lines are enough: `plato-live-v1` and a `shot` line with the launch time in field 13) and `events.csv`.
  - `test_two_matches_then_restart_numbers_1_2_3`:
    - session A has start 0, boundary 60, end 120 `user`, with shots at 10 and 70;
    - the first archive creates folders 0001 and 0002, each holding one shot file;
    - then session B is added (start 0, end 50) and a second archive creates 0003;
    - each folder has `ملخص-القيم.txt`, and each ZIP exists and excludes the video.
  - `test_replay_shots_split_and_linked`: a replay session with the same recording name has shots at 10.005, 70.0 and 95.0. Expect:
    - match 1 links live 1 to replay 1;
    - match 2 lists replay-only shots and gives each one's reason from the live `motions.csv` outcome.
  - `test_session_without_end_is_incomplete_and_archived_once`: `match.json` status is `incomplete`, the summary contains «غير مكتمل», and a second `archive` creates nothing.
  - `test_live_only_match_says_no_replay`: the summary contains «لا يوجد تسجيل».
  - `test_old_sessions_are_ignored`: a session without `matches.csv` gives no folder.
  - `test_unused_replay_is_compared`: the replay is under `unused-replays/` and is still linked.
  - `test_status_counts_sum_to_motions`: 3 motions (saved with all values, saved with no spin, not recorded) give 1, 1 and 1 across the first three statuses.
  - `test_missing_values_read_unknown`: the summary shows «غير معروف» for an empty power field.
- [ ] **Step 2: Run and check RED.** Run `python -I -m unittest discover -s tools/tests -p test_match_logs.py`. Expected: ImportError, because there is no `match_logs`.
- [ ] **Step 3: Implement** `tools/match_logs.py`.
  - Slices keep each file's header.
  - Build the folder as `.قيم-NNNN.partial`, then rename it, then write the ZIP.
  - At the end, print each folder's full path and its ZIP.
- [ ] **Step 4: Run and check GREEN**, then run `ctest --test-dir build -C Release`.
- [ ] **Step 5: Commit.** `Build a folder, summary and ZIP for each match`.

### Task 6: Analyser `tools/match_logs.py analyse`

**Files:**
- Modify: `tools/match_logs.py`, `tools/tests/test_match_logs.py`.

**Interfaces:**
- Consumes: `content_hash`, `FORMAT`, and the folder layout from Task 5.
- Produces: `analyse(out: Path) -> dict`, with keys `new`, `skipped` and `changed`, each a list of match numbers.
  - Writes `MatchLogs\تحليل\قيم-NNNN.txt` and `.json`, and `MatchLogs\تحليل\الملخص-التراكمي.txt`.
  - The index `MatchLogs\فهرس-التحليل.csv` has columns `match,format,hash,status,analysed_at`.
- `signed_angle_difference(predicted_deg: float, observed_deg: float) -> float` returns a value in (−180, 180].
- **Per contact.**
  - Match predicted and observed cue walls by order.
  - The first order whose wall differs is a «فشل صريح», and later orders are «تعذّرت المقارنة بعد الحدث السابق».
  - The outgoing angle is from the contact point to the next contact, or the last point, for both prediction and observation.
  - Report the signed and absolute error, and the contact point error in px and in radii.
  - Group by power (<0.40, 0.40–0.70, >0.70, «غير معروف») and by side spin (|x|<0.08 none, left, right, «غير معروف»).
- **Object ball, when tracks exist.**
  - Compare the first direction of the predicted object path with the tracked ball nearest the predicted ball contact. That direction runs from the ball's rest position to the point where it is 6 radii away.
  - A shot with no tracked ball moving within 0.5 s of launch is listed as «لم تُطابَق».
- **Coverage map.** Six rail segments (side rails split at the table's mid height) × order 1–3. Empty cells are «غير مقاس».

- [ ] **Step 1: Write the failing tests.**
  - `test_shortest_rotation`: `signed_angle_difference(359, 1) == 2` and `signed_angle_difference(1, 359) == -2`.
  - `test_folder_and_zip_count_once`: analyse with both the folder and the ZIP present, then with only the ZIP (folder deleted). The first run gives `new == [1]` and the second `skipped == [1]`, with identical per-match JSON.
  - `test_changed_match_is_reanalysed`: append a row to a sliced `events.csv` inside the folder and rebuild the ZIP. Expect `changed == [1]` and one index row for match 1.
  - `test_completed_match_is_reanalysed`: an `incomplete` match becomes complete with a new hash and is re-analysed.
  - `test_object_first_direction`: a predicted object segment at 30° against a tracked ball moving at 33° gives an error of +3.
  - `test_wrong_wall_is_explicit_failure`: predicted walls 1,2 against observed 1,3. Order 2 is «فشل صريح».
- [ ] **Step 2: Run and check RED.**
- [ ] **Step 3: Implement.**
- [ ] **Step 4: Run and check GREEN**, plus ctest.
- [ ] **Step 5: Commit.** `Analyse new matches once with an index`.

### Task 7: Real end-to-end check and documentation

**Steps 1–3 run on a scratch copy.**

- [ ] **Step 1: Prepare the copy.** Copy `live-calibration-data` to a scratch folder, excluding `superseded`, `unused-replays` and `telemetry`. Run `PlatoVision --replay recordings/2026-12-04_14-51-48.mp4 <copy>` twice, which gives two replay sessions with `matches.csv`. Run `track_export` once.
- [ ] **Step 2: Archive.** Run `python -I tools/match_logs.py archive --data <copy> --out <scratch>\MatchLogs --engine x64\Release\PlatoVision.exe`. Expect two folders numbered 1 and 2. Open both summaries and check by reading them:
  - the counts sum to the motions;
  - the reasons are listed;
  - the `no_profile_passed` lines carry their numbers.
- [ ] **Step 3: Analyse.** Run `analyse` twice. The second run reports nothing new. Delete folder 1, keep its ZIP, and run `analyse` again: nothing new.
- [ ] **Step 4: Document.** Add the section `## Match folders (MatchLogs)` to `tools/LivePhysicsCalibration.md` covering the N key, the folder layout, the statuses, `analyse`, and the measured timing and `track_export` wait.
- [ ] **Step 5: Final check.** Build with CMake and MSBuild, then run `ctest`, which must be all green.
- [ ] **Step 6: Commit.** `Document match folders`.
