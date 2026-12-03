"""Side spin at the first rail contact near a perpendicular rebound.

    python -I tools/tests/first_contact_spin.py --live contacts.csv --tracks rebounds.csv...

Two independent sources of first cue-ball rebounds with a dial-read side spin:
  --live    contacts.csv from rebound_error_map over live-calibration-data/sessions
  --tracks  rebounds.csv from fit_ball_physics --engine-report over video tracks
            (rows whose plain mirror misses by more than 30 degrees are two
            rails in a corner and are left out)

ReboundCalibration::applySideSpin adds gain * spin to the outgoing slope
(tangent over normal component) of the spin-free rebound. At the first
contact the gain is a base (0.42, up to 0.466 on the side rails), times 1.14
for running spin up to 20 degrees, or times 0.335 for check spin. Both factors
are blended in from the base over the first B = 5 degrees of the spin-free
outgoing angle a, so running and check spin meet at a perpendicular rebound.

The law tested here keeps those full gains and changes only where they start
and how far the blend runs: at a perpendicular rebound the gain is G0 instead
of the base, and the blend runs over the first B degrees. G0 = base and B = 5
give the old law.

2026-12-03, 138 first rebounds (98 live in 13 sessions, 40 tracked in six
recordings): G0=0.365 B=9 on all, 0.350-0.365 and 8.5-9 in every fold. Held
out: spin-free angle 0-5 degrees 1.91 -> 0.60 (24, better on 22), 5-10 degrees
0.95 -> 0.65 (30), beyond 10 unchanged, all 1.11 -> 0.81; better at 50-80% and
at 80% charge and above, and at every arriving speed.

--fit-taper refits how running spin changes with the spin-free outgoing
angle (P, S, k: 1.14 times the base up to 20 degrees, P at S, then k less
per degree), with G0 and B fixed. 2026-12-04, after the side rails took the
sliding first-rebound law (first_rebound_slope.py): P=1.24 S=22.5 k=0.016
in 16 of 17 folds. Held out against the old fade on the same new law,
130 running first rebounds 0.92 -> 0.69, beyond 20 degrees 1.00 -> 0.42
(51, better on 46).

Each session or recording is held out in turn: G0 and B are chosen on the
others and scored on it. The error is the angle between the predicted and
measured outgoing directions, in degrees.
"""
import argparse
import csv
import math
import statistics as st

CORNER_DEGREES = 30.0
TAN = lambda degrees: math.tan(math.radians(degrees))


def calibration_weight(angle, low, high):
    return min(1.0, max(0.0, min(angle - low, high - angle) / 2.0))


