"""The automatic diagnosis of a match (tools/shot_diagnosis.py), on made-up strokes whose fault is known."""
import json
import math
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import shot_diagnosis as sd  # noqa: E402


def along(a, b, n=12, t0=0.0, dt=0.025):
    return [(t0 + i * dt, a[0] + (b[0] - a[0]) * i / (n - 1), a[1] + (b[1] - a[1]) * i / (n - 1)) for i in range(n)]


class Deviation(unittest.TestCase):
    LINE = [(300.0, 1500.0, "start"), (700.0, 1100.0, "wall"), (400.0, 800.0, "ball")]

    def test_a_ball_on_its_line_has_no_deviation(self):
        points = along((300, 1500), (700, 1100)) + along((690, 1090), (400, 800), t0=0.3)
        walk = sd.walk(self.LINE, points)
        self.assertIsNone(sd.first_deviation(walk))
        self.assertLess(walk["worst"], 1.0)

    def test_the_first_point_off_the_line_and_its_leg(self):
        # Comes off the first rail 3 degrees late: off the second leg.
        a = math.radians(45 + 3)
        end = (700 - 400 * math.cos(a), 1100 - 400 * math.sin(a))
        points = along((300, 1500), (700, 1100)) + along((700, 1100), end, t0=0.3)
        first = sd.first_deviation(sd.walk(self.LINE, points))
        self.assertIsNotNone(first)
        self.assertEqual(first["rails"], 1)
        self.assertGreater(first["pixels"], sd.TOLERANCE)
        self.assertLess(math.hypot(first["x"] - 700, first["y"] - 1100), 250)

    def test_one_bad_reading_is_not_a_deviation(self):
        points = along((300, 1500), (700, 1100))
        points[5] = (points[5][0], points[5][1] + 25, points[5][2] + 25)
        self.assertIsNone(sd.first_deviation(sd.walk(self.LINE, points)))


    def test_the_last_two_readings_off_the_line_are_a_deviation(self):
        points = along((300, 1500), (700, 1100))
        points[-2:] = [(t, x + 9, y + 9) for t, x, y in points[-2:]]
        line = [(300.0, 1500.0, "start"), (900.0, 900.0, "ball")]
        self.assertEqual(sd.first_deviation(sd.walk(line, points))["t"], points[-2][0])


class StruckDirection(unittest.TestCase):
    def test_the_first_direction_stops_at_the_first_rail(self):
        # Towards the left rail 60 px away, then back off it.
        path = along((290, 1000), (230, 1010), n=4) + along((250, 1020), (500, 1060), n=8, t0=0.2)
        self.assertAlmostEqual(abs(sd.first_direction(290, 1000, path)), math.degrees(math.atan2(10, -60)), delta=1.0)

    def test_a_ball_that_hardly_moved_has_no_direction(self):
        self.assertIsNone(sd.first_direction(290, 1000, [(0.0, 300.0, 1003.0)]))


class Cause(unittest.TestCase):
    """`tried`: for each small change of a reading, how far the engine's path stays from the balls."""

    def test_a_change_within_the_readings_own_error_is_a_stroke_on_the_edge_of_a_step(self):
        tried = [sd.Trial(0.0, 0.0, 40.0, 12.0), sd.Trial(0.0, 0.15, 2.0, 0.5), sd.Trial(0.5, 0.0, 3.0, 1.0)]
        cause = sd.cause_of(tried, first={"rails": 1, "ball": "struck"}, same_ball=True, tracked=True)
        self.assertEqual(cause["kind"], "edge")
        self.assertAlmostEqual(cause["charge_percent"], 0.15)

    def test_a_larger_change_of_the_aim_names_the_aim(self):
        tried = [sd.Trial(0.0, 0.0, 40.0, 12.0), sd.Trial(0.3, 0.0, 2.0, 0.5), sd.Trial(0.0, 2.0, 30.0, 9.0)]
        cause = sd.cause_of(tried, first={"rails": 0, "ball": "cue"}, same_ball=True, tracked=True)
        self.assertEqual(cause["kind"], "aim")
        self.assertAlmostEqual(cause["aim_deg"], 0.3)

    def test_a_larger_change_of_the_charge_names_the_charge(self):
        tried = [sd.Trial(0.0, 0.0, 40.0, 12.0), sd.Trial(0.0, -0.8, 2.0, 0.5)]
        self.assertEqual(sd.cause_of(tried, first={"rails": 1, "ball": "struck"}, same_ball=True, tracked=True)["kind"], "charge")

    def test_what_no_reading_explains_is_put_where_it_first_shows(self):
        tried = [sd.Trial(0.0, 0.0, 40.0, 12.0), sd.Trial(0.3, 0.0, 35.0, 11.0)]
        self.assertEqual(sd.cause_of(tried, first={"rails": 2, "ball": "cue"}, same_ball=True, tracked=True)["kind"], "rail")
        self.assertEqual(sd.cause_of(tried, first={"rails": 0, "ball": "struck"}, same_ball=True, tracked=True)["kind"], "contact")
        self.assertEqual(sd.cause_of(tried, first={"rails": 1, "ball": "struck"}, same_ball=True, tracked=True)["kind"], "struck_rail")

    def test_another_ball_and_lost_tracks_are_named_before_anything_else(self):
        tried = [sd.Trial(0.0, 0.0, 40.0, 12.0)]
        self.assertEqual(sd.cause_of(tried, first={"rails": 1, "ball": "cue"}, same_ball=False, tracked=True)["kind"], "other_ball")
        self.assertEqual(sd.cause_of(tried, first={"rails": 1, "ball": "cue"}, same_ball=True, tracked=False)["kind"], "tracking")


