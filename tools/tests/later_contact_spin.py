"""Side spin at the third and later rail contacts, by outgoing angle.

    python -I tools/tests/later_contact_spin.py --live contacts.csv --tracks rebounds.csv...

Two independent sources of cue-ball rebounds with a dial-read side spin:
  --live    contacts.csv from rebound_error_map over live-calibration-data/sessions
  --tracks  rebounds.csv from fit_ball_physics --engine-report over video tracks
            (rows whose plain mirror misses by more than 30 degrees are two
            rails in a corner and are left out)

ReboundCalibration::applySideSpin adds gain * spin to the outgoing slope
(tangent over normal component) of the spin-free rebound. The gain each
rebound needed is (measured slope - spin-free slope) / spin.

The law tested here, for the third contact (two before it):
    running spin (it widens the rebound): G * clamp((Z - a) / (Z - P), -0.5, 1)
    check spin (it narrows it):           C3
and for the fourth and later contacts with check spin: C4. Here a is the
spin-free outgoing angle from the normal. Running spin at the fourth contact
and later is left as it is (no data). With --top-second the running law also
covers a second contact on the top rail.

2026-12-03, 81 rebounds (45 live in eight sessions, 36 tracked in three
recordings), --top-second: G=0.240 P=37 Z=50.5 C3=0.315 C4=0.245 on all, the
same within 0.005 in every fold. Held out: mean error 1.33 -> 0.89 degrees,
median 0.63 -> 0.22, better on 59 and worse on 19; second top-rail running
1.35 -> 0.55 (13), third running 1.28 -> 0.84 (44), better in every speed band.

--score 0.240,37,50.5,0.315,0.245 on the unseen 2026-12-03 19-30-04 session:
three live rebounds, all better (1.22 -> 0.53, 2.18 -> 0.07, and 9.88 -> 6.88
for a slow ball at 0.34 heights per second); its tracked rebounds had none in
the law's range.

Each session or recording is held out in turn: the parameters are chosen on
the others and scored on it. The error is the angle between the predicted
and measured outgoing directions, in degrees.
"""
import argparse
import csv
import math
import statistics as st

CORNER_DEGREES = 30.0

# The law in ReboundCalibration.cpp before this fit.
OLD_RUNNING = 0.1379
OLD_CHECK = 0.2751


def load_live(path):
    rows = []
    with open(path, newline="", encoding="utf-8") as f:
        for r in csv.DictReader(f):
            if r["spin_source"] != "dial" or abs(float(r["side_spin"])) <= 0.025:
                continue
            n = (float(r["normal_x"]), float(r["normal_y"]))
            p = (float(r["plain_x"]), float(r["plain_y"]))
            o = (float(r["observed_x"]), float(r["observed_y"]))
            t = (n[1], -n[0])
            pn, on = p[0] * n[0] + p[1] * n[1], o[0] * n[0] + o[1] * n[1]
            if pn <= 1e-6 or on <= 1e-6:
                continue
            rows.append(dict(source="live", session=r["session"], shot=r["shot"], prior=int(r["contact"]) - 1,
                             top=r["wall"] == "top",
                             spin=float(r["side_spin"]), speed=float(r["speed_heights_per_s"]), plain=(p[0] * t[0] + p[1] * t[1]) / pn,
                             measured=(o[0] * t[0] + o[1] * t[1]) / on))
    return rows


def load_tracks(paths):
    rows = []
    for path in paths:
        with open(path, newline="", encoding="utf-8") as f:
            for r in csv.DictReader(f):
                if abs(float(r["mirror_error_deg"])) > CORNER_DEGREES or abs(float(r["spin"])) <= 0.025:
                    continue
                rows.append(dict(source="tracks", session=r["recording"].split("tracks_")[-1].split(".csv")[0],
                                 shot=r["shot"], prior=int(r["index"]), spin=float(r["spin"]), speed=float(r["speed"]),
                                 top=float(r["normal_y"]) > 0.0,
                                 plain=float(r["slope_no_spin"]), measured=float(r["slope_measured"])))
    return rows


def widens(r):
    return r["plain"] * r["spin"] > 0.0


def angle(r):
    return math.degrees(math.atan(abs(r["plain"])))


# With --top-second the law also covers running spin at a second contact on
# the top rail, which had its own small gain.
TOP_SECOND = False
OLD_SECOND_TOP = 0.0914


def in_law(r):
    return widens(r) and (r["prior"] == 2 or (TOP_SECOND and r["prior"] == 1 and r["top"]))


def old_gain(r):
    if widens(r):
        base = OLD_SECOND_TOP if r["prior"] == 1 else OLD_RUNNING
        return base * max(-0.5, 1.0 - max(0.0, angle(r) - 42.0) / 10.0)
    return OLD_CHECK  # Every check row here is beyond 5 degrees, where the blend is full.


def new_gain(r, law):
    G, P, Z, C3, C4 = law
    if in_law(r):
        return G * min(1.0, max(-0.5, (Z - angle(r)) / (Z - P)))
    if widens(r):
        return old_gain(r)
    return C3 if r["prior"] == 2 else C4


def error(r, gain):
    """Degrees between the measured and predicted outgoing directions; positive: measured wider."""
    predicted = r["plain"] + gain * r["spin"]
    sign = 1.0 if r["plain"] >= 0.0 else -1.0
    return sign * math.degrees(math.atan(r["measured"]) - math.atan(predicted))


def cost(rows, law):
    return st.mean(abs(error(r, new_gain(r, law))) for r in rows) if rows else 0.0


