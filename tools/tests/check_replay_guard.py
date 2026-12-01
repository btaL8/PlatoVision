"""Fail when the recorded reference shots are predicted differently.

    python check_replay_guard.py <PlatoVision executable> <replays.csv> <expected.csv>
    python check_replay_guard.py <PlatoVision executable> <replays.csv> <expected.csv> --update

Runs --analyze-cue-replays and compares every field with the expected output.
Text fields must match. Numbers may differ only by floating-point noise
between compilers, so a calibration or physics change cannot pass unnoticed.
Use --update only after deciding that a reviewed change should become the new
reference.
"""

import csv
import io
import math
import os
import subprocess
import sys

ABSOLUTE = 2e-3
RELATIVE = 1e-4


def run(engine, replays):
    result = subprocess.run([os.path.abspath(engine), "--analyze-cue-replays", replays],
                            capture_output=True, text=True, check=False)
    if result.returncode != 0:
        sys.exit(f"{engine} failed ({result.returncode}):\n{result.stderr}")
    return result.stdout


def rows(text):
    return list(csv.reader(io.StringIO(text)))


def number(text):
    try:
        value = float(text)
    except ValueError:
        return None
    return value if math.isfinite(value) else None


def main():
    if len(sys.argv) not in (4, 5):
        sys.exit(__doc__)
    engine, replays, expected_path = sys.argv[1:4]
    actual_text = run(engine, replays)
    if sys.argv[4:] == ["--update"]:
        with open(expected_path, "w", newline="", encoding="utf-8") as handle:
            handle.write(actual_text)
        print(f"updated {expected_path}")
        return

    with open(expected_path, newline="", encoding="utf-8") as handle:
        expected = rows(handle.read())
    actual = rows(actual_text)
    failures = []
    if len(actual) != len(expected):
        failures.append(f"row count {len(actual)} != expected {len(expected)}")
    header = expected[0] if expected else []
    for index, (got, want) in enumerate(zip(actual, expected)):
        if len(got) != len(want):
            failures.append(f"row {index}: {len(got)} fields != expected {len(want)}")
            continue
        for column, (a, b) in enumerate(zip(got, want)):
            x, y = number(a), number(b)
            if x is not None and y is not None:
                if abs(x - y) > ABSOLUTE + RELATIVE * abs(y):
                    failures.append(f"row {index} ({got[0]} contact {got[2]}) {header[column]}: {a} != {b}")
            elif a != b:
                failures.append(f"row {index} ({got[0]}) {header[column]}: '{a}' != '{b}'")
    if failures:
        print("Reference shot predictions changed:")
        for failure in failures[:40]:
            print("  " + failure)
        sys.exit(1)
    print(f"{len(actual) - 1} reference contacts match")


if __name__ == "__main__":
    main()
