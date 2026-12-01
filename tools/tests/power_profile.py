"""Fit synthetic power-dependent rebounds, then replay the saved profile in PlatoVision."""
import argparse
import csv
from pathlib import Path
import sys
import tempfile
from types import SimpleNamespace

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import live_physics_calibration as calibration


def check(engine):
    shots, reference = [], {}
    for session in range(3):
        for angle in (15, 25, 35, 45, 55):
            for power in (0.30, 0.60, 0.90):
                c, s = np.cos(np.radians(angle)), np.sin(np.radians(angle))
                normal, tangent = 0.85, 0.30 + (power - 0.30)
                outgoing = np.degrees(np.arctan2(s * tangent, c * normal))
                contact = np.array([0, 0, 0, 0, -c, s, c * normal, s * tangent, angle, outgoing])
                key = f"{session}/{len(shots)}"
                shots.append(SimpleNamespace(key=key, session=str(session), contacts=[contact], power=power))
                reference[key, 1] = {"isolated_rebound_error_deg": angle - outgoing}

    rules = calibration.fit_rules(shots, reference, 1)
    assert len(rules) == 1 and len(rules[0]) == 11
    with (Path(__file__).with_name("video_spin_replays.csv")).open() as stream:
        seed = next(csv.DictReader(stream))
    with tempfile.TemporaryDirectory() as temp:
        directory = Path(temp)
        replay = directory / "shots.csv"
        with replay.open("w", newline="") as stream:
            writer = csv.DictWriter(stream, fieldnames=seed)
            writer.writeheader()
            for shot in shots[:15]:
                c = shot.contacts[0]
                writer.writerow(dict(seed, clip=shot.key, shot_power=shot.power, side_spin=0,
                                     in1_deg=c[8], out1_deg=c[9]))
            for label, power in (("unread", ""), ("outside", 0.95)):
                writer.writerow(dict(seed, clip=label, shot_power=power, side_spin=0))
        profile = directory / "candidate.profile"
        profile.write_text(calibration.Profile(1.95, 0.025, [0] * 4, rules).text())
        original = calibration.replay(engine, replay)
        graded = calibration.replay(engine, replay, profile)
        for shot in shots[:15]:
            assert abs(float(graded[shot.key, 1]["isolated_rebound_error_deg"])) < 0.001
        for key in ("unread", "outside"):
            assert original[key, 1] == graded[key, 1]
        # A previous constant-response profile must still load as v2.
        profile.write_text(calibration.Profile(1.95, 0.025, [0] * 4, [rules[0][:9]]).text())
        constant = calibration.replay(engine, replay, profile)
        assert abs(float(constant[shots[2].key, 1]["isolated_rebound_error_deg"])) > 1


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    check(parser.parse_args().engine.resolve())
