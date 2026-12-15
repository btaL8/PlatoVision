"""Tests for tools/match_logs.py on synthetic live-calibration-data trees.

    python -I -m unittest discover -s tools/tests -p test_match_logs.py
"""
import json
import math
import shutil
import sys
import tempfile
import unittest
import zipfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import match_logs  # noqa: E402


def write_marks(session, rows):
    lines = ["capture_time_s,local_time,event,detail"]
    lines += [f"{t:.3f},{local},{event},{detail}" for t, local, event, detail in rows]
    (session / "matches.csv").write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_shot(session, number, launch, contacts=0):
    fields = ["shot"] + ["0"] * 12 + [repr(launch), "0"]
    lines = ["plato-live-v1", ",".join(fields)]
    lines += [f"contact,{launch + 0.5 + i},1,0,0,0,0,0,0,0,0,0" for i in range(contacts)]
    (session / f"{number}.csv").write_text("\n".join(lines) + "\n", encoding="utf-8")


def turn(mid, owner="mine"):
    """The turn row MotionLog writes: whose turn the "دورك" badge settled."""
    return f"turn,{mid},{owner},60,0,0"


def motion(mid, start, end, outcome, power="0.6500", spin=("0.2000", "-0.1000"), source="dial", walls=(),
           owner="mine"):
    row = (f"motion,{mid},{start:.4f},{end:.4f},16.00,350.5400,0.3100,{power},{spin[0]},{spin[1]},"
           f"{source},,0.3000,{outcome}")
    lines = [row, f"predicted,{mid},cue,1,wall,1,700.00,960.00", f"point,{mid},{start:.4f},540.00,1000.00"]
    lines += [f"wall,{mid},{i + 1},{w},{start + 0.2 * (i + 1):.4f},700.00,960.00" for i, w in enumerate(walls)]
    if owner:
        lines.append(turn(mid, owner))
    return lines


def write_motions(session, blocks):
    lines = ["plato-motions-v1"]
    for block in blocks:
        lines += block
    (session / "motions.csv").write_text("\n".join(lines) + "\n", encoding="utf-8")


def write_events(session, rows):
    lines = ["capture_time_s,event"] + [f"{t:.3f},{text}" for t, text in rows]
    (session / "events.csv").write_text("\n".join(lines) + "\n", encoding="utf-8")


class Tree:
    """A live-calibration-data directory with a recordings folder next to it."""

    def __init__(self):
        self.root = Path(tempfile.mkdtemp(prefix="matchlogs-test-"))
        self.data = self.root / "live-calibration-data"
        self.out = self.root / "MatchLogs"
        (self.data / "sessions").mkdir(parents=True)
        (self.root / "recordings").mkdir()

    def session(self, name, where="sessions"):
        path = self.data / where / name
        path.mkdir(parents=True)
        return path

    def recording(self, name):
        (self.root / "recordings" / name).write_bytes(b"video bytes")

    def close(self):
        shutil.rmtree(self.root, ignore_errors=True)


