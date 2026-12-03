"""How much of the tangential slope a center-spin cue ball keeps at its first rail.

    python -I tools/tests/first_rebound_slope.py --live contacts.csv --tracks rebounds.csv...

Two independent sources of first cue-ball rebounds without side spin:
  --live    contacts.csv from rebound_error_map over live-calibration-data/sessions
            (dial or legacy spin only: an unknown spin can hide running spin)
  --tracks  rebounds.csv from fit_ball_physics --engine-report over video tracks
            (rows whose plain mirror misses by more than 30 degrees are two
            rails in a corner and are left out)

The ratio is tan(outgoing) / tan(incoming), both from the rail normal. Below
about 28 degrees every rail keeps 0.68 of the slope. Above it the ratio rises
like a ball that slides along the cushion, which loses a fixed share of the
normal speed from its tangential speed:

    ratio = max(0.68, A - B / tan(incoming))

A and B are chosen with each session or recording held out in turn and scored
on it. The engine column is ReboundCalibration::adjustDirection as it was when
the input files were made.

2026-12-04, 249 rebounds (215 live in 16 sessions, 34 tracked in six
recordings): A=1.055 B=0.205 in every fold. Held out against the engine
before this law, incoming 28-33 degrees 2.88 -> 0.27 (17, all better), 33-40
1.50 -> 0.05 (6), 50 and wider 0.53 -> 0.40 (12). This script applies the law
to the side rails at every angle as well; the engine keeps their own curves
below 26.66 degrees, so judge the side rails there from rebound_error_map.
Errors are drawn minus real outgoing angle, in degrees: positive draws the
rebound too wide (too close to the mirror).
"""
import argparse
import csv
import math
import statistics as st

FLOOR = 0.68
CORNER_DEGREES = 30.0
CENTER = 0.025


def wall_of(nx, ny):
    return "top" if ny > 0.5 else "bottom" if ny < -0.5 else "left" if nx > 0.5 else "right"


