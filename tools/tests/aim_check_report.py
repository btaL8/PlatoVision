"""Summarize aim_check output: aim reading noise by guide length, guide vs cue stick.

    python tools/tests/aim_check_report.py aim.csv [more.csv ...]

Noise is estimated from second differences of the direction over three
consecutive frames of a still cue ball: a steady turn of the aim cancels,
measurement noise does not (for white noise of size s the second difference
has size s * sqrt(6)). Directions in degrees.
"""

import csv
import sys

import numpy as np


def wrap(a):
    return (np.asarray(a) + 180.0) % 360.0 - 180.0


def load(paths):
    rows = []
    for path in paths:
        with open(path, newline="") as handle:
            for r in csv.DictReader(handle):
                if None in r.values() or "" in r.values():  # a row still being written
                    continue
                rows.append({k: float(v) for k, v in r.items()})
    return rows


def noise(rows, key, valid=lambda r: True):
    """Second-difference noise per frame triple, keyed by the middle frame's guide length."""
    out = []
    for a, b, c in zip(rows, rows[1:], rows[2:]):
        if not (valid(a) and valid(b) and valid(c)):
            continue
        if c["time_s"] - a["time_s"] > 0.12:
            continue
        r = b["radius"]
        if max(np.hypot(x["cue_x"] - b["cue_x"], x["cue_y"] - b["cue_y"]) for x in (a, c)) > 0.1 * r:
            continue
        second = wrap(a[key] - 2 * b[key] + c[key])
        if abs(second) > 3.0:  # a different line was picked: not reading noise
            continue
        out.append((b["guide_length_r"], abs(second) / np.sqrt(6.0)))
    return out


def summarize(values, label):
    bins = [(0, 8), (8, 15), (15, 30), (30, 1e9)]
    print(f"  {label}")
    for lo, hi in bins:
        v = np.array([n for length, n in values if lo <= length < hi])
        if len(v) >= 5:
            name = f"{lo}-{hi if hi < 1e9 else 'inf'} r"
            print(f"    guide {name:>9}: frames {len(v):6d}  median {np.median(v):.3f}  "
                  f"mean {v.mean():.3f}  p90 {np.percentile(v, 90):.3f}")


def main(paths):
    rows = load(paths)
    print(f"{len(rows)} still frames with a guide")
    stick = [r for r in rows if r["stick_valid"] == 1]
    print(f"cue stick measured on {len(stick)} ({100.0 * len(stick) / max(1, len(rows)):.0f}%)")

    print("\naim noise per frame, degrees")
    summarize(noise(rows, "used_deg"), "current aim (guide)")
    has_stick = lambda r: r["stick_valid"] == 1
    summarize(noise(rows, "used_deg", has_stick), "current aim, frames where the stick is measured")
    summarize(noise(rows, "stick_deg", has_stick), "cue stick axis")

    print("\nstick minus guide on long guides (is the stick on the shot line?)")
    for lo, hi in ((30, 1e9), (15, 30)):
        d = wrap([r["stick_deg"] - r["used_deg"] for r in stick if lo <= r["guide_length_r"] < hi])
        if len(d) >= 5:
            mad = np.median(np.abs(d - np.median(d)))
            print(f"  guide {lo}-{hi if hi < 1e9 else 'inf'} r: frames {len(d)}  median {np.median(d):+.3f}  "
                  f"MAD {mad:.3f}  p90 |d| {np.percentile(np.abs(d), 90):.3f}")
    spans = np.array([r["stick_span_r"] for r in stick])
    if len(spans):
        print(f"\nstick span median {np.median(spans):.1f} r, residual median "
              f"{np.median([r['stick_residual_r'] for r in stick]):.3f} r, center offset median "
              f"{np.median([r['stick_center_offset_r'] for r in stick]):.3f} r")


if __name__ == "__main__":
    main(sys.argv[1:])
