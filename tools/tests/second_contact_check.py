"""Check spin at a second rail contact (not the top rail).

    python -I tools/tests/second_contact_check.py contacts.csv [--blend DEG]

contacts.csv comes from rebound_error_map over live-calibration-data/sessions.
ReboundCalibration::applySideSpin turns the spin-free outgoing direction by
adding gain * spin to its slope along the rail (tangent over normal). Spin
"checks" a rebound when it pushes against the spin-free motion along the
rail. At a second contact the engine used one gain, 0.3916, for running and
check spin. This script fits a separate check gain C, reached from the
running gain over the first --blend degrees of the spin-free outgoing angle,
holding each session out in turn (C chosen on the others, scored on it).

Rows kept: dial-read side spin of at least 0.08, second contact, not on the
top rail (it has its own law), check spin. Left out: a row whose engine
error exceeds 30 degrees (a tracking or matching fault, not a rebound).

2026-12-04, live sessions through 1796385276383638: five check rows in four
sessions (one more left out: 1796319275519969 shot 14, error 39.8 degrees,
the needed gain -0.98). Gains needed 0.000-0.294, median 0.228; the running
rows near them need 0.38-0.43.
"""
import csv
import math
import statistics as st
import sys

RUNNING = 0.3916


def rail_slopes(r):
    nx, ny = float(r['normal_x']), float(r['normal_y'])
    tx, ty = ny, -nx
    px, py = float(r['plain_x']), float(r['plain_y'])
    ox, oy = float(r['observed_x']), float(r['observed_y'])
    return (px * tx + py * ty) / (px * nx + py * ny), (ox * tx + oy * ty) / (ox * nx + oy * ny)


def gain_for(plain_slope, check, blend_deg):
    if blend_deg <= 0:
        return check
    weight = min(1.0, abs(plain_slope) / math.tan(math.radians(blend_deg)))
    return RUNNING + weight * (check - RUNNING)


def error(row, gain):
    return abs(math.degrees(math.atan(row['plain'] + gain * row['spin']) - math.atan(row['observed'])))


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    blend = float(sys.argv[sys.argv.index('--blend') + 1]) if '--blend' in sys.argv else 0.0
    if '--blend' in sys.argv:
        args.remove(sys.argv[sys.argv.index('--blend') + 1])
    rows, left_out = [], []
    for r in csv.DictReader(open(args[0])):
        try:
            spin = float(r['side_spin'])
        except ValueError:
            continue
        if not math.isfinite(spin) or abs(spin) < 0.08 or r['contact'] != '2' or float(r['normal_y']) > 0:
            continue
        plain, observed = rail_slopes(r)
        if plain * spin > 0:
            continue  # running spin
        row = dict(session=r['session'], shot=r['shot'], spin=spin, plain=plain, observed=observed,
                   angle=math.degrees(math.atan(abs(plain))), engine=float(r['signed_error_spin_deg']))
        (left_out if abs(row['engine']) > 30 else rows).append(row)
    for row in left_out:
        print(f"left out: {row['session']} shot {row['shot']} engine error {row['engine']:.1f} deg")
    grid = [g / 1000 for g in range(0, 451, 2)]
    sessions = sorted({r['session'] for r in rows})
    print(f"{len(rows)} check rows in {len(sessions)} sessions, blend {blend} deg")
    old, new = [], []
    for s in sessions:
        train = [r for r in rows if r['session'] != s]
        best = min(grid, key=lambda g: sum(error(r, gain_for(r['plain'], g, blend)) for r in train))
        for r in rows:
            if r['session'] == s:
                a, b = error(r, RUNNING), error(r, gain_for(r['plain'], best, blend))
                old.append(a)
                new.append(b)
                need = (r['observed'] - r['plain']) / r['spin']
                print(f"  {s[:16]} shot {r['shot']:>3} out {r['angle']:4.1f} deg needed {need:.3f}"
                      f" | C={best:.3f}: {a:5.2f} -> {b:5.2f} deg")
    every = min(grid, key=lambda g: sum(error(r, gain_for(r['plain'], g, blend)) for r in rows))
    print(f"held out mean {st.mean(old):.2f} -> {st.mean(new):.2f} deg, median {st.median(old):.2f} -> "
          f"{st.median(new):.2f}, better {sum(b < a - 0.05 for a, b in zip(old, new))} of {len(old)}; "
          f"C on all rows {every:.3f}")


if __name__ == '__main__':
    main()