def fit(rows):
    run = [r for r in rows if in_law(r)]
    best_run, best = None, 1e18
    for G in [x / 1000 for x in range(150, 351, 5)]:
        for P in range(24, 45):
            for Z in [x / 2 for x in range(88, 113)]:
                if Z <= P + 2:
                    continue
                c = cost(run, (G, P, Z, 0, 0))
                if c < best:
                    best, best_run = c, (G, P, Z)
    grid = [x / 1000 for x in range(150, 401, 5)]
    c3 = [r for r in rows if not widens(r) and r["prior"] == 2]
    c4 = [r for r in rows if not widens(r) and r["prior"] >= 3]
    C3 = min(grid, key=lambda g: cost(c3, (0, 0, 1, g, 0))) if c3 else OLD_CHECK
    C4 = min(grid, key=lambda g: cost(c4, (0, 0, 1, 0, g))) if c4 else OLD_CHECK
    return (*best_run, C3, C4)


def summary(label, rows, law):
    old = [abs(error(r, old_gain(r))) for r in rows]
    new = [abs(error(r, new_gain(r, law))) for r in rows]
    if not rows:
        return
    better = sum(n < o - 1e-9 for n, o in zip(new, old))
    worse = sum(n > o + 1e-9 for n, o in zip(new, old))
    print(f"  {label:34} n={len(rows):3}  mean |error| {st.mean(old):5.2f} -> {st.mean(new):5.2f}"
          f"  median {st.median(old):5.2f} -> {st.median(new):5.2f}  better {better}, worse {worse}")


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--live", required=True)
    ap.add_argument("--tracks", nargs="+", required=True)
    ap.add_argument("--top-second", action="store_true")
    ap.add_argument("--score", metavar="G,P,Z,C3,C4",
                    help="score this fixed law on the given rows instead of fitting (new data)")
    args = ap.parse_args()
    global TOP_SECOND
    TOP_SECOND = args.top_second
    rows = [r for r in load_live(args.live) + load_tracks(args.tracks)
            if r["prior"] >= 2 or (TOP_SECOND and r["prior"] == 1 and r["top"] and widens(r))]
    groups = {
        "second top, running spin": lambda r: r["prior"] == 1,
        "third, running spin": lambda r: r["prior"] == 2 and widens(r),
        "third, check spin": lambda r: r["prior"] == 2 and not widens(r),
        "fourth+, check spin": lambda r: r["prior"] >= 3 and not widens(r),
    }
    if args.score:
        law = tuple(float(x) for x in args.score.split(","))
        print(f"fixed law G={law[0]:.3f} P={law[1]} Z={law[2]:.1f}  C3={law[3]:.3f}  C4={law[4]:.3f}, old law against it:")
        for name, test in list(groups.items()) + [("all", lambda r: True)]:
            for src in ("live", "tracks"):
                summary(f"{name}, {src}", [r for r in rows if test(r) and r["source"] == src], law)
        for r in sorted(rows, key=lambda r: (r["source"], r["prior"], angle(r))):
            print(f"    {r['source']:6} shot {r['shot']:>4} contact {r['prior'] + 1} {'running' if widens(r) else 'check  '}"
                  f" angle {angle(r):5.1f}  speed {r['speed']:.2f}  error {error(r, old_gain(r)):+6.2f} -> {error(r, new_gain(r, law)):+6.2f}")
        return
    law = fit(rows)
    print(f"fitted on all: G={law[0]:.3f} P={law[1]} Z={law[2]:.1f}  C3={law[3]:.3f}  C4={law[4]:.3f}")
    for name, test in groups.items():
        summary(name + " (in-sample)", [r for r in rows if test(r)], law)

    print("\nheld out, one session or recording at a time:")
    held = []
    for session in sorted(set(r["session"] for r in rows)):
        test = [r for r in rows if r["session"] == session]
        train = [r for r in rows if r["session"] != session]
        law_k = fit(train)
        for r in test:
            held.append((r, abs(error(r, old_gain(r))), abs(error(r, new_gain(r, law_k)))))
        old = st.mean(abs(error(r, old_gain(r))) for r in test)
        new = st.mean(abs(error(r, new_gain(r, law_k))) for r in test)
        src = test[0]["source"]
        print(f"  {src:6} {session[:24]:24} n={len(test):2}  law G={law_k[0]:.3f} P={law_k[1]} Z={law_k[2]:.1f}"
              f" C3={law_k[3]:.3f} C4={law_k[4]:.3f}  mean |error| {old:5.2f} -> {new:5.2f}")
    print("\nheld out by arriving speed (table heights per second), all groups:")
    for low, high in ((0.0, 0.8), (0.8, 1.1), (1.1, 9.9)):
        sel = [(o, n) for r, o, n in held if low <= r["speed"] < high]
        if sel:
            o, n = zip(*sel)
            print(f"  speed {low:.1f}-{high:.1f}  n={len(sel):3}  mean |error| {st.mean(o):5.2f} -> {st.mean(n):5.2f}"
                  f"  median {st.median(o):5.2f} -> {st.median(n):5.2f}"
                  f"  better {sum(b < a - 1e-9 for a, b in sel)}, worse {sum(b > a + 1e-9 for a, b in sel)}")
    print("\nheld out, pooled:")
    for name, test in list(groups.items()) + [("all", lambda r: True)]:
        for src in ("live", "tracks", None):
            sel = [(o, n) for r, o, n in held if test(r) and (src is None or r["source"] == src)]
            if not sel:
                continue
            o, n = zip(*sel)
            print(f"  {name:22} {src or 'both':6} n={len(sel):3}  mean |error| {st.mean(o):5.2f} -> {st.mean(n):5.2f}"
                  f"  median {st.median(o):5.2f} -> {st.median(n):5.2f}"
                  f"  better {sum(b < a - 1e-9 for a, b in sel)}, worse {sum(b > a + 1e-9 for a, b in sel)}")


if __name__ == "__main__":
    main()