class Measure(unittest.TestCase):
    LINE = {"cue": [(300.0, 1500.0, "start"), (700.0, 1100.0, "end")], "struck": []}

    def seen(self, end):
        return {"cue_to_hit": along((300, 1500), end), "hit": {"x": end[0] - 30, "y": end[1] - 30, "id": "1", "t": 1.0,
                                                               "path": [], "end": {"state": "rest", "x": 0.0, "y": 0.0}}}

    def test_a_ball_met_beyond_the_drawn_line_is_no_error(self):
        r = sd.measure(self.LINE, self.seen((700, 1100)))
        self.assertTrue(r["beyond"])
        self.assertFalse(sd.is_wrong(r))

    def test_a_ball_met_before_the_drawn_lines_end_is_one(self):
        r = sd.measure(self.LINE, self.seen((500, 1300)))
        self.assertFalse(r["beyond"])
        self.assertTrue(sd.is_wrong(r))

    def test_a_ball_far_from_the_cue_balls_way_was_not_struck(self):
        way = along((300, 1500), (700, 1100))
        self.assertTrue(sd.came_near(way, 520, 1330))
        self.assertFalse(sd.came_near(way, 400, 1100))

    def test_a_carried_cue_ball_is_not_a_stroke(self):
        self.assertFalse(sd.launched({"cue_to_hit": along((300, 1500), (330, 1500), n=12)}))
        self.assertTrue(sd.launched({"cue_to_hit": along((300, 1500), (700, 1100), n=12)}))


    TO_BALL = {"cue": [(300.0, 1500.0, "start"), (700.0, 1100.0, "ball")], "struck": [(727.0, 1073.0, "start"), (800.0, 1000.0, "pocket")]}

    def unseen(self, *ways):
        """What `observed` gives for a cue ball's readings where no other ball was seen to move."""
        way = [p for part in ways for p in part]
        x, y = way[0][1:3]
        shots, balls = {"1": (0.0, "")}, {"1": [("0", True, x, y), ("1", False, 727.0, 1073.0)]}
        return sd.observed((shots, balls, {("1", "0"): way}), {}, type("Motion", (), {"start": 0.0})())

    def test_a_ball_whose_track_was_lost_is_not_another_ball(self):
        # قيم-0049 #2, #15 and #39: the cue ball ran on its line, then a striped ball's white was taken for it.
        r = sd.measure(self.TO_BALL, self.unseen(along((300, 1500), (500, 1300))))
        self.assertIsNone(r["same_ball"])
        self.assertFalse(sd.is_wrong(r))
        n = sd.numbers([{"shown": r}], "shown")
        self.assertEqual((n["other_ball"], n["not_measured"]), (0, 1))

    def test_a_cue_ball_that_runs_past_the_drawn_ball_missed_it(self):
        way = along((300, 1500), (700, 1100))
        r = sd.measure(self.TO_BALL, self.unseen(way, along((710, 1090), (830, 970), n=5, t0=0.4)))
        self.assertIs(r["same_ball"], False)
        self.assertTrue(sd.is_wrong(r))

    def test_a_cue_ball_back_over_the_drawn_ball_before_its_touch_did_not_miss_it(self):
        # Two rails: the first leg crosses the place of the touch, which is then met from the side.
        line = {"cue": [(300.0, 1100.0, "start"), (851.0, 1100.0, "wall"), (600.0, 1500.0, "wall"), (500.0, 1139.0, "ball")],
                "struck": [(489.6, 1101.4, "start"), (400.0, 780.0, "end")]}
        way = along((300, 1100), (851, 1100), n=15) + along((838, 1120), (600, 1500), n=12, t0=0.4) + \
            along((594, 1478), (502, 1146), n=10, t0=0.75)
        r = sd.measure(line, self.unseen(way))
        self.assertTrue(r["same_ball"])
        self.assertIsNone(r["cue_first"])

    def test_readings_after_the_touch_are_not_the_cue_balls_way_to_it(self):
        # قيم-0049 #38: the turn after the touch was counted as 21 px off the line.
        cue = along((300, 1500), (690, 1110)) + [(0.31, 668.0, 1085.0), (0.335, 646.0, 1060.0)]
        self.assertEqual(sd.until_touch(cue, 727.0, 1073.0), cue[:-2])

    def test_a_turn_at_the_drawn_ball_is_its_touch_though_its_track_was_lost(self):
        way = along((300, 1500), (690, 1110)) + [(0.31, 668.0, 1085.0), (0.335, 646.0, 1060.0), (0.36, 624.0, 1035.0)]
        r = sd.measure(self.TO_BALL, self.unseen(way))
        self.assertIsNone(r["cue_first"])
        self.assertTrue(r["same_ball"])

    def test_the_engine_plays_from_the_ball_center_the_line_was_drawn_with(self):
        m = type("Motion", (), {"power": 0.5, "spin_x": 0.0, "spin_y": 0.0})()
        seen = {"others": [(727.6, 1072.1), (400.0, 900.0)], "hit": {"x": 727.6, "y": 1072.1}}
        row = sd.stroke_row("k", self.TO_BALL, m, seen)
        self.assertEqual(row[8:10], ["727.000", "1073.000"])
        self.assertEqual(row[11], "400.00:900.00")
        seen["hit"] = {"x": 400.0, "y": 900.0}
        self.assertEqual(sd.stroke_row("k", self.TO_BALL, m, seen)[8:10], ["400.000", "900.000"])


