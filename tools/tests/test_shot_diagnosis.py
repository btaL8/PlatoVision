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


class Runs(unittest.TestCase):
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