def load_live(path):
    rows = []
    with open(path, newline="", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            if (r["contact"] != "1" or r["spin_source"] not in ("dial", "legacy")
                    or abs(float(r["side_spin"])) > CENTER):
                continue
            rows.append(dict(source="live", session=r["session"], shot=r["shot"], wall=r["wall"],
                             power=float(r["power"]), speed=float(r["speed_heights_per_s"]),
                             incoming=float(r["in_deg"]), outgoing=float(r["out_deg"]),
                             engine=float(r["predicted_plain_deg"])))
    return rows


def load_tracks(paths):
    rows = []
    for path in paths:
        with open(path, newline="", encoding="utf-8") as f:
            for r in csv.DictReader(f):
                if (r["index"] != "0" or abs(float(r["mirror_error_deg"])) > CORNER_DEGREES
                        or abs(float(r["spin"])) > CENTER):
                    continue
                mirror = float(r["slope_mirror"])
                if abs(mirror) < 1e-6:
                    continue
                sign = 1.0 if mirror > 0 else -1.0
                rows.append(dict(source="tracks", session=r["recording"].split("tracks_")[-1].split(".csv")[0],
                                 shot=r["shot"], wall=wall_of(float(r["normal_x"]), float(r["normal_y"])),
                                 power=float(r["power"]), speed=float(r["speed"]),
                                 incoming=math.degrees(math.atan(abs(mirror))),
                                 outgoing=math.degrees(math.atan(sign * float(r["slope_measured"]))),
                                 engine=math.degrees(math.atan(sign * float(r["slope_no_spin"])))))
    return rows


def predicted(r, law):
    a, b = law
    t = math.tan(math.radians(r["incoming"]))
    ratio = max(FLOOR, a - b / t) if t > 1e-6 else FLOOR
    return math.degrees(math.atan(ratio * t))


def error(r, law=None):
    drawn = r["engine"] if law is None else predicted(r, law)
    return drawn - r["outgoing"]


def cost(rows, law):
    return st.mean(abs(error(r, law)) for r in rows) if rows else 0.0


def fit(rows):
    use = [r for r in rows if r["incoming"] >= 15.0]
    best, best_law = 1e18, None
    for a in [x / 1000 for x in range(950, 1151, 5)]:
        for b in [x / 1000 for x in range(100, 351, 5)]:
            c = cost(use, (a, b))
            if c < best:
                best, best_law = c, (a, b)
    return best_law


def report(label, triples):
    if not triples:
        return
    o = [abs(x) for _, x, _ in triples]
    n = [abs(y) for _, _, y in triples]
    print(f"  {label:26} n={len(triples):3}  mean |error| {st.mean(o):5.2f} -> {st.mean(n):5.2f}"
          f"  max {max(o):5.2f} -> {max(n):5.2f}"
          f"  better {sum(b < a - 0.05 for a, b in zip(o, n))}, worse {sum(b > a + 0.05 for a, b in zip(o, n))}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--live", required=True)
    ap.add_argument("--tracks", nargs="+", required=True)
    ap.add_argument("--rails", choices=("end", "side", "all"), default="all",
                    help="rails scored (the fit always uses every rail)")
    ap.add_argument("--score", metavar="A,B", help="score this fixed law instead of fitting")
    args = ap.parse_args()
    rows = load_live(args.live) + load_tracks(args.tracks)
    print(f"{len(rows)} first center-spin rebounds, {len(set(r['session'] for r in rows))} sessions or recordings")
    scored = lambda r: (args.rails == "all" or (args.rails == "end") == (r["wall"] in ("top", "bottom")))

    if args.score:
        law = tuple(float(x) for x in args.score.split(","))
        held = [(r, error(r), error(r, law)) for r in rows if scored(r)]
        print(f"fixed law A={law[0]:.3f} B={law[1]:.3f}")
    else:
        law = fit(rows)
        print(f"fitted on all: A={law[0]:.3f} B={law[1]:.3f}"
              f" (0.68 up to {math.degrees(math.atan(law[1] / (law[0] - FLOOR))):.1f} degrees)")
        print("\nheld out, one session or recording at a time:")
        held = []
        for session in sorted(set(r["session"] for r in rows)):
            test = [r for r in rows if r["session"] == session]
            law_k = fit([r for r in rows if r["session"] != session])
            held += [(r, error(r), error(r, law_k)) for r in test if scored(r)]
            print(f"  {test[0]['source']:6} {session[:24]:24} n={len(test):3}  A={law_k[0]:.3f} B={law_k[1]:.3f}"
                  f"  mean |error| {cost(test, None):5.2f} -> {cost(test, law_k):5.2f}")

    bands = (("by incoming angle", lambda r: "<20" if r["incoming"] < 20 else "20-28" if r["incoming"] < 28
              else "28-33" if r["incoming"] < 33 else "33-40" if r["incoming"] < 40
              else "40-50" if r["incoming"] < 50 else "50+"),
             ("by rail", lambda r: r["wall"]),
             ("by charge", lambda r: "unknown" if r["power"] < 0 else "<50%" if r["power"] < 0.5
              else "50-80%" if r["power"] < 0.8 else ">=80%"),
             ("by arriving speed (heights per second)",
              lambda r: "<0.8" if r["speed"] < 0.8 else "0.8-1.1" if r["speed"] < 1.1 else ">=1.1"),
             ("by source", lambda r: r["source"]))
    for title, key in bands:
        print(f"\n{title}:")
        for value in sorted(set(key(r) for r, _, _ in held)):
            report(value, [t for t in held if key(t[0]) == value])
    print()
    report("all", held)
    print("\nrows at 28 degrees and wider:")
    for r, o, n in sorted(held, key=lambda t: t[0]["incoming"]):
        if r["incoming"] >= 28.0:
            print(f"    {r['source']:6} {r['session'][:10]:10} shot {r['shot']:>4} {r['wall']:6}"
                  f" in {r['incoming']:5.1f} out {r['outgoing']:5.1f} charge {r['power']:5.2f}"
                  f" speed {r['speed']:4.2f}  error {o:+6.2f} -> {n:+6.2f}")


if __name__ == "__main__":
    main()
