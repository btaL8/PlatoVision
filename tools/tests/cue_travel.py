"""Measure how far the cue ball travels for a given charge, from track_export CSVs.

    python -I cue_travel.py <tracks.csv>...

Uses only the cue ball, before it comes within reach of another ball. Rails
are the cue-center contact lines of ReboundCalibration::contactBounds. For
every leg between rails it fits the speed against the distance travelled
(v^2 falls linearly with distance under a constant slowing), and at every
rail the speed kept (out/in, from the two legs extrapolated to the rail).

Prints:
  - slowing on the cloth by speed band (table heights/s^2),
  - speed kept at a rail by rail number and approach speed,
  - launch speed against charge,
  - per shot, the travel budget the engine's model implies (rest distance
    if no rails were in the way), for refitting shotTravelDistance and
    cushionTravelRetention.
"""
import csv
import math
import statistics as st
import sys


def contact_lines(x, y, w, h):
    left = 0.5 * ((x + 0.03363165 * w) + (x + 0.044321 * w))
    right = x + 0.95295542 * w
    top = 0.5 * ((y + 0.01471454 * h) + (y + 0.016464 * h))
    bottom = 0.5 * ((y + 0.97702868 * h) + (y + 0.972215 * h))
    return left, right, top, bottom


def load(path):
    shots = {}
    for r in csv.reader(open(path)):
        if not r or r[0] == "kind":
            continue
        if r[0] == "shot":
            shots[r[1]] = {
                "file": path, "id": r[1], "t0": float(r[2]),
                "rect": tuple(int(v) for v in r[3:7]), "R": float(r[7]),
                "power": float(r[8]), "tip": None if r[9] == "nan" else (float(r[9]), float(r[10])),
                "balls": {}, "cue": None, "pos": {}, "end": {}}
        elif r[0] == "ball":
            s = shots[r[1]]
            s["balls"][r[2]] = (float(r[4]), float(r[5]))
            if r[3] == "1":
                s["cue"] = r[2]
        elif r[0] == "pos":
            shots[r[1]]["pos"].setdefault(r[2], []).append((float(r[3]), float(r[4]), float(r[5])))
        elif r[0] == "end":
            shots[r[1]]["end"][r[2]] = r[3]
    return list(shots.values())


def cue_path(s):
    """Cue samples before the first ball contact, and whether it stopped there."""
    R = s["R"]
    cue = s["cue"]
    samples = s["pos"].get(cue, [])
    others = [p for b, p in s["balls"].items() if b != cue]
    out = []
    for t, x, y in samples:
        if any(math.hypot(x - ox, y - oy) < 2.3 * R for ox, oy in others):
            return out, False
        out.append((t - s["t0"], x, y))
    return out, s["end"].get(cue) == "rest"


def split_legs(path, lines, R):
    left, right, top, bottom = lines
    legs, rails, current, in_zone = [], [], [], False
    for t, x, y in path:
        d = {"left": x - left, "right": right - x, "top": y - top, "bottom": bottom - y}
        rail = min(d, key=d.get)
        zone = d[rail] < 1.2 * R
        if zone and not in_zone:
            legs.append(current)
            rails.append(rail)
            current = []
        in_zone = zone
        if not zone:
            current.append((t, x, y))
    legs.append(current)
    return legs, rails


def leg_speeds(leg):
    """(distance along the leg, speed) from 3-frame differences."""
    out, s = [], 0.0
    for i in range(1, len(leg)):
        s += math.hypot(leg[i][1] - leg[i - 1][1], leg[i][2] - leg[i - 1][2])
        if i >= 2 and leg[i][0] > leg[i - 2][0]:
            v = math.hypot(leg[i][1] - leg[i - 2][1], leg[i][2] - leg[i - 2][2]) / (leg[i][0] - leg[i - 2][0])
            out.append((s - 0.5 * math.hypot(leg[i][1] - leg[i - 1][1], leg[i][2] - leg[i - 1][2]), v, leg[i][0]))
    return out


def line_fit(xs, ys):
    n = len(xs)
    mx, my = sum(xs) / n, sum(ys) / n
    sxx = sum((x - mx) ** 2 for x in xs)
    if sxx <= 0:
        return None
    b = sum((x - mx) * (y - my) for x, y in zip(xs, ys)) / sxx
    return my - b * mx, b


