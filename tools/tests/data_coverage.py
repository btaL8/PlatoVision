"""Show which shot conditions the recorded rebounds cover, and which are missing.

    python -I tools/tests/data_coverage.py live-calibration-data/sessions

A rebound model can only be checked where shots were recorded. Each cell is a
tip position on the dial (side x vertical) and a charge band; it counts shots
with a known tip and at least one measured cushion contact, and the sessions
they come from. A cell needs shots from at least two sessions before a fit
can be validated on a held-out session.
"""

import collections
import sys

import numpy as np

sys.path.insert(0, __import__("os").path.dirname(__file__))
import shot_data  # noqa: E402

SIDE = [("full left", -1.0, -0.45), ("half left", -0.45, -0.15), ("center", -0.15, 0.15),
        ("half right", 0.15, 0.45), ("full right", 0.45, 1.0)]
VERTICAL = [("draw", -1.0, -0.15), ("middle", -0.15, 0.15), ("follow", 0.15, 1.0)]
POWER = [("<50%", 0.0, 0.5), ("50-80%", 0.5, 0.8), (">=80%", 0.8, 1.01)]
TARGET_SHOTS, TARGET_SESSIONS = 8, 2


def band(value, bands):
    for name, low, high in bands:
        if low <= value < high:
            return name
    return bands[-1][0] if value >= bands[-1][2] else bands[0][0]


def main():
    shots = collections.Counter()
    sessions = collections.defaultdict(set)
    unknown_power = 0
    for session, records in shot_data.sessions(sys.argv[1]):
        for shot in records:
            if shot["source"] not in ("dial", "legacy") or not shot["contacts"]:
                continue
            tip = shot["tip"] if shot["tip"] is not None else np.zeros(2)
            if shot["power"] is None:
                unknown_power += 1
                continue
            cell = (band(tip[0], SIDE), band(tip[1], VERTICAL), band(shot["power"], POWER))
            shots[cell] += 1
            sessions[cell].add(session)

    print(f"Shots with a known tip, a cushion contact and a charge reading "
          f"({unknown_power} more without a charge reading are not counted).")
    print(f"A cell is covered with {TARGET_SHOTS} shots from {TARGET_SESSIONS} sessions.\n")
    header = f"{'tip':<20}" + "".join(f"{p[0]:>14}" for p in POWER)
    print(header)
    missing = []
    for vertical in VERTICAL:
        for side in SIDE:
            label = f"{side[0]}, {vertical[0]}"
            cells = []
            for power in POWER:
                cell = (side[0], vertical[0], power[0])
                n, s = shots[cell], len(sessions[cell])
                cells.append(f"{n:>6} ({s} ses)")
                if n < TARGET_SHOTS or s < TARGET_SESSIONS:
                    missing.append((label, power[0], max(0, TARGET_SHOTS - n)))
            print(f"{label:<20}" + "".join(f"{c:>14}" for c in cells))
    print(f"\n{len(missing)} of {len(SIDE) * len(VERTICAL) * len(POWER)} cells are not covered yet.")


if __name__ == "__main__":
    main()
