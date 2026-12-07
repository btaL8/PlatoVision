"""live_physics_calibration.py fits only the owner's confirmed shots.

Shot files saved since the turn check carry a row
    turn,<mine|other|unsettled>,<mine readings>,<other readings>,<unclear readings>
(PlatoVision/LivePhysicsCalibrator.cpp). Files without it were saved before the
check and may be a teammate's or an opponent's shot.

Needs numpy, scipy and scikit-learn (the repository's .venv has them):
    .venv\\Scripts\\python.exe -I -m unittest discover -s tools\\tests -p test_live_calibration_turn.py
"""
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
try:
    import live_physics_calibration as lpc
except ModuleNotFoundError as error:
    lpc = None
    MISSING = str(error)
else:
    MISSING = ""

SHOT = """plato-live-v1
shot,191,638,697,1360,19.5,540,1000,540,1000,0.986,-0.164,0.65,0.60,0.1
capture,0.30,0.30,0.55,0.62,1
{turn}spin,0
bounds,200,650,680,1340
pocket,200,650,25
pocket,880,650,25
pocket,200,1320,25
pocket,880,1320,25
pocket,200,1990,25
pocket,880,1990,25
contact,0.95,1,880,940,900,-150,-700,-120,9.5,9.7
point,0.62,550,998
point,0.70,620,987
point,0.80,710,972
"""


@unittest.skipIf(lpc is None, f"fitter dependencies missing: {MISSING}")
class OwnerShotsOnly(unittest.TestCase):
    def setUp(self):
        self.folder = tempfile.TemporaryDirectory()
        self.root = Path(self.folder.name)

    def tearDown(self):
        self.folder.cleanup()

    def shot(self, name, turn_row):
        path = self.root / f"{name}.csv"
        path.write_text(SHOT.format(turn=turn_row), encoding="utf-8")
        return lpc.read_shot(path)

    def test_reads_the_turn_row(self):
        self.assertEqual(self.shot("1", "turn,mine,58,0,0\n").turn, "mine")
        self.assertEqual(self.shot("2", "turn,other,0,60,0\n").turn, "other")
        self.assertIsNone(self.shot("3", "").turn)

    def test_rejects_an_unknown_turn(self):
        with self.assertRaises(ValueError):
            self.shot("1", "turn,maybe,1,1,1\n")

    def test_fits_only_the_owners_confirmed_shots(self):
        shots = [self.shot("1", "turn,mine,58,0,0\n"), self.shot("2", "turn,other,0,60,0\n"),
                 self.shot("3", "turn,unsettled,40,0,3\n"), self.shot("4", "")]
        used, excluded = lpc.owner_shots(shots)
        self.assertEqual([s.path.stem for s in used], ["1"])
        self.assertEqual(excluded, {"other": 1, "unsettled": 1, "untagged": 1})


if __name__ == "__main__":
    unittest.main()
