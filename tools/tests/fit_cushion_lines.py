"""Test per-cushion line offsets on recorded shots with session cross-validation.

    python tools/tests/fit_cushion_lines.py <live-calibration-data> <PlatoVision.exe>

For each held-out session, the mean offset between observed contacts and each
modelled cushion line is measured on the other sessions. Those offsets are
applied through a calibration profile (plato-profile-v2, no rebound rules) and
the held-out shots are replayed. The report compares the contact-point errors
with and without the offsets, per contact order, in ball radii.
"""

import csv
import io
import subprocess
import sys
import tempfile
from pathlib import Path

import numpy as np

sys.path.insert(0, str(Path(__file__).resolve().parent))
import path_error_report as paths  # noqa: E402

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import live_physics_calibration as worker  # noqa: E402

NORMALS = {"left": (1, 0), "right": (-1, 0), "top": (0, 1), "bottom": (0, -1)}


def replay(engine, shots, profile=None):
    with tempfile.TemporaryDirectory() as temp:
        path = Path(temp) / "replay.csv"
        worker.write_replay(path, shots)
        command = [str(Path(engine).resolve()), "--analyze-cue-replays", str(path)]
        if profile:
            command += ["--live-profile", str(profile)]
        result = subprocess.run(command, check=True, capture_output=True, text=True)
    return list(csv.DictReader(io.StringIO(result.stdout)))


def offsets_from(rows):
    """Per-wall cushion shift, in pixels along +x/+y, that removes the mean plane error."""
    shift = {}
    for wall, (nx, ny) in NORMALS.items():
        values = [float(r["plane_error_px"]) for r in rows
                  if r["wall"] == wall and r["plane_error_px"] not in ("", "nan")]
        bias = float(np.mean(values)) if values else 0.0
        # The plane moves by -bias along the wall's inward normal.
        shift[wall] = -bias * (nx if nx else ny)
    return shift


def write_profile(path, shots, shift):
    widths = np.array([s.meta[2] for s in shots])
    heights = np.array([s.meta[3] for s in shots])
    radii = np.array([s.radius for s in shots])
    w, h = float(np.median(widths)), float(np.median(heights))
    fractions = [shift["left"] / w, shift["right"] / w, shift["top"] / h, shift["bottom"] / h]
    fractions = [min(max(f, -0.0099), 0.0099) for f in fractions]
    Path(path).write_text(
        f"plato-profile-v2 {h / w:.6f} {float(np.median(radii)) / w:.6f}\n"
        + " ".join(f"{f:.7f}" for f in fractions) + "\n", encoding="utf-8")
    return fractions


def errors(rows, column):
    out = {}
    for r in rows:
        if r["status"] != "matched" or r[column] in ("", "nan"):
            continue
        out.setdefault(r["contact"], []).append(float(r[column]) / float(r["ball_radius"]))
    return out


def main(directory, engine):
    shots = paths.load_shots(directory)
    sessions = sorted({s.session for s in shots})
    baseline = {r["clip"]: [] for r in []}
    base_rows = replay(engine, shots)
    by_session = {}
    for r in base_rows:
        by_session.setdefault(r["partition"], []).append(r)

    before = {"endpoint_error_px": {}, "measured_launch_endpoint_px": {}}
    after = {"endpoint_error_px": {}, "measured_launch_endpoint_px": {}}
    print(f"{len(shots)} shots in {len(sessions)} sessions\n")
    print(f"{'held-out session':<18}{'shift L,R,T,B (px)':>28}   contact-1 median before -> after")
    with tempfile.TemporaryDirectory() as temp:
        for s in sessions:
            test = [x for x in shots if x.session == s]
            train_rows = [r for k, v in by_session.items() if k != s for r in v]
            shift = offsets_from(train_rows)
            profile = Path(temp) / "profile.txt"
            write_profile(profile, shots, shift)
            new_rows = replay(engine, test, profile)
            old_rows = by_session.get(s, [])
            for store, rows in ((before, old_rows), (after, new_rows)):
                for column in store:
                    for contact, values in errors(rows, column).items():
                        store[column].setdefault(contact, []).extend(values)
            ob = errors(old_rows, "endpoint_error_px").get("1", [])
            nb = errors(new_rows, "endpoint_error_px").get("1", [])
            label = ",".join(f"{shift[w]:+.1f}" for w in ("left", "right", "top", "bottom"))
            if ob and nb:
                print(f"{s[:16]:<18}{label:>28}   {np.median(ob):.3f} -> {np.median(nb):.3f}  (n={len(nb)})")

    print("\nheld-out contact-point error, ball radii (median / mean / p90)")
    for column, title in (("endpoint_error_px", "with detected aim"),
                          ("measured_launch_endpoint_px", "from measured launch")):
        print(f"  {title}")
        for contact in sorted(before[column]):
            b, a = np.array(before[column][contact]), np.array(after[column].get(contact, []))
            if len(a):
                print(f"    contact {contact}: n={len(a):3d}  before {np.median(b):.3f} / {b.mean():.3f} / {np.percentile(b, 90):.3f}"
                      f"   after {np.median(a):.3f} / {a.mean():.3f} / {np.percentile(a, 90):.3f}")
    full = offsets_from(base_rows)
    print("\nshift from all sessions (px):", {k: round(v, 2) for k, v in full.items()})


if __name__ == "__main__":
    main(*sys.argv[1:])
