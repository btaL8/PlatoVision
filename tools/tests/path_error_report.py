"""Whole-path accuracy on every recorded shot, by contact order and error source.

    python tools/tests/path_error_report.py <live-calibration-data> <PlatoVision.exe> [out.csv]

Each saved shot is replayed by the engine from its launch (--analyze-cue-replays).
For every observed cushion contact the report gives:

  endpoint      distance between the predicted and observed contact points,
                with the detected guide direction (what the player sees);
  from launch   the same, starting from the measured launch direction, so
                aim detection error is removed and only physics remains;
  aim           detected guide versus measured launch direction;
  plane         offset of the observed contact from the modelled cushion line;
  rebound       outgoing direction error at that contact alone.

Distances are in ball radii. Shots whose tip was not read are left out.
"""

import csv
import io
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import live_physics_calibration as worker  # noqa: E402


def load_shots(directory):
    shots = []
    for path in sorted((Path(directory) / "sessions").rglob("*.csv")):
        if path.name == "events.csv" or path.parent.name == "timing":
            continue
        try:
            shot = worker.read_shot(path)
        except Exception:
            continue
        if not len(shot.contacts):
            continue
        # A spin row of 0 means the tip was not read; legacy files are centred.
        if shot.spin_key == 0:
            continue
        shots.append(shot)
    return shots


def number(text):
    try:
        return float(text)
    except (TypeError, ValueError):
        return float("nan")


def main(directory, engine, out=None):
    shots = load_shots(directory)
    with tempfile.TemporaryDirectory() as temp:
        replay = Path(temp) / "replay.csv"
        worker.write_replay(replay, shots)
        result = subprocess.run([str(Path(engine).resolve()), "--analyze-cue-replays", str(replay)],
                                check=True, capture_output=True, text=True)
    rows = list(csv.DictReader(io.StringIO(result.stdout)))
    if out:
        Path(out).write_text(result.stdout, encoding="utf-8")
    spin = {s.key: (s.spin_tip[0] if s.spin_tip is not None else 0.0) for s in shots}
    print(f"{len(shots)} shots with a known tip, {len(rows)} contacts")

    def describe(label, subset):
        r = np.array([number(x["ball_radius"]) for x in subset])
        def col(name, scale=True):
            v = np.array([number(x[name]) for x in subset])
            return np.abs(v / r if scale else v)
        matched = [x["status"] == "matched" for x in subset]
        e, el, a, p, b = (col("endpoint_error_px"), col("measured_launch_endpoint_px"),
                          col("aim_error_deg", False), col("plane_error_px"),
                          col("isolated_rebound_error_deg", False))
        med = lambda v: np.nanmedian(v) if np.any(np.isfinite(v)) else float("nan")
        p90 = lambda v: np.nanpercentile(v, 90) if np.any(np.isfinite(v)) else float("nan")
        print(f"{label:<28} n={len(subset):3d} matched {sum(matched):3d} | endpoint med {med(e):5.2f} p90 {p90(e):5.2f}"
              f" | from launch med {med(el):5.2f} p90 {p90(el):5.2f} | aim med {med(a):4.2f}°"
              f" | plane med {med(p):4.2f} | rebound med {med(b):4.2f}°")

    print("\n## By contact order (distances in ball radii)")
    for c in ("1", "2", "3"):
        describe(f"contact {c}", [x for x in rows if x["contact"] == c])
    print("\n## By contact order and spin")
    for c in ("1", "2", "3"):
        for name, test in (("centred", lambda k: abs(spin.get(k, 0.0)) <= 0.025),
                           ("side spin", lambda k: abs(spin.get(k, 0.0)) > 0.025)):
            subset = [x for x in rows if x["contact"] == c and test(x["clip"])]
            if subset:
                describe(f"contact {c} {name}", subset)
    print("\n## By wall (all contacts)")
    for wall in ("left", "right", "top", "bottom"):
        subset = [x for x in rows if x["wall"] == wall]
        if subset:
            describe(f"{wall}", subset)


if __name__ == "__main__":
    main(*sys.argv[1:])
