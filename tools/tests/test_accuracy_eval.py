"""Tests for tools/accuracy_eval.py on small synthetic strokes.

    python -I -m unittest discover -s tools/tests -p test_accuracy_eval.py
"""
import math
import sys
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import accuracy_eval as ae  # noqa: E402


class GeometryTests(unittest.TestCase):
    def test_offset_is_signed_left_of_the_direction(self):
        self.assertAlmostEqual(ae.line_offset((0, 0), (1, 0), (5, 2)), 2.0)
        self.assertAlmostEqual(ae.line_offset((0, 0), (1, 0), (5, -3)), -3.0)

    def test_struck_ball_leaves_along_the_line_of_centres_at_touch(self):
        straight = ae.struck_direction((0, 0), (1, 0), (100, 0), 40.8, 0.0)
        self.assertAlmostEqual(straight[0], 1.0)
        # A half-ball hit: the cue line passes 20.4 px from the struck centre, a 30 degree cut.
        cut = ae.struck_direction((0, 0), (1, 0), (100, 20.4), 40.8, 0.0)
        self.assertAlmostEqual(math.degrees(math.atan2(cut[1], cut[0])), 30.0, places=4)

    def test_a_late_notice_turns_the_struck_ball_toward_a_thinner_cut(self):
        touch = ae.struck_direction((0, 0), (1, 0), (100, 20.4), 40.8, 0.0)
        late = ae.struck_direction((0, 0), (1, 0), (100, 20.4), 40.8, 6.0)
        self.assertGreater(math.atan2(late[1], late[0]), math.atan2(touch[1], touch[0]))

    def test_a_line_that_misses_the_ball_gives_no_direction(self):
        self.assertIsNone(ae.struck_direction((0, 0), (1, 0), (100, 41.0), 40.8, 0.0))

    def test_arrival_offset_compares_the_last_legs_at_the_struck_ball(self):
        drawn = [(0, 0, 0), (200, 0, 1)]                      # straight at a ball at (240, 0)
        observed = [(float(x), 1.5, x / 1000.0) for x in range(0, 200, 10)]   # (x, y, t): 1.5 px lower
        self.assertAlmostEqual(ae.arrival_offset(drawn, observed, (240.0, 0.0)), 1.5, places=6)


class AuditTests(unittest.TestCase):
    def test_the_reasons_come_in_order(self):
        self.assertEqual(ae.audit_reason(drawn_start=(0, 0), tracked=(30, 0), closest_gap=0.0), ae.OTHER_BALL)
        self.assertEqual(ae.audit_reason(drawn_start=(0, 0), tracked=(0, 0), closest_gap=60.0), ae.CUE_ELSEWHERE)
        self.assertIsNone(ae.audit_reason(drawn_start=(0, 0), tracked=(1, 1), closest_gap=2.0))

    def test_a_line_that_meets_no_ball_is_still_judged(self):
        # No drawn struck ball is the engine's own call (a miss): the outcome can still judge it.
        self.assertIsNone(ae.audit_reason(drawn_start=None, tracked=(1, 1), closest_gap=2.0))
        self.assertEqual(ae.audit_reason(drawn_start=None, tracked=(1, 1), closest_gap=80.0), ae.CUE_ELSEWHERE)

    def test_pot_verdicts_count_the_drawn_and_the_real_pocket(self):
        rows = [(2, 2), (2, -1), (-1, 3), (-1, -1), (4, 5)]       # (drawn pocket, real pocket)
        v = ae.pot_verdicts(rows)
        self.assertEqual((v["drawn_in"], v["went_in"], v["missed"], v["drawn_out_but_in"], v["right"]), (3, 1, 2, 1, 2))


if __name__ == "__main__":
    unittest.main()