class ArchiveTests(unittest.TestCase):
    def setUp(self):
        self.tree = Tree()

    def tearDown(self):
        self.tree.close()

    def two_match_session(self):
        live = self.tree.session("1800000000000001-1")
        write_marks(live, [(0, "2026-12-05T10:00:00", "start", "live recording=r1.mp4"),
                           (60, "2026-12-05T10:01:00", "boundary", "key N"),
                           (120, "2026-12-05T10:02:00", "end", "user")])
        write_shot(live, 1, 10.0, contacts=2)
        write_shot(live, 2, 70.0, contacts=1)
        write_motions(live, [motion(1, 9.9, 11.0, "saved 1", walls=(1, 2)),
                             motion(2, 30.0, 31.0, "not recorded; the cue moved without a guide line confirmed "
                                    "at rest (expected when it is not your shot)", power="", spin=("", ""),
                                    source=""),
                             motion(3, 69.9, 71.0, "saved 2", walls=(1,))])
        write_events(live, [(30.0, "not recorded; the cue moved without a guide line confirmed at rest")])
        self.tree.recording("r1.mp4")
        return live

    def test_two_matches_then_restart_numbers_1_2_3(self):
        self.two_match_session()
        made = match_logs.archive(self.tree.data, self.tree.out)
        self.assertEqual([p.name for p in made], ["قيم-0001", "قيم-0002"])
        first = self.tree.out / "قيم-0001"
        self.assertTrue((first / "ملخص-القيم.txt").exists())
        live_files = sorted(p.name for p in (first / "مباشر" / "1800000000000001-1").iterdir())
        self.assertIn("1.csv", live_files)
        self.assertNotIn("2.csv", live_files)
        self.assertTrue((self.tree.out / "قيم-0002" / "مباشر" / "1800000000000001-1" / "2.csv").exists())
        with zipfile.ZipFile(self.tree.out / "قيم-0001.zip") as archive:
            names = archive.namelist()
        self.assertIn("قيم-0001/ملخص-القيم.txt", names)
        self.assertFalse(any("الفيديو" in n for n in names))
        self.assertTrue(any((first).glob("الفيديو.*")))

        # A restart: a new session, archived by a new call.
        again = self.tree.session("1800000000000002-2")
        write_marks(again, [(0, "2026-12-05T11:00:00", "start", "live"),
                            (50, "2026-12-05T11:00:50", "end", "user")])
        write_motions(again, [])
        made = match_logs.archive(self.tree.data, self.tree.out)
        self.assertEqual([p.name for p in made], ["قيم-0003"])
        self.assertEqual(match_logs.archive(self.tree.data, self.tree.out), [])

    def test_replay_shots_split_and_linked(self):
        self.two_match_session()
        replay = self.tree.session("1800000000000009-9")
        write_marks(replay, [(0, "2026-12-05T10:03:00", "start", "replay recording=r1.mp4"),
                             (120, "2026-12-05T10:05:00", "end", "replay-finished")])
        write_shot(replay, 1, 10.005, contacts=1)
        write_shot(replay, 2, 70.0, contacts=1)
        write_shot(replay, 3, 95.0, contacts=1)
        write_motions(replay, [motion(1, 9.9, 11.0, "saved 1"), motion(2, 69.9, 71.0, "saved 2"),
                               motion(3, 94.9, 96.0, "saved 3")])
        write_motions(self.tree.data / "sessions" / "1800000000000001-1",
                      [motion(1, 9.9, 11.0, "saved 1", walls=(1, 2)), motion(3, 69.9, 71.0, "saved 2"),
                       motion(4, 94.9, 96.0, "not recorded; the aim was confirmed more than 0.38 s before "
                              "the motion and neither the charge bar nor the spin dial was read")])
        match_logs.archive(self.tree.data, self.tree.out)
        one = json.loads((self.tree.out / "قيم-0001" / "match.json").read_text(encoding="utf-8"))
        self.assertEqual(one["links"], [{"live": 1, "replay": 1, "launch_s": 10.0}])
        two = json.loads((self.tree.out / "قيم-0002" / "match.json").read_text(encoding="utf-8"))
        self.assertEqual([(l["live"], l["replay"]) for l in two["links"]], [(2, 2), (None, 3)])
        summary = (self.tree.out / "قيم-0002" / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("ضربة الإعادة 3", summary)
        self.assertIn("0.38", summary)
        replay_files = sorted(p.name for p in (self.tree.out / "قيم-0002" / "إعادة" / "1800000000000009-9").iterdir())
        self.assertEqual([n for n in replay_files if n[0].isdigit()], ["2.csv", "3.csv"])
        # Live 1 saw two rails, the replay one: the difference is reported.
        summary_one = (self.tree.out / "قيم-0001" / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("المباشر رصد 2 ارتداد والإعادة 1", summary_one)

    def test_session_without_end_is_incomplete_and_archived_once(self):
        live = self.tree.session("1800000000000003-3")
        write_marks(live, [(0, "2026-12-05T12:00:00", "start", "live")])
        write_shot(live, 1, 5.0)
        write_motions(live, [motion(1, 4.9, 6.0, "saved 1")])
        made = match_logs.archive(self.tree.data, self.tree.out)
        self.assertEqual(len(made), 1)
        info = json.loads((made[0] / "match.json").read_text(encoding="utf-8"))
        self.assertEqual(info["status"], "incomplete")
        summary = (made[0] / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("غير مكتمل", summary)
        self.assertIn("أُغلق البرنامج قبل حفظ نهاية المباراة", summary)
        self.assertTrue((made[0] / "مباشر" / "1800000000000003-3" / "1.csv").exists())
        self.assertEqual(match_logs.archive(self.tree.data, self.tree.out), [])

    def test_live_only_match_says_no_replay(self):
        live = self.tree.session("1800000000000004-4")
        write_marks(live, [(0, "2026-12-05T13:00:00", "start", "live"),
                           (40, "2026-12-05T13:00:40", "end", "user")])
        write_motions(live, [motion(1, 4.9, 6.0, "saved 1")])
        write_shot(live, 1, 5.0)
        made = match_logs.archive(self.tree.data, self.tree.out)
        summary = (made[0] / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("لا يوجد تسجيل", summary)
        self.assertIn("مسارات الكرات المستهدفة: غير متاحة", summary)

    def test_old_sessions_are_ignored(self):
        old = self.tree.session("1790000000000000-0")
        write_shot(old, 1, 5.0)
        self.assertEqual(match_logs.archive(self.tree.data, self.tree.out), [])

    def test_unused_replay_is_compared(self):
        self.two_match_session()
        replay = self.tree.session("1800000000000009-9", where="unused-replays")
        write_marks(replay, [(0, "2026-12-05T10:03:00", "start", "replay recording=r1.mp4"),
                             (120, "2026-12-05T10:05:00", "end", "replay-finished")])
        write_shot(replay, 1, 10.0)
        write_motions(replay, [motion(1, 9.9, 11.0, "saved 1"),
                               motion(2, 69.9, 71.0, "not saved; fewer than three track samples")])
        match_logs.archive(self.tree.data, self.tree.out)
        two = json.loads((self.tree.out / "قيم-0002" / "match.json").read_text(encoding="utf-8"))
        self.assertEqual(two["replay"]["location"], "unused-replays")
        self.assertEqual([(l["live"], l["replay"]) for l in two["links"]], [(2, None)])
        summary = (self.tree.out / "قيم-0002" / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("الضربة المباشرة 2", summary)
        self.assertIn("أقل من ثلاث عينات تتبع", summary)

    def test_status_counts_sum_to_motions(self):
        live = self.tree.session("1800000000000005-5")
        write_marks(live, [(0, "2026-12-05T14:00:00", "start", "live"),
                           (40, "2026-12-05T14:00:40", "end", "user")])
        write_shot(live, 1, 5.0)
        write_shot(live, 2, 15.0)
        write_motions(live, [motion(1, 4.9, 6.0, "saved 1"),
                             motion(2, 14.9, 16.0, "saved 2", spin=("", ""), source=""),
                             motion(3, 24.9, 26.0, "not recorded; no aim was confirmed at rest before the motion",
                                    power="", spin=("", ""), source="")])
        made = match_logs.archive(self.tree.data, self.tree.out)
        info = json.loads((made[0] / "match.json").read_text(encoding="utf-8"))
        self.assertEqual(info["statuses"], {"مقاسة بالكامل": 1, "مقاسة جزئيًا": 1, "تعذّر قياسها": 1,
                                            "قيد الاكتمال": 0})
        self.assertEqual(sum(info["statuses"].values()), info["motions"])

    def test_missing_values_read_unknown(self):
        live = self.tree.session("1800000000000006-6")
        write_marks(live, [(0, "2026-12-05T15:00:00", "start", "live"),
                           (40, "2026-12-05T15:00:40", "end", "user")])
        write_shot(live, 1, 5.0)
        write_motions(live, [motion(1, 4.9, 6.0, "saved 1", power="")])
        made = match_logs.archive(self.tree.data, self.tree.out)
        summary = (made[0] / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("القوة: غير معروف", summary)

    def test_predicted_path_names_balls_and_pockets(self):
        live = self.tree.session("1800000000000016-16")
        write_marks(live, [(0, "2026-12-05T15:00:00", "start", "live"),
                           (40, "2026-12-05T15:00:40", "end", "user")])
        block = motion(1, 4.9, 6.0, "not recorded; no aim was confirmed at rest before the motion")
        block.insert(2, "predicted,1,cue,2,ball,-1,650.00,900.00")
        block.insert(1, "predicted,1,cue,0,start,-1,540.00,1000.00")
        write_motions(live, [block])
        made = match_logs.archive(self.tree.data, self.tree.out)
        summary = (made[0] / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("التوقع المرسوم: يمين ← كرة (قبل الحركة", summary)

    def test_interrupted_match_with_recording_waits_for_replay(self):
        live = self.tree.session("1800000000000007-7")
        write_marks(live, [(0, "2026-12-05T16:00:00", "start", "live recording=r7.mp4")])
        write_motions(live, [motion(1, 4.9, 6.0, "not recorded; no aim was confirmed at rest before the motion",
                                    power="", spin=("", ""), source="")])
        self.tree.recording("r7.mp4")
        made = match_logs.archive(self.tree.data, self.tree.out)
        info = json.loads((made[0] / "match.json").read_text(encoding="utf-8"))
        self.assertEqual(info["statuses"]["قيد الاكتمال"], 1)

    def test_late_replay_completes_match(self):
        self.test_interrupted_match_with_recording_waits_for_replay()
        replay = self.tree.session("1800000000000008-8")
        write_marks(replay, [(0, "2026-12-05T16:10:00", "start", "replay recording=r7.mp4"),
                             (30, "2026-12-05T16:11:00", "end", "replay-finished")])
        write_shot(replay, 1, 5.0)
        write_motions(replay, [motion(1, 4.9, 6.0, "saved 1")])
        made = match_logs.archive(self.tree.data, self.tree.out)
        self.assertEqual([p.name for p in made], ["قيم-0001"])
        info = json.loads((made[0] / "match.json").read_text(encoding="utf-8"))
        self.assertEqual(info["statuses"]["قيد الاكتمال"], 0)
        self.assertEqual(info["replay"]["session"], "1800000000000008-8")
        self.assertEqual(match_logs.archive(self.tree.data, self.tree.out), [])

    def test_tracks_finished_after_the_archive_are_added_to_the_match(self):
        self.test_late_replay_completes_match()
        tracks = self.tree.data / "tracks"
        tracks.mkdir()
        (tracks / "r7.csv").write_text("kind,values...\nshot,1,5.0,190,638,698,1360,20.4\n", encoding="utf-8")
        made = match_logs.archive(self.tree.data, self.tree.out)
        self.assertEqual([p.name for p in made], ["قيم-0001"])
        self.assertTrue((made[0] / "مسارات" / "tracks.csv").exists())
        self.assertEqual(match_logs.archive(self.tree.data, self.tree.out), [])


class AnalyseTests(unittest.TestCase):
    def setUp(self):
        self.tree = Tree()

    def tearDown(self):
        self.tree.close()

    def one_match(self, blocks, shots=((1, 5.0),), recording=None, end=True):
        live = self.tree.session("1800000000000011-1")
        detail = f"live recording={recording}" if recording else "live"
        marks = [(0, "2026-12-05T10:00:00", "start", detail)]
        if end:
            marks.append((40, "2026-12-05T10:00:40", "end", "user"))
        write_marks(live, marks)
        for n, t in shots:
            write_shot(live, n, t)
        write_motions(live, blocks)
        if recording:
            self.tree.recording(recording)
        return match_logs.archive(self.tree.data, self.tree.out)

    def test_shortest_rotation(self):
        self.assertAlmostEqual(match_logs.signed_angle_difference(359, 1), 2)
        self.assertAlmostEqual(match_logs.signed_angle_difference(1, 359), -2)
        self.assertAlmostEqual(match_logs.signed_angle_difference(10, 10), 0)

    def test_folder_and_zip_count_once(self):
        self.one_match([motion(1, 4.9, 6.0, "saved 1", walls=(1,))])
        found = match_logs.discover(self.tree.out)
        self.assertEqual(found[1]["source"], "folder+zip")
        first = match_logs.analyse(self.tree.out)
        self.assertEqual(first["new"], [1])
        from_folder = match_logs.analyse_match(found[1])
        shutil.rmtree(self.tree.out / "قيم-0001")
        found = match_logs.discover(self.tree.out)
        self.assertEqual(found[1]["source"], "zip")
        self.assertEqual(match_logs.analyse_match(found[1]), from_folder)
        second = match_logs.analyse(self.tree.out)
        self.assertEqual(second["skipped"], [1])
        self.assertEqual(second["new"] + second["changed"], [])

    def test_changed_match_is_reanalysed(self):
        made = self.one_match([motion(1, 4.9, 6.0, "saved 1")])
        match_logs.analyse(self.tree.out)
        events = made[0] / "مباشر" / "1800000000000011-1" / "events.csv"
        events.write_text("capture_time_s,event\n5.000,shot 1 kept 1 of 2 contacts; test\n", encoding="utf-8")
        match_logs.write_zip(made[0], self.tree.out / "قيم-0001.zip")
        result = match_logs.analyse(self.tree.out)
        self.assertEqual(result["changed"], [1])
        rows = (self.tree.out / "فهرس-التحليل.csv").read_text(encoding="utf-8").splitlines()
        self.assertEqual(sum(row.startswith("1,") for row in rows), 1)

    def test_completed_match_is_reanalysed(self):
        self.one_match([motion(1, 4.9, 6.0, "not recorded; no aim was confirmed at rest before the motion",
                               power="", spin=("", ""), source="")], shots=(), recording="r9.mp4", end=False)
        self.assertEqual(match_logs.analyse(self.tree.out)["new"], [1])
        replay = self.tree.session("1800000000000012-2")
        write_marks(replay, [(0, "2026-12-05T10:10:00", "start", "replay recording=r9.mp4"),
                             (40, "2026-12-05T10:11:00", "end", "replay-finished")])
        write_shot(replay, 1, 5.0)
        write_motions(replay, [motion(1, 4.9, 6.0, "saved 1")])
        match_logs.archive(self.tree.data, self.tree.out)
        self.assertEqual(match_logs.analyse(self.tree.out)["changed"], [1])

    def test_bends_and_the_way_on_after_the_ball_are_not_rails_of_the_line(self):
        # The line is logged whole: where follow or draw bends it, and the cue
        # ball's way on after the ball. Rails are still counted to the ball.
        text = "plato-motions-v1\n" + "\n".join(motion(1, 4.9, 6.0, "saved 1")[:1] + [
            "predicted,1,cue,0,start,-1,540.00,1000.00",
            "predicted,1,cue,1,wall,1,700.00,960.00",
            "predicted,1,cue,2,bend,-1,650.00,900.00",
            "predicted,1,cue,3,ball,-1,600.00,700.00",
            "predicted,1,after,0,start,-1,600.00,700.00",
            "predicted,1,after,1,wall,0,300.00,700.00"])
        m = match_logs.parse_motions(text)[0]
        self.assertEqual([(p[0], p[2]) for p in m.predicted], [("cue", "start"), ("cue", "wall"), ("cue", "ball")])
        self.assertEqual([(p[0], p[2]) for p in m.drawn], [("cue", "start"), ("cue", "wall"), ("cue", "bend"),
                                                           ("cue", "ball"), ("after", "start"), ("after", "wall")])

    def test_wrong_wall_is_explicit_failure(self):
        # Drawn: right rail, then top. The ball went from the right rail to
        # the bottom one (y 1300, where another player's guide met it).
        block = motion(1, 4.9, 6.0, "saved 1")[:1] + [turn(1)] + [
            "predicted,1,cue,0,start,-1,540.00,1000.00",
            "predicted,1,cue,1,wall,1,700.00,960.00",
            "predicted,1,cue,2,wall,2,600.00,700.00",
            "predicted,1,cue,3,rest,-1,500.00,800.00"]
        block += [f"point,1,{t:.4f},{x:.2f},{y:.2f}"
                  for t, x, y in sampled([(540, 1000), (700, 960), (600, 1300), (560, 1240)])]
        other = motion(2, 20.0, 21.0, "saved 2", owner="other")[:1] + [
            "predicted,2,cue,0,start,-1,500.00,1100.00", "predicted,2,cue,1,wall,3,520.00,1300.00"]
        self.one_match([block, other], shots=((1, 5.0), (2, 20.1)))
        result = match_logs.analyse_match(match_logs.discover(self.tree.out)[1])
        contacts = result["contacts"]
        self.assertEqual([c["order"] for c in contacts], [1, 2])
        self.assertEqual(contacts[0]["status"], "مقارن")
        self.assertEqual(contacts[1]["status"], "فشل صريح")

    def test_only_the_owners_confirmed_shots_are_analysed(self):
        # The "دورك" badge settled motion 1 as the owner's. Motion 2 was
        # another player's, 3 unsettled (the badge unclear in the second
        # before it) and 4 logged before the turn was read: none is compared.
        # Every motion's ball came off the right rail (x 700).
        rolled = [f"point,1,{t:.4f},{x:.2f},{y:.2f}" for t, x, y in
                  sampled([(540, 1000), (700, 960), (560, 900)], start=2.0)]
        blocks = [motion(1, 2.0, 3.0, "saved 1", walls=(1,)) + rolled,
                  motion(2, 10.0, 11.0, "saved 2", walls=(1,), owner="other"),
                  motion(3, 20.0, 21.0, "saved 3", walls=(1,), owner="unsettled"),
                  motion(4, 30.0, 31.0, "saved 4", walls=(1,), owner=None)]
        self.one_match(blocks, shots=((1, 2.1), (2, 10.1), (3, 20.1), (4, 30.1)))
        result = match_logs.analyse_match(match_logs.discover(self.tree.out)[1])
        self.assertEqual([c["motion"] for c in result["contacts"]], [1])
        self.assertEqual(result["turns"], {"mine": 1, "other": 1, "unsettled": 1, "untagged": 1})
        self.assertEqual(sum(sum(orders.values()) for orders in result["coverage"].values()), 1)
        text = match_logs.report_text([result], "title")
        self.assertIn("ضرباتك المؤكدة بشارة «دورك»: 1 من 4 حركة", text)
        self.assertIn("لاعب آخر 1، غير محسومة 1، بلا قراءة للدور 1", text)
        summary = (self.tree.out / "قيم-0001" / "ملخص-القيم.txt").read_text(encoding="utf-8-sig")
        self.assertIn("الدور: ضربتك (شارة «دورك» مؤكدة)", summary)
        self.assertIn("الدور: لاعب آخر — مستبعدة من التحليل", summary)
        self.assertIn("الدور: غير محسوم — مستبعدة من التحليل", summary)
        self.assertIn("الدور: لا توجد قراءة للدور — مستبعدة من التحليل", summary)

    def test_failures_name_the_match_and_its_motion_number(self):
        # Session motions 5 and 6 are this match's first and second.
        first = motion(5, 2.0, 3.0, "not recorded; no aim was confirmed at rest before the motion")
        second = motion(6, 4.9, 6.0, "saved 1")[:1] + [turn(6)] + [
            "predicted,6,cue,0,start,-1,540.00,1000.00",
            "predicted,6,cue,1,wall,1,700.00,960.00",
            "point,6,4.9000,540.00,1000.00",
            "wall,6,1,3,5.1000,600.00,1300.00"]
        self.one_match([first, second])
        result = match_logs.analyse_match(match_logs.discover(self.tree.out)[1])
        text = match_logs.report_text([result], "title")
        self.assertIn("فشل صريح: قيم-0001، الحركة 2 الارتداد 1", text)

    def test_object_first_direction(self):
        block = motion(1, 4.9, 6.0, "saved 1")[:1] + [turn(1)] + [
            "predicted,1,cue,0,start,-1,100.00,100.00",
            "predicted,1,cue,1,ball,-1,300.00,100.00",
            "predicted,1,object,0,start,-1,340.00,100.00",
            f"predicted,1,object,1,wall,1,{340 + 200 * math.cos(math.radians(30)):.2f},"
            f"{100 + 200 * math.sin(math.radians(30)):.2f}",
            "point,1,4.9000,100.00,100.00"]
        self.one_match([block], recording="r10.mp4")
        tracks = self.tree.data / "tracks"
        tracks.mkdir()
        angle = math.radians(33)
        rows = ["kind,values...", "shot,1,5.000,0,0,600,1200,20.0,0.6,0,0,0",
                "ball,1,0,0,340.0,100.0,1,1,1", "ball,1,9,1,100.0,100.0,1,1,1"]
        rows += [f"pos,1,0,{5.0 + 0.02 * k:.3f},{340 + 15 * k * math.cos(angle):.3f},"
                 f"{100 + 15 * k * math.sin(angle):.3f},h" for k in range(12)]
        (tracks / "r10.csv").write_text("\n".join(rows) + "\n", encoding="utf-8")
        shutil.rmtree(self.tree.out)
        match_logs.archive(self.tree.data, self.tree.out)
        result = match_logs.analyse_match(match_logs.discover(self.tree.out)[1])
        self.assertEqual(len(result["objects"]), 1)
        self.assertAlmostEqual(result["objects"][0]["error_deg"], 3.0, places=1)


    def object_scene(self, start, end, launch, step):
        """A predicted hit on the ball at (340, 100); track_export moves it `step` px per frame."""
        block = motion(1, start, end, "saved 1")[:1] + [turn(1)] + [
            "predicted,1,cue,0,start,-1,100.00,100.00",
            "predicted,1,cue,1,ball,-1,300.00,100.00",
            "predicted,1,object,0,start,-1,340.00,100.00",
            "predicted,1,object,1,wall,1,540.00,100.00",
            f"point,1,{start:.4f},100.00,100.00"]
        self.one_match([block], recording="r11.mp4")
        tracks = self.tree.data / "tracks"
        tracks.mkdir()
        rows = ["kind,values...", f"shot,1,{launch:.3f},0,0,600,1200,20.0,0.6,0,0,0",
                "ball,1,0,0,340.0,100.0,1,1,1", "ball,1,9,1,100.0,100.0,1,1,1"]
        rows += [f"pos,1,0,{launch + 0.02 * k:.3f},{340 + step * k:.3f},100.000,h" for k in range(12)]
        (tracks / "r11.csv").write_text("\n".join(rows) + "\n", encoding="utf-8")
        shutil.rmtree(self.tree.out)
        match_logs.archive(self.tree.data, self.tree.out)
        return match_logs.analyse_match(match_logs.discover(self.tree.out)[1])["objects"]

    def test_object_ball_that_stays_is_an_explicit_failure(self):
        objects = self.object_scene(4.9, 6.0, 5.0, 0.0)
        self.assertEqual(len(objects), 1)
        self.assertEqual(objects[0]["status"], match_logs.WRONG)
        self.assertIn("لم تتحرك", objects[0]["reason"])

    def test_object_pairs_only_with_a_shot_launched_in_the_motion(self):
        # The track's shot started 0.8 s before this motion: another motion's.
        objects = self.object_scene(6.2, 6.6, 5.4, 15.0)
        self.assertEqual(len(objects), 1)
        self.assertNotEqual(objects[0]["status"], match_logs.COMPARED)


def sampled(corners, step=15.0, start=4.9, dt=0.02):
    """Samples every `step` px along a polyline, as the tracker logs a rolling ball."""
    points, t = [], start
    for (x0, y0), (x1, y1) in zip(corners, corners[1:]):
        length = math.hypot(x1 - x0, y1 - y0)
        n = max(1, int(length // step))
        for k in range(n):
            points.append((t, x0 + (x1 - x0) * k / n, y0 + (y1 - y0) * k / n))
            t += dt
    points.append((t, *corners[-1]))
    return points


def path_motion(mid, predicted, corners, walls=(), power="0.6500", spin=("0.0100", "0.0000")):
    """A motion whose cue ball rolls through `corners`; predicted rows are (kind, wall, x, y) from the start."""
    points = sampled(corners)
    lines = [f"motion,{mid},{points[0][0]:.4f},{points[-1][0]:.4f},20.00,350.5400,0.3100,{power},{spin[0]},"
             f"{spin[1]},dial,,0.3000,saved 1", turn(mid)]
    lines += [f"predicted,{mid},cue,{k},{kind},{wall},{x:.2f},{y:.2f}"
              for k, (kind, wall, x, y) in enumerate(predicted)]
    lines += [f"point,{mid},{t:.4f},{x:.2f},{y:.2f}" for t, x, y in points]
    lines += [f"wall,{mid},{k + 1},{w},{points[0][0] + 0.1 * (k + 1):.4f},{x:.2f},{y:.2f}"
              for k, (w, x, y) in enumerate(walls)]
    return lines


# Ball-centre lines of the rails in these scenes: left x 100, right x 900,
# top y 200, bottom y 1800.
RAILS = [("wall", 0, 100.0, 900.0), ("wall", 1, 900.0, 900.0), ("wall", 2, 500.0, 200.0),
         ("wall", 3, 500.0, 1800.0)]


def analysed(blocks):
    motions = match_logs.parse_motions("\n".join(["plato-motions-v1"] + [row for b in blocks for row in b]))
    lines = match_logs.cushion_lines(motions + match_logs.parse_motions(
        "\n".join(["plato-motions-v1", "motion,99,0,1,20,0,0,,,,,,,x"]
                  + [f"predicted,99,cue,{k + 1},{kind},{w},{x},{y}" for k, (kind, w, x, y) in enumerate(RAILS)])))
    return {m.id: match_logs.compare_cue(m, 20.0, lines) for m in motions}


class CuePathTests(unittest.TestCase):
    def test_exit_is_measured_before_a_ball_contact(self):
        # Rail at (100, 800), then the cue reaches a ball at (500, 600) and
        # turns off toward (560, 700). The exit is the leg before the ball:
        # from the rail to where the cue stopped is 14 degrees off it.
        block = path_motion(1, [("start", -1, 300, 1000), ("wall", 0, 100, 800), ("ball", -1, 500, 600)],
                            [(300, 1000), (100, 800), (500, 600), (560, 700)], walls=[(0, 100, 800)])
        rows = analysed([block])[1]
        self.assertEqual(rows[0]["status"], match_logs.COMPARED)
        self.assertLess(rows[0]["abs_error_deg"], 0.5)
        self.assertLess(rows[0]["point_px"], 2.0)

    def test_rail_the_tracker_missed_is_still_compared(self):
        # The live tracker logged no contact (frames skipped near the rail);
        # the measured path still turns at the rail.
        block = path_motion(1, [("start", -1, 300, 1000), ("wall", 0, 100, 800), ("ball", -1, 500, 600)],
                            [(300, 1000), (100, 800), (500, 600), (560, 700)])
        rows = analysed([block])[1]
        self.assertEqual(rows[0]["status"], match_logs.COMPARED)
        self.assertEqual(rows[0]["observed_wall"], 0)

    def test_four_rails_are_compared(self):
        corners = [(500, 1000), (900, 700), (600, 200), (100, 700), (400, 1800), (600, 1400)]
        predicted = [("start", -1, 500, 1000), ("wall", 1, 900, 700), ("wall", 2, 600, 200),
                     ("wall", 0, 100, 700), ("wall", 3, 400, 1800), ("rest", -1, 600, 1400)]
        rows = analysed([path_motion(1, predicted, corners)])[1]
        self.assertEqual([r["order"] for r in rows], [1, 2, 3, 4])
        self.assertEqual([r["status"] for r in rows], [match_logs.COMPARED] * 4)
        self.assertTrue(all(r["abs_error_deg"] < 0.5 and r["point_px"] < 2.0 for r in rows))

    def test_second_rail_exit_error_is_measured(self):
        # The drawn path leaves the top rail toward (100, 700); the ball went
        # to (100, 760): the second exit is off by the angle between them.
        predicted = [("start", -1, 500, 1000), ("wall", 1, 900, 700), ("wall", 2, 600, 200),
                     ("wall", 0, 100, 700), ("rest", -1, 300, 900)]
        corners = [(500, 1000), (900, 700), (600, 200), (100, 760), (300, 960)]
        rows = analysed([path_motion(1, predicted, corners)])[1]
        expected = match_logs.signed_angle_difference(match_logs.direction_deg((600, 200), (100, 700)),
                                                      match_logs.direction_deg((600, 200), (100, 760)))
        self.assertAlmostEqual(rows[1]["error_deg"], expected, delta=0.3)
        self.assertAlmostEqual(rows[2]["point_px"], 60.0, delta=2.0)

    def test_rails_after_a_ball_contact_are_not_compared(self):
        # The drawn path has two rails; the cue met a ball at (600, 450)
        # between them and went elsewhere.
        predicted = [("start", -1, 500, 1000), ("wall", 1, 900, 700), ("wall", 2, 600, 200),
                     ("rest", -1, 300, 500)]
        corners = [(500, 1000), (900, 700), (700, 366.7), (400, 500)]
        rows = analysed([path_motion(1, predicted, corners)])[1]
        self.assertEqual(rows[0]["status"], match_logs.COMPARED)
        self.assertEqual(rows[1]["status"], match_logs.AFTER_BALL)

    def test_a_different_wall_is_an_explicit_failure(self):
        predicted = [("start", -1, 500, 1000), ("wall", 1, 900, 700), ("wall", 2, 600, 200)]
        corners = [(500, 1000), (900, 700), (300, 1800), (200, 1500)]
        rows = analysed([path_motion(1, predicted, corners)])[1]
        self.assertEqual(rows[0]["status"], match_logs.COMPARED)
        self.assertEqual(rows[1]["status"], match_logs.WRONG)
        self.assertEqual(rows[1]["observed_wall"], 3)

    def test_ball_that_stops_short_of_the_rail_is_an_explicit_failure(self):
        predicted = [("start", -1, 500, 1000), ("wall", 1, 900, 700), ("wall", 2, 600, 200)]
        corners = [(500, 1000), (900, 700), (750, 450)]
        rows = analysed([path_motion(1, predicted, corners)])[1]
        self.assertEqual(rows[1]["status"], match_logs.WRONG)
        self.assertEqual(rows[1]["reason"], "ارتداد مفقود")

    def test_a_fast_ball_seen_once_on_each_side_of_the_rail(self):
        # Full power: about 100 px between frames, the last sample before the
        # rail 30 px short of it and the first after it 75 px away.
        predicted = [("start", -1, 500, 1000), ("wall", 1, 900, 600), ("wall", 2, 500, 200)]
        corners = [(500, 1000), (900, 600), (500, 200), (300, 400)]
        block = path_motion(1, predicted, corners)
        points = [(4.90, 500, 1000), (4.92, 600, 900), (4.94, 700, 800), (4.96, 800, 700), (4.98, 870, 630),
                  (5.00, 850, 550), (5.02, 750, 450), (5.04, 650, 350), (5.06, 550, 250), (5.08, 480, 220),
                  (5.10, 400, 300), (5.12, 300, 400)]
        block = [r for r in block if not r.startswith("point,")] + [
            f"point,1,{t:.4f},{x:.2f},{y:.2f}" for t, x, y in points]
        rows = analysed([block])[1]
        self.assertEqual(rows[0]["status"], match_logs.COMPARED)
        self.assertLess(rows[0]["point_px"], 3.0)
        self.assertLess(rows[0]["abs_error_deg"], 0.5)

    def test_launch_direction_against_the_drawn_first_leg(self):
        block = path_motion(1, [("start", -1, 300, 1000), ("wall", 0, 100, 800), ("ball", -1, 500, 600)],
                            [(300, 1000), (100, 810), (500, 610)])
        motions = match_logs.parse_motions("\n".join(["plato-motions-v1"] + block))
        lines = match_logs.cushion_lines(motions)
        expected = match_logs.signed_angle_difference(match_logs.direction_deg((300, 1000), (100, 800)),
                                                      match_logs.direction_deg((300, 1000), (100, 810)))
        self.assertAlmostEqual(match_logs.launch_error(motions[0], lines), expected, delta=0.2)


class GlossTests(unittest.TestCase):
    def test_reasons_read_in_arabic(self):
        cases = {
            "not saved; no cushion contact; the track is shorter than four ball radii":
                "لم تُحفظ: لا تماس مع حافة؛ المسار أقصر من أربعة أنصاف أقطار",
            "not saved; fewer than three track samples; the cue reached an object ball":
                "أقل من ثلاث عينات تتبع؛ وصلت البيضاء إلى كرة مستهدفة",
            "not saved; fewer than three track samples": "أقل من ثلاث عينات تتبع",
            "not recorded; the launch path passes near the bottom-left pocket (1.2 ball radii from the path; "
            "limit 1.7)": "مسار الانطلاق يمر قرب الجيب السفلي الأيسر (1.2 نصف قطر من المسار؛ الحد 1.7)",
            "not saved; contact 2: the incoming direction differs from the leg by 4.1 degrees (limit 3)":
                "لم تُحفظ: التماس 2: اتجاه الدخول يختلف عن الضلع بـ 4.1° (الحد 3)",
        }
        for english, arabic in cases.items():
            self.assertEqual(match_logs.gloss(english), arabic)


class CoverageTests(unittest.TestCase):
    def test_relative_engine_path_with_forward_slashes_runs(self):
        # Windows does not find "x64/Release/PlatoVision.exe" given as is.
        # Python stands in for the engine, named the same way from the
        # folder above its own: it runs and rejects --coverage.
        import os
        executable = Path(sys.executable)
        here = os.getcwd()
        os.chdir(executable.parent.parent)
        try:
            text = match_logs.coverage(f"{executable.parent.name}/{executable.name}", Path("."))
        finally:
            os.chdir(here)
        self.assertNotIn("failed", text)


if __name__ == "__main__":
    unittest.main()