class Numbers(unittest.TestCase):
    def test_quantiles_of_a_few_strokes_lie_between_them(self):
        v = [1.0, 2.0, 3.0, 4.0, 5.0, 16.0]
        self.assertAlmostEqual(sd.quantile(v, 0.5), 3.5)
        self.assertAlmostEqual(sd.quantile(v, 0.9), 10.5)
        self.assertIsNone(sd.quantile([], 0.5))


    def test_every_stroke_is_counted_once(self):
        row = lambda same, deg: {"shown": {"struck_deg": deg, "same_ball": same, "pocket_ok": None, "cue_first": None}}  # noqa: E731
        n = sd.numbers([row(True, 1.0), row(True, None), row(False, None), row(None, None)], "shown")
        self.assertEqual((n["measured"], n["no_direction"], n["other_ball"], n["not_measured"]), (1, 1, 1, 1))


class Runs(unittest.TestCase):
    def test_the_held_out_match_is_diagnosed_only_when_asked_for(self):
        with tempfile.TemporaryDirectory() as folder:
            match = Path(folder) / "قيم-0039"
            match.mkdir()
            (match / "match.json").write_text(json.dumps({"match": 39, "name": "قيم-0039", "status": "complete"}),
                                              encoding="utf-8")
            engine = sd.Engine(Path(folder) / "none.exe")
            opened = []
            read, sd.ml.folder_files = sd.ml.folder_files, lambda path: opened.append(path) or read(path)
            try:
                self.assertEqual(sd.run(folder, engine, everything=True)[0], [])
                self.assertEqual(opened, [])
                self.assertEqual(len(sd.run(folder, engine, only={39})[0]), 1)
            finally:
                sd.ml.folder_files = read

    def test_the_held_out_match_is_not_even_read_for_the_totals(self):
        with tempfile.TemporaryDirectory() as folder:
            (Path(folder) / f"{sd.ml.PREFIX}0039.json").write_text("not json", encoding="utf-8")
            self.assertEqual(sd.write_totals(Path(folder))["matches"], [])

    def test_help_is_written_to_a_file_too(self):
        got = subprocess.run([sys.executable, sd.__file__, "--help"], capture_output=True,
                             env={**os.environ, "PYTHONIOENCODING": "cp1252"})
        self.assertEqual(got.returncode, 0, got.stderr[-200:])

    def test_a_match_is_diagnosed_again_only_by_another_engine(self):
        with tempfile.TemporaryDirectory() as folder:
            match = Path(folder) / "قيم-0001"
            match.mkdir()
            (match / "match.json").write_text(json.dumps({"match": 1, "name": "قيم-0001", "status": "complete"}),
                                              encoding="utf-8")
            exe = Path(folder) / "replay_predict.exe"
            exe.write_bytes(b"one")
            self.assertEqual(len(sd.run(folder, sd.Engine(exe))[0]), 1)
            self.assertEqual(len(sd.run(folder, sd.Engine(exe))[0]), 0)
            exe.write_bytes(b"another")
            self.assertEqual(len(sd.run(folder, sd.Engine(exe))[0]), 1)


class Classes(unittest.TestCase):
    def test_a_stroke_is_classed_by_rails_cut_power_spin_and_place(self):
        drawn = {"cue": [(300.0, 1500.0, "start"), (846.0, 1000.0, "wall"), (500.0, 800.0, "ball")],
                 "struck": [(470.0, 775.0, "start"), (300.0, 640.0, "pocket")]}
        c = sd.classes(drawn, power=0.62, side=0.6, vertical=0.0, first_wall=1)
        self.assertEqual(c["rails"], "1")
        self.assertEqual(c["power"], "50-70%")
        self.assertEqual(c["spin"], "جانبي كامل")
        self.assertEqual(c["wall"], "يمين")
        self.assertIn(c["cut"], sd.CUTS)

    def test_the_held_out_match_is_left_out_of_the_totals(self):
        self.assertFalse(sd.counts_in_totals(39))
        self.assertTrue(sd.counts_in_totals(47))


if __name__ == "__main__":
    unittest.main()
