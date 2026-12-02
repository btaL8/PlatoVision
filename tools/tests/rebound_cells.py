"""Rebound-law error by cell, from fit_ball_physics --engine-report rebounds.csv files.

    python -I rebound_cells.py <rebounds.csv>... [--fit]

Each row is one measured rail rebound of the cue ball: the measured incoming
direction is fed to ReboundCalibration::adjustDirection and applySideSpin, and
the outgoing direction is compared with the measured one. Rows whose plain
mirror misses by more than 30 degrees are two rails in a corner read as one,
not a test of the law, and are left out.

Cells: rebound number, rail, incoming angle from the normal, side spin and
vertical spin. Error is in degrees, positive when the ball left wider (farther
along the rail) than predicted.

With --fit, the slope error (measured minus engine, tangent over normal) is
regressed on side spin and on vertical spin per rebound number, holding out
each recording in turn, to say whether a gain change would lower the error on
recordings the fit did not see.
"""
import csv
import math
import statistics as st
import sys

CORNER_DEGREES = 30.0


def load(paths):
    rows = []
    for p in paths:
        for r in csv.DictReader(open(p)):
            r = {k: (v if k == "recording" else float(v)) for k, v in r.items()}
            if abs(r["mirror_error_deg"]) > CORNER_DEGREES:
                continue
            rows.append(r)
    return rows


def rail(r):
    return {(1, 0): "left", (-1, 0): "right", (0, 1): "top", (0, -1): "bottom"}[(int(r["normal_x"]), int(r["normal_y"]))]


def side(r):
    return "left" if r["spin"] < -0.3 else "right" if r["spin"] > 0.3 else "half left" if r["spin"] < -0.1 else "half right" if r["spin"] > 0.1 else "center"


def vertical(r):
    return "draw" if r["tip_y"] < -0.15 else "follow" if r["tip_y"] > 0.15 else "middle"


def angle_band(r):
    a = r["angle_in"]
    return "0-15" if a < 15 else "15-35" if a < 35 else "35-50" if a < 50 else "50+"


def line(label, group):
    if not group:
        return
    e = [r["engine_error_deg"] for r in group]
    m = [abs(r["mirror_error_deg"]) for r in group]
    print(f"  {label:40s} n={len(group):3d}  median {st.median(e):+6.2f}  mean |error| {st.mean(abs(x) for x in e):5.2f}"
          f"  (plain mirror {st.mean(m):5.2f})")


def report(rows):
    line("all", rows)
    for title, key in (("rebound number", lambda r: str(min(int(r["index"]), 3) + 1) + ("+" if r["index"] >= 3 else "")),
                       ("rail", rail), ("incoming angle from the normal", angle_band),
                       ("side spin", side), ("vertical spin", vertical)):
        print(title)
        for value in sorted(set(key(r) for r in rows)):
            line(value, [r for r in rows if key(r) == value])
    print("rebound number x rail")
    for k in range(4):
        for name in ("left", "right", "top", "bottom"):
            line(f"{k + 1}{'+' if k == 3 else ' '} {name}", [r for r in rows if min(int(r["index"]), 3) == k and rail(r) == name])


def slope_to_degrees(rows, slopes):
    """Mean |error| in degrees if the engine slope were replaced by `slopes`."""
    out = []
    for r, s in zip(rows, slopes):
        measured = math.degrees(math.atan(r["slope_measured"]))
        out.append(abs(measured - math.degrees(math.atan(s))))
    return st.mean(out) if out else float("nan")


def cell(r):
    """Side-spin gain cell: rebound number, side or end rail, widening or narrowing."""
    k = min(int(r["index"]), 2)
    kind = "side" if r["normal_y"] == 0 else "end"
    return (k, kind if k > 0 else "any", "widens" if r["widens"] else "narrows")


def degrees_error(r, slope):
    return abs(math.degrees(math.atan(r["slope_measured"])) - math.degrees(math.atan(slope)))


def gains(train, min_rows=6):
    """Per cell, the change to the side-spin gain that best fits the slopes
    (least squares on spin, no intercept), shrunk toward no change for small
    cells. Vertical spin gets one gain per rebound number when the training
    shots vary it."""
    out = {}
    for c in set(cell(r) for r in train):
        g = [r for r in train if cell(r) == c and abs(r["spin"]) > 0.08]
        if len(g) < min_rows:
            continue
        sxx = sum(r["spin"] ** 2 for r in g)
        sxe = sum(r["spin"] * (r["slope_measured"] - r["slope_engine"]) for r in g)
        out[c] = sxe / sxx * len(g) / (len(g) + min_rows)
    vertical = {}
    for k in range(3):
        g = [r for r in train if min(int(r["index"]), 2) == k]
        if sum(1 for r in g if abs(r["tip_y"]) > 0.15) < min_rows:
            continue
        syy = sum(r["tip_y"] ** 2 for r in g)
        sye = sum(r["tip_y"] * (r["slope_measured"] - r["slope_engine"] - out.get(cell(r), 0.0) * r["spin"]) for r in g)
        # The vertical effect turns the ball the same way on either side of
        # the normal: it scales the slope, so fit it as a share of the slope.
        vertical[k] = sye / syy * len(g) / (len(g) + min_rows)
    return out, vertical


def corrected(r, side_gain, vertical):
    return r["slope_engine"] + side_gain.get(cell(r), 0.0) * r["spin"] + vertical.get(min(int(r["index"]), 2), 0.0) * r["tip_y"]


def fit(rows):
    recordings = sorted(set(r["recording"] for r in rows))
    print("\nheld-out side-spin gain change by cell (each recording held out in turn), mean |error| degrees")
    before, after, by_cell = [], [], {}
    for held in recordings:
        train = [r for r in rows if r["recording"] != held]
        test = [r for r in rows if r["recording"] == held]
        side_gain, vertical = gains(train)
        for r in test:
            b, a = degrees_error(r, r["slope_engine"]), degrees_error(r, corrected(r, side_gain, vertical))
            before.append(b)
            after.append(a)
            by_cell.setdefault(cell(r), []).append((b, a))
    for c, v in sorted(by_cell.items()):
        print(f"  rebound {c[0] + 1}{'+' if c[0] == 2 else ' '} {c[1]:5s} {c[2]:8s} n={len(v):3d}:"
              f" {st.mean(b for b, _ in v):5.2f} -> {st.mean(a for _, a in v):5.2f}")
    print(f"  all n={len(before)}: {st.mean(before):.2f} -> {st.mean(after):.2f}")
    side_gain, vertical = gains(rows)
    print("fitted on all recordings (change to the gain per dial radius):")
    for c, g in sorted(side_gain.items()):
        print(f"  rebound {c[0] + 1}{'+' if c[0] == 2 else ' '} {c[1]:5s} {c[2]:8s} {g:+.4f}")
    for k, g in sorted(vertical.items()):
        print(f"  vertical, rebound {k + 1}{'+' if k == 2 else ' '}: {g:+.4f}")


def main(paths):
    rows = load(paths)
    print(f"{len(rows)} rebounds (corners left out)")
    report(rows)
    if "--fit" in sys.argv:
        fit(rows)


if __name__ == "__main__":
    main([a for a in sys.argv[1:] if not a.startswith("--")])