def main(files):
    shots = [s for f in files for s in load(f)]
    slowing, kept, launches, budgets = [], [], [], []
    for s in shots:
        if s["cue"] is None or s["power"] < 0:
            continue
        x, y, w, h = s["rect"]
        H, R = float(h), s["R"]
        path, stopped = cue_path(s)
        if len(path) < 6:
            continue
        lines = contact_lines(x, y, w, h)
        legs, rails = split_legs(path, lines, R)
        fits = []
        for k, leg in enumerate(legs):
            sp = leg_speeds(leg)
            if len(sp) < 4:
                fits.append(None)
                continue
            # v^2 against distance: slope -2a.
            f = line_fit([d for d, _, _ in sp], [v * v for _, v, _ in sp])
            length = sum(math.hypot(leg[i][1] - leg[i - 1][1], leg[i][2] - leg[i - 1][2]) for i in range(1, len(leg)))
            fits.append((f, length, st.median(v for _, v, _ in sp), sp))
            if f and f[1] < 0:
                slowing.append((st.median(v for _, v, _ in sp) / H, -0.5 * f[1] / H, k, s["file"]))
        # Speed kept at each rail: the two legs' v^2 lines at the rail.
        for k in range(len(rails)):
            a, b = (fits[k], fits[k + 1]) if k + 1 < len(fits) else (None, None)
            if not a or not b or not a[0] or not b[0]:
                continue
            v_in2 = a[0][0] + a[0][1] * (a[1] + 1.2 * R)
            v_out2 = b[0][0] - b[0][1] * 1.2 * R
            if v_in2 > 0 and v_out2 > 0:
                kept.append((k, math.sqrt(v_in2) / H, math.sqrt(v_out2 / v_in2), s["file"]))
        # Launch: the first leg's speed at its start.
        if fits and fits[0] and fits[0][0] and fits[0][0][0] > 0:
            launches.append((s["power"], math.sqrt(fits[0][0][0]) / H, s["file"]))
        # Distance along the path from the rest spot, and where each rail
        # was touched (the sample nearest that rail's contact line).
        rest = s["balls"][s["cue"]]
        cumulative, total, previous = [], 0.0, rest
        for t, px, py in path:
            total += math.hypot(px - previous[0], py - previous[1])
            cumulative.append(total)
            previous = (px, py)
        left, right, top, bottom = lines
        contacts, best, in_zone = [], None, False
        for i, (t, px, py) in enumerate(path):
            d = {"left": px - left, "right": right - px, "top": py - top, "bottom": bottom - py}
            rail = min(d, key=d.get)
            zone = d[rail] < 1.2 * R
            if zone and (best is None or not in_zone or d[rail] < best[1]):
                best = (cumulative[i], d[rail]) if not in_zone or best is None or d[rail] < best[1] else best
            if not zone and in_zone and best is not None:
                contacts.append(best[0])
                best = None
            in_zone = zone
        last = next((f for f in reversed(fits) if f and f[0]), None)
        end_speed = 0.0 if stopped else (st.median(v for _, v, _ in last[3][-3:]) if last else None)
        budgets.append({"file": s["file"], "id": s["id"], "power": s["power"], "tip": s["tip"], "stopped": stopped,
                        "travelled": total / H, "contacts": [c / H for c in contacts],
                        "end_speed": None if end_speed is None else end_speed / H})

    print("slowing on the cloth, table heights/s^2 (v^2 against distance within a leg)")
    for lo, hi in ((0, 0.4), (0.4, 0.8), (0.8, 1.2), (1.2, 1.6), (1.6, 9)):
        g = [a for v, a, _, _ in slowing if lo <= v < hi]
        if g:
            print(f"  speed {lo:.1f}-{hi:.1f} H/s  n={len(g):3d}  median {st.median(g):.3f}")
    print("speed kept at a rail (out/in)")
    for k in range(4):
        g = [r for kk, v, r, _ in kept if min(kk, 3) == k]
        if g:
            print(f"  rail {k + 1}{'+' if k == 3 else ' '} n={len(g):3d}  median {st.median(g):.3f}")
    for lo, hi in ((0, 0.8), (0.8, 1.4), (1.4, 9)):
        g = [r for _, v, r, _ in kept if lo <= v < hi]
        if g:
            print(f"  approach {lo:.1f}-{hi:.1f} H/s  n={len(g):3d}  median {st.median(g):.3f}")
    print("launch speed against charge")
    for lo, hi in ((0, 0.5), (0.5, 0.8), (0.8, 0.95), (0.95, 1.01)):
        g = [v for p, v, _ in launches if lo <= p < hi]
        if g:
            print(f"  power {lo:.2f}-{hi:.2f}  n={len(g):3d}  median {st.median(g):.3f} H/s")
    # The cloth law a = c + k v, through the medians of the speed bands: a
    # single leg's slowing is noisy (a few frames, jittered time stamps).
    bands = [(lo, hi) for lo, hi in ((0, 0.4), (0.4, 0.8), (0.8, 1.2), (1.2, 1.6))]
    centers = [(st.median(v for v, _, _, _ in slowing if lo <= v < hi), st.median(a for v, a, _, _ in slowing if lo <= v < hi))
               for lo, hi in bands if any(lo <= v < hi for v, _, _, _ in slowing)]
    c, k = line_fit([v for v, _ in centers], [a for _, a in centers])
    rail_keep = st.median(r for _, v, r, _ in kept)
    print(f"rail speed kept, all rails: median {rail_keep:.3f}")
    print(f"cloth law: slowing = {c:.3f} + {k:.3f} * speed (table heights, seconds)")

    def remaining(v):
        """Distance to rest from speed v under a = c + k v."""
        if v <= 0:
            return 0.0
        if c <= 1e-6:
            return v / k
        return v / k - (c / (k * k)) * math.log(1.0 + k * v / c)

    usable = [b for b in budgets if b["end_speed"] is not None and b["travelled"] > 0.3]

    def implied_budget(b, keep):
        # The engine's model: a distance budget used up along the path and
        # multiplied by `keep` at every rail. Walk back from the end, where
        # the budget left is the distance the ball still had to go.
        budget = remaining(b["end_speed"])
        position = b["travelled"]
        for contact in reversed(b["contacts"]):
            budget += position - contact
            budget /= keep
            position = contact
        return budget + position

    def band(p):
        return 0 if p < 0.8 else 1 if p < 0.95 else 2

    fixed_keep = "--measured-keep" in sys.argv
    given_keep = next((float(a.split("=", 1)[1]) for a in sys.argv if a.startswith("--keep=")), None)

    def budget_at(f, p):
        return f[0] + f[1] * p + (f[2] * p * p if len(f) > 2 else 0.0)

    def fit_model(train):
        """Rail keep and budget by charge (linear in power) for the training shots.
        With --measured-keep the rail keep is the measured speed ratio (under a
        slowing proportional to speed the distance left scales with speed)."""
        best = None
        choices = [given_keep] if given_keep else [round(rail_keep * 100) / 100.0] if fixed_keep else [i / 100.0 for i in range(70, 111)]
        for keep in choices:
            pts = [(b["power"], implied_budget(b, keep)) for b in train]
            if "--quadratic" in sys.argv:
                import numpy as np
                q = np.polyfit([p for p, _ in pts], [y for _, y in pts], 2)
                f2 = (float(q[2]), float(q[1]), float(q[0]))
            else:
                f2 = line_fit([p for p, _ in pts], [y for _, y in pts]) if len(set(round(p, 2) for p, _ in pts)) > 1 else (st.median(y for _, y in pts), 0.0)
            err = sum(abs(math.log(max(1e-3, y) / max(1e-3, budget_at(f2, p)))) for p, y in pts)
            if best is None or err < best[0]:
                best = (err, keep, f2)
        return best[1], best[2]

    def engine_budget(p, height_ratio):
        # Current ReboundCalibration::shotTravelDistance, in table heights.
        return (3.41451 * p - 0.65750) * height_ratio

    # The power reference span is the contact-line height of the reference
    # geometry: (1959.5 - 675.5) / 1360 of the table height.
    ref = (1959.5 - 675.5) / 1360.0

    def predicted_travel(b, budget0, keep):
        """Where the model puts the stop, walking forward through the measured rails."""
        budget, position = budget0, 0.0
        for contact in b["contacts"]:
            leg = contact - position
            if budget <= leg:
                return position + budget
            budget = (budget - leg) * keep
            position = contact
        return position + budget

    def score(shots, budget_of, keep):
        stop_err, short = [], 0
        for b in shots:
            travel = predicted_travel(b, budget_of(b["power"]), keep)
            truth = b["travelled"] + remaining(b["end_speed"]) if not b["stopped"] else b["travelled"]
            stop_err.append(travel - truth)
            if not b["stopped"] and travel < b["travelled"]:
                short += 1
        return stop_err, short

    files = sorted(set(b["file"] for b in usable))
    if "--fixed" in sys.argv:
        # No fitting: the law in ReboundCalibration.cpp now against the one
        # before 2026-12-02, on every recording as it is.
        laws = {"old": (lambda p: engine_budget(p, ref), 0.85939),
                "now": (lambda p: (2.54538 * p - 0.24253) * ref, 1.0)}

        def summary(label, group):
            if not group:
                return
            parts = []
            for name, (budget_of, keep) in laws.items():
                err, short = score(group, budget_of, keep)
                parts.append(f"{name} median |error| {st.median(abs(e) for e in err):.3f} mean signed {st.mean(err):+.3f} ended early {short}")
            print(f"  {label:34s} n={len(group):3d}  " + " | ".join(parts))

        def spin(b):
            t = b["tip"]
            if t is None:
                return "no dial"
            return "center" if abs(t[0]) < 0.15 and abs(t[1]) < 0.15 else "spin"

        print("\nfixed laws, table heights (error: predicted stop minus measured)")
        for f in files:
            group = [b for b in usable if b["file"] == f]
            summary(f.split("/")[-1], group)
            for lo, hi in ((0, 0.5), (0.5, 0.8), (0.8, 0.95), (0.95, 1.01)):
                summary(f"    power {lo:.2f}-{hi:.2f}", [b for b in group if lo <= b["power"] < hi])
            for kind in ("center", "spin"):
                summary(f"    {kind}", [b for b in group if spin(b) == kind])
            summary("    stopped after a rail", [b for b in group if b["stopped"] and b["contacts"]])
        return
    print("\nheld-out recordings: predicted stop distance minus the measured one (table heights);")
    print("for shots that reached a ball, the measured one adds the distance its speed still carried")
    rows = []
    for held in files:
        train = [b for b in usable if b["file"] != held]
        test = [b for b in usable if b["file"] == held]
        keep, f2 = fit_model(train)
        new_err, new_short = score(test, lambda p: budget_at(f2, p), keep)
        old_err, old_short = score(test, lambda p: engine_budget(p, ref), 0.85939)
        rows.append((held, keep, f2, new_err, old_err, new_short, old_short, len(test)))
        print(f"  {held.split('/')[-1]}: n={len(test)} fitted keep {keep:.2f}, budget {f2[0]:.3f} + {f2[1]:.3f} p;"
              f" |error| median new {st.median(abs(e) for e in new_err):.3f} H vs current {st.median(abs(e) for e in old_err):.3f} H;"
              f" mean signed new {st.mean(new_err):+.3f} vs current {st.mean(old_err):+.3f};"
              f" ended before the ball got there: new {new_short} current {old_short}")
    all_new = [e for r in rows for e in r[3]]
    all_old = [e for r in rows for e in r[4]]
    print(f"  all held-out: |error| median new {st.median(abs(e) for e in all_new):.3f} H vs current {st.median(abs(e) for e in all_old):.3f} H;"
          f" p90 new {sorted(abs(e) for e in all_new)[int(0.9 * len(all_new))]:.3f} vs current {sorted(abs(e) for e in all_old)[int(0.9 * len(all_old))]:.3f};"
          f" ended early new {sum(r[5] for r in rows)} vs current {sum(r[6] for r in rows)} of {sum(r[7] for r in rows)}")
    for lo, hi in ((0, 0.8), (0.8, 0.95), (0.95, 1.01)):
        sn = [e for r in rows for e, b in zip(r[3], [b for b in usable if b["file"] == r[0]]) if lo <= b["power"] < hi]
        so = [e for r in rows for e, b in zip(r[4], [b for b in usable if b["file"] == r[0]]) if lo <= b["power"] < hi]
        if sn:
            print(f"    power {lo:.2f}-{hi:.2f}: mean signed new {st.mean(sn):+.3f} vs current {st.mean(so):+.3f}")
        n = [abs(e) for r in rows for e, b in zip(r[3], [b for b in usable if b["file"] == r[0]]) if lo <= b["power"] < hi]
        o = [abs(e) for r in rows for e, b in zip(r[4], [b for b in usable if b["file"] == r[0]]) if lo <= b["power"] < hi]
        if n:
            print(f"    power {lo:.2f}-{hi:.2f}: n={len(n)} median |error| new {st.median(n):.3f} vs current {st.median(o):.3f} H")
    # Shots where the ball stopped without touching a ball need no cloth law
    # for their truth: the measured stop is the answer.
    stops = [(e_new, e_old, b) for r in rows
             for e_new, e_old, b in zip(r[3], r[4], [b for b in usable if b["file"] == r[0]]) if b["stopped"]]
    clean = [(n, o) for n, o, b in stops if b["contacts"]]
    if clean:
        print(f"    stopped after a rail: n={len(clean)} median |error| new {st.median(abs(n) for n, _ in clean):.3f}"
              f" vs current {st.median(abs(o) for _, o in clean):.3f} H; mean signed new {st.mean(n for n, _ in clean):+.3f}"
              f" vs current {st.mean(o for _, o in clean):+.3f}")
    for e_new, e_old, b in stops:
        print(f"    stopped: {b['file'].split('/')[-1]} shot {b['id']} power {b['power']:.2f} rails {len(b['contacts'])}"
              f" travelled {b['travelled']:.2f} H; error new {e_new:+.2f} current {e_old:+.2f}")
    keep, f2 = fit_model(usable)
    print(f"\nfitted on all: rail keep {keep:.2f}; budget coefficients of 1, p, p^2: table heights {[round(v, 4) for v in f2]}"
          f" = reference spans {[round(v / ref, 5) for v in f2]}")
    print("  powers in the data:", sorted(round(b["power"], 2) for b in usable))


if __name__ == "__main__":
    main([a for a in sys.argv[1:] if not a.startswith("--")])