def load_live(path):
    rows = []
    with open(path, newline="", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            if r["contact"] != "1" or r["spin_source"] != "dial" or abs(float(r["side_spin"])) <= 0.025:
                continue
            n = (float(r["normal_x"]), float(r["normal_y"]))
            p = (float(r["plain_x"]), float(r["plain_y"]))
            o = (float(r["observed_x"]), float(r["observed_y"]))
            t = (n[1], -n[0])
            pn, on = p[0] * n[0] + p[1] * n[1], o[0] * n[0] + o[1] * n[1]
            if pn <= 1e-6 or on <= 1e-6:
                continue
            rows.append(dict(source="live", session=r["session"], shot=r["shot"], side=n[1] == 0.0,
                             spin=float(r["side_spin"]), speed=float(r["speed_heights_per_s"]),
                             power=float(r["power"]), plain=(p[0] * t[0] + p[1] * t[1]) / pn,
                             measured=(o[0] * t[0] + o[1] * t[1]) / on))
    return rows


def load_tracks(paths):
    rows = []
    for path in paths:
        with open(path, newline="", encoding="utf-8") as f:
            for r in csv.DictReader(f):
                if r["index"] != "0" or abs(float(r["mirror_error_deg"])) > CORNER_DEGREES or abs(float(r["spin"])) <= 0.025:
                    continue
                rows.append(dict(source="tracks", session=r["recording"].split("tracks_")[-1].split(".csv")[0],
                                 shot=r["shot"], side=float(r["normal_y"]) == 0.0, spin=float(r["spin"]),
                                 speed=float(r["speed"]), power=float(r["power"]),
                                 plain=float(r["slope_no_spin"]), measured=float(r["slope_measured"])))
    return rows


def angle(r):
    return math.degrees(math.atan(abs(r["plain"])))


CURRENT_LAW = (0.365, 9.0)
OLD_TAPER = None


def running_boost(a, taper):
    """Running spin's share of the base at spin-free outgoing angle a.

    taper None is the law before 2026-12-04: 1.14 up to 20 degrees, falling to
    1.0 by 30. taper = (P, S, k): 1.14 up to 20 degrees, rising to P at S,
    then falling by k per degree."""
    if taper is None:
        return 1.14 + (1.0 - 1.14) * min(1.0, max(0.0, (a - 20.0) / 10.0))
    peak, s, k = taper
    if a <= s:
        return 1.14 + (peak - 1.14) * min(1.0, max(0.0, (a - 20.0) / (s - 20.0)))
    return max(0.0, peak - k * (a - s))


def gain(r, law=None, taper=OLD_TAPER):
    """The first-contact gain of ReboundCalibration::applySideSpin; law = (G0, B), None for the old one."""
    a = angle(r)
    base = 0.42 + (calibration_weight(a, 0.0, 51.75) * (0.466 - 0.42) if r["side"] else 0.0)
    widens = r["plain"] * r["spin"] > 0.0
    full = base * running_boost(a, taper) if widens else base * 0.3353
    start, blend_degrees = (base, 5.0) if law is None else law
    blend = min(1.0, abs(r["plain"]) / TAN(blend_degrees))
    return start + blend * (full - start)


def error(r, law=None, taper=OLD_TAPER):
    """Degrees between the measured and predicted outgoing directions; positive: measured wider."""
    weight = min(1.0, max(0.0, (abs(r["spin"]) - 0.025) / (0.08 - 0.025)))
    predicted = r["plain"] + gain(r, law, taper) * max(-1.0, min(1.0, r["spin"])) * weight
    sign = 1.0 if predicted >= 0.0 else -1.0
    return sign * (math.degrees(math.atan(r["measured"])) - math.degrees(math.atan(predicted)))


def cost(rows, law):
    return st.mean(abs(error(r, law)) for r in rows) if rows else 0.0


def fit(rows):
    near = [r for r in rows if angle(r) < 16.0]
    best, best_law = 1e18, None
    for g0 in [x / 1000 for x in range(250, 501, 5)]:
        for b in [x / 2 for x in range(10, 33)]:
            c = cost(near, (g0, b))
            if c < best:
                best, best_law = c, (g0, b)
    return best_law


def fit_taper(rows):
    """Running-spin taper (P, S, k) with the current near-perpendicular law."""
    running = [r for r in rows if r["plain"] * r["spin"] > 0.0 and angle(r) >= 20.0]
    best, best_taper = 1e18, None
    for peak in [x / 100 for x in range(114, 141, 2)]:
        for s in [x / 2 for x in range(45, 81, 5)]:
            for k in [x / 1000 for x in range(0, 31)]:
                c = st.mean(abs(error(r, CURRENT_LAW, (peak, s, k))) for r in running)
                if c < best:
                    best, best_taper = c, (peak, s, k)
    return best_taper


def band(r):
    a = angle(r)
    return "0-5" if a < 5 else "5-10" if a < 10 else "10-16" if a < 16 else "16+"


def power_band(r):
    p = r["power"]
    return "unknown" if p < 0 else "<50%" if p < 0.5 else "50-80%" if p < 0.8 else ">=80%"


def report(label, pairs):
    if not pairs:
        return
    o, n = zip(*pairs)
    print(f"  {label:30} n={len(pairs):3}  mean |error| {st.mean(o):5.2f} -> {st.mean(n):5.2f}"
          f"  median {st.median(o):5.2f} -> {st.median(n):5.2f}"
          f"  better {sum(b < a - 1e-9 for a, b in pairs)}, worse {sum(b > a + 1e-9 for a, b in pairs)}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--live", required=True)
    ap.add_argument("--tracks", nargs="+", required=True)
    ap.add_argument("--score", metavar="G0,B", help="score this fixed law instead of fitting (new data)")
    ap.add_argument("--fit-taper", action="store_true",
                    help="fit the running-spin taper (P, S, k) held out, against the current law")
    ap.add_argument("--taper", metavar="P,S,k", help="score this fixed running-spin taper against the old one")
    args = ap.parse_args()
    rows = load_live(args.live) + load_tracks(args.tracks)
    print(f"{len(rows)} first rebounds with side spin, {len(set(r['session'] for r in rows))} sessions or recordings")

    if args.fit_taper or args.taper:
        if args.taper:
            taper = tuple(float(x) for x in args.taper.split(","))
            held = [(r, abs(error(r, CURRENT_LAW)), abs(error(r, CURRENT_LAW, taper))) for r in rows]
            print(f"fixed taper P={taper[0]:.2f} S={taper[1]:.1f} k={taper[2]:.3f} against the old one:")
        else:
            taper = fit_taper(rows)
            print(f"fitted on all: P={taper[0]:.2f} S={taper[1]:.1f} k={taper[2]:.3f}")
            print("\nheld out, one session or recording at a time:")
            held = []
            for session in sorted(set(r["session"] for r in rows)):
                test = [r for r in rows if r["session"] == session]
                t_k = fit_taper([r for r in rows if r["session"] != session])
                held += [(r, abs(error(r, CURRENT_LAW)), abs(error(r, CURRENT_LAW, t_k))) for r in test]
                print(f"  {test[0]['source']:6} {session[:24]:24} n={len(test):3}  P={t_k[0]:.2f} S={t_k[1]:.1f} k={t_k[2]:.3f}")
        held = [h for h in held if h[0]["plain"] * h[0]["spin"] > 0.0]
        bands = (("running spin, by spin-free angle", lambda r: "<20" if angle(r) < 20 else "20-30" if angle(r) < 30
                  else "30-40" if angle(r) < 40 else "40-50" if angle(r) < 50 else "50+"),
                 ("by charge", power_band),
                 ("by arriving speed (heights per second)",
                  lambda r: "<0.8" if r["speed"] < 0.8 else "0.8-1.1" if r["speed"] < 1.1 else ">=1.1"),
                 ("by rail", lambda r: "side" if r["side"] else "end"),
                 ("by source", lambda r: r["source"]))
        for title, key in bands:
            print(f"\n{title}:")
            for value in sorted(set(key(r) for r, _, _ in held)):
                report(value, [(o, n) for r, o, n in held if key(r) == value])
        print()
        report("all running", [(o, n) for _, o, n in held])
        return

    if args.score:
        law = tuple(float(x) for x in args.score.split(","))
        held = [(r, abs(error(r)), abs(error(r, law))) for r in rows]
        print(f"fixed law G0={law[0]:.3f} B={law[1]:.1f}, old law against it:")
    else:
        law = fit(rows)
        print(f"fitted on all: G0={law[0]:.3f} B={law[1]:.1f}")
        print("\nheld out, one session or recording at a time:")
        held = []
        for session in sorted(set(r["session"] for r in rows)):
            test = [r for r in rows if r["session"] == session]
            law_k = fit([r for r in rows if r["session"] != session])
            held += [(r, abs(error(r)), abs(error(r, law_k))) for r in test]
            print(f"  {test[0]['source']:6} {session[:24]:24} n={len(test):3}  G0={law_k[0]:.3f} B={law_k[1]:.1f}"
                  f"  mean |error| {cost(test, None):5.2f} -> {cost(test, law_k):5.2f}")

    for title, key in (("by spin-free angle", band), ("by charge", power_band),
                       ("by arriving speed (heights per second)",
                        lambda r: "<0.8" if r["speed"] < 0.8 else "0.8-1.1" if r["speed"] < 1.1 else ">=1.1"),
                       ("by source", lambda r: r["source"])):
        print(f"\n{title}:")
        for value in sorted(set(key(r) for r, _, _ in held)):
            report(value, [(o, n) for r, o, n in held if key(r) == value])
    print()
    report("all", [(o, n) for _, o, n in held])
    if args.score:
        for r, o, n in sorted(held, key=lambda x: angle(x[0])):
            if angle(r) < 16.0:
                print(f"    {r['source']:6} {r['session'][:10]:10} shot {r['shot']:>4} angle {angle(r):5.1f}"
                      f" spin {r['spin']:+.2f} {'running' if r['plain'] * r['spin'] > 0 else 'check  '}"
                      f" error {error(r):+6.2f} -> {error(r, law):+6.2f}")


if __name__ == "__main__":
    main()
