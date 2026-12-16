"""Find each match's errors: where the drawn line and the balls first part, why, and by how much.

    python tools/shot_diagnosis.py [--matches 46 47] [--all] [--engine x64/Release/PlatoVision.exe]

For every owner stroke («دورك» badge settled) of the matches in MatchLogs:
- shown: the line logged live just before the stroke (or, where the live log has none, the one the replay of
  the recording drew, marked rebuilt);
- now: the line the engine given by --engine draws from the same readings (PlatoVision --predict-strokes);
- what happened: every ball's track (track_export).
The first point where a ball leaves its line is found frame by frame, with its size and place. Its cause is
looked for by playing the stroke again with the aim and the charge a little off: a change as small as the
readings' own error that puts the line on the balls says the stroke was sensitive (most often on the edge of a
step of the game, which this does not prove); a larger one names the aim or the charge; none leaves the balls'
centers, the spin, the laws and the contact, which are not told apart. The struck ball stands where the line
was drawn from, the others where the tracks saw them at rest before the stroke; a ball lost within 110 px of a
pocket counts as potted, and one whose track was lost is not measured.

This only measures. It writes to MatchLogs/تشخيص and never to a profile, a law or the live learning. Match 39
is held out of the totals (kept for a final check, 2026-12-14). Only the standard library is needed.
"""
import argparse
import csv
import html
import json
import math
import subprocess
import sys
import tempfile
from collections import Counter, namedtuple
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import match_logs as ml  # noqa: E402

FOLDER = "تشخيص"
FORMAT = "shot-diagnosis-v2"
HELD_OUT = {39}
TOLERANCE = 6.0            # px off the line; a resting ball is read to 1 px, a fast one to 2-3
STRUCK_TOLERANCE = 10.0    # the struck ball, half a ball's radius
GOOD_DEGREES = 2.0
AIM_SIGMA, CHARGE_SIGMA = 0.045, 0.25     # the readings' own error: degrees, percent of the launch speed
EDGE_SIZE = 1.6            # a change this many sigmas or less is within the readings' error
AIMS = (0.0, 0.03, -0.03, 0.06, -0.06, 0.1, -0.1, 0.15, -0.15, 0.2, -0.2, 0.3, -0.3, 0.5, -0.5)
CHARGES = (0.0, 0.15, -0.15, 0.3, -0.3, 0.5, -0.5, 0.8, -0.8, 1.2, -1.2, 2.0, -2.0)
POCKETS = [(199.43, 644.34), (878.00, 644.35), (199.45, 1988.26), (878.03, 1988.29), (180.65, 1316.22), (896.82, 1316.15)]
FELT = (190, 638, 698, 1360)
LINES = (226.61, 851.12, 672.1, 1958.31)  # left, right, top, bottom
KINDS = {0: "start", 1: "ball", 2: "wall", 3: "pocket", 4: "rest", 5: "bend"}
CUTS = ("كاملة <15°", "متوسطة 15-45°", "رفيعة 45-65°", "رفيعة جدًا >65°", ml.UNKNOWN)
CAUSES = {
    "ok": "مطابقة",
    "edge": "ضربة حساسة: فرق ضمن دقة القراءة يقلبها",
    "aim": "قراءة اتجاه العصا",
    "charge": "قراءة الشحن",
    "rail": "ارتداد البيضاء",
    "before": "البيضاء قبل أي حدث",
    "small": "فرق زاوية صغير (≤2°) كبر مع المسافة",
    "contact": "التصادم أو مراكز الكرات أو السبين (لا يفسّره الاتجاه ولا الشحن)",
    "struck_rail": "ارتداد الكرة المستهدفة",
    "travel": "مسافة التوقف",
    "pocket": "فم الجيب",
    "other_ball": "أصابت البيضاء كرة أخرى أو لم تصب",
    "tracking": "المسار المرصود ناقص",
}

# One try of the engine: the aim and the charge moved by this much, how far the cue ball then is from its
# line at worst (px), and the struck ball's first direction (degrees; None: not struck).
Trial = namedtuple("Trial", "aim_deg charge_percent cue_px struck_deg")


def counts_in_totals(match):
    return match not in HELD_OUT


# ---- geometry ----

def walk(line, points):
    """Follow tracked points (t, x, y) along a drawn line [(x, y, kind)], never backwards."""
    legs, s = [], 0.0
    for a, b in zip(line, line[1:]):
        n = math.hypot(b[0] - a[0], b[1] - a[1])
        legs.append((s, n, a, b))
        s += n
    out, at, last = [], 0.0, None
    for t, x, y in points:
        moved = math.hypot(x - last[0], y - last[1]) if last else 0.0
        best = None
        for i, (s0, n, a, b) in enumerate(legs):
            if n <= 0 or s0 + n < at - 8 or s0 > at + 1.6 * moved + 60:
                continue
            f = max(0.0, min(1.0, ((x - a[0]) * (b[0] - a[0]) + (y - a[1]) * (b[1] - a[1])) / (n * n)))
            d = math.hypot(x - a[0] - f * (b[0] - a[0]), y - a[1] - f * (b[1] - a[1]))
            if best is None or d < best[0]:
                best = (d, s0 + f * n, i)
        if best is None:
            best = (math.hypot(x - line[-1][0], y - line[-1][1]), at, len(legs) - 1)
        at, last = max(at, best[1]), (x, y)
        rails = sum(1 for p in line[1:best[2] + 1] if p[2] == "wall")
        out.append({"t": t, "x": x, "y": y, "pixels": best[0], "rails": rails, "s": best[1]})
    return {"points": out, "worst": max((p["pixels"] for p in out), default=0.0), "length": s}


def first_deviation(walked, tolerance=TOLERANCE):
    """The first of three readings in a row (or of the last two) off the line by more than `tolerance`."""
    p = walked["points"]
    for i in range(len(p)):
        run = p[i:i + 3]
        if len(run) >= 2 and all(q["pixels"] > tolerance for q in run):
            return dict(p[i])
    return None


def ended_before(walked, margin=30.0):
    """The ball followed a line to the line's end and went on."""
    points = walked["points"]
    return bool(points) and points[-1]["s"] >= walked["length"] - margin


def fit_direction(points):
    if len(points) < 2:
        return None
    mx, my = (sum(p[k] for p in points) / len(points) for k in (1, 2))
    sxx = sum((p[1] - mx) ** 2 for p in points)
    syy = sum((p[2] - my) ** 2 for p in points)
    sxy = sum((p[1] - mx) * (p[2] - my) for p in points)
    th = 0.5 * math.atan2(2 * sxy, sxx - syy)
    if (points[-1][1] - points[0][1]) * math.cos(th) + (points[-1][2] - points[0][2]) * math.sin(th) < 0:
        th += math.pi
    return math.degrees(th)


def first_direction(x, y, path):
    """The way a ball at rest at (x, y) left, from its readings before its first rail or ball."""
    run = [(0.0, x, y)]
    for p in path:
        gone = math.hypot(p[1] - x, p[2] - y)
        if gone < 8.0:
            continue
        if len(run) > 1:
            step = math.degrees(math.atan2(p[2] - run[-1][2], p[1] - run[-1][1]))
            so_far = math.degrees(math.atan2(run[-1][2] - y, run[-1][1] - x))
            if abs(turn(so_far, step)) > 12.0 or gone > 220.0:
                break
        run.append(p)
    # One reading 30 px or more away, or two: the direction to within 2 degrees or so.
    if len(run) > 2 or (len(run) == 2 and math.hypot(run[1][1] - x, run[1][2] - y) >= 30.0):
        return fit_direction(run)
    return None


def turn(a, b):
    return ml.signed_angle_difference(a, b)


def leg_direction(line):
    for a, b in zip(line, line[1:]):
        if math.hypot(b[0] - a[0], b[1] - a[1]) > 1.0:
            return math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
    return None


def nearest_pocket(x, y):
    return min(range(6), key=lambda i: math.hypot(x - POCKETS[i][0], y - POCKETS[i][1]))


# ---- cause ----

def cause_of(tried, first, same_ball, tracked):
    """Why the line and the balls part, from the engine's tries with the readings moved."""
    if not tracked:
        return {"kind": "tracking"}
    good = [t for t in tried if t.cue_px <= TOLERANCE and t.struck_deg is not None and abs(t.struck_deg) <= GOOD_DEGREES]
    if good:
        size = lambda t: math.hypot(t.aim_deg / AIM_SIGMA, t.charge_percent / CHARGE_SIGMA)  # noqa: E731
        best = min(good, key=size)
        found = {"aim_deg": best.aim_deg, "charge_percent": best.charge_percent, "sigmas": round(size(best), 1)}
        if size(best) <= EDGE_SIZE:
            found["kind"] = "edge"
        else:
            found["kind"] = "aim" if abs(best.aim_deg) / AIM_SIGMA >= abs(best.charge_percent) / CHARGE_SIGMA else "charge"
        return found
    if same_ball is False:
        return {"kind": "other_ball"}
    if first["ball"] == "cue":
        return {"kind": "rail" if first["rails"] else "before", "rail": first["rails"]}
    return {"kind": "struck_rail" if first["rails"] else "contact", "rail": first["rails"]}


# ---- classes ----

def power_class(p):
    if p is None or p < 0:
        return ml.UNKNOWN
    return "<50%" if p < 0.5 else "50-70%" if p < 0.7 else "70-95%" if p < 0.95 else "سحب كامل"


def spin_class(side, vertical):
    side, vertical = side or 0.0, vertical or 0.0
    if abs(vertical) > 0.15:
        return ("أمامي" if vertical > 0 else "خلفي") + (" + جانبي" if abs(side) > 0.15 else "")
    return "بلا سبين" if abs(side) <= 0.15 else "جانبي كامل" if abs(side) > 0.45 else "نصف جانبي"


def place_class(x, y):
    if min(math.hypot(x - a, y - b) for a, b in POCKETS) < 90:
        return "قرب جيب"
    near = min(x - LINES[0], LINES[1] - x, y - LINES[2], LINES[3] - y)
    return "ملتصقة بالجدار" if near < 6 else "قرب الجدار" if near < 40 else "مفتوحة"


def classes(drawn, power, side, vertical, first_wall):
    cue, struck = drawn["cue"], drawn["struck"]
    rails = 0
    for p in cue[1:]:
        if p[2] == "ball":
            break
        rails += p[2] == "wall"
    cut = None
    for a, b in zip(cue, cue[1:]):
        if b[2] == "ball" and struck:
            u = math.degrees(math.atan2(b[1] - a[1], b[0] - a[0]))
            cut = abs(turn(u, math.degrees(math.atan2(struck[0][1] - b[1], struck[0][0] - b[0]))))
            break
    return {"rails": str(rails) if rails < 4 else "4+", "cut_deg": None if cut is None else round(cut, 1),
            "cut": CUTS[4] if cut is None else CUTS[0] if cut < 15 else CUTS[1] if cut < 45 else CUTS[2] if cut < 65 else CUTS[3],
            "power": power_class(power), "spin": spin_class(side, vertical),
            "wall": ml.WALL_NAMES.get(first_wall, "لا جدار"), "cue_place": place_class(cue[0][0], cue[0][1]),
            "struck_place": place_class(struck[0][0], struck[0][1]) if struck else ml.UNKNOWN,
            "bank": any(p[2] == "wall" for p in struck[1:]) if struck else False}


# ---- reading a match ----

def drawn_lines(m):
    """The logged line of a motion as {"cue": [...], "struck": [...], "wall": first rail}."""
    rows = getattr(m, "drawn", None) or m.predicted
    cue = [(r[4], r[5], r[2]) for r in sorted((r for r in rows if r[0] == "cue"), key=lambda r: r[1])]
    struck = [(r[4], r[5], r[2]) for r in sorted((r for r in rows if r[0] == "object"), key=lambda r: r[1])]
    wall = next((r[3] for r in sorted((r for r in rows if r[0] == "cue"), key=lambda r: r[1]) if r[2] == "wall"), None)
    return {"cue": cue, "struck": struck, "wall": wall} if len(cue) >= 2 else None


def tracked_ends(text):
    ends = {}
    for line in text.splitlines():
        f = line.split(",")
        if f[0] == "end" and len(f) >= 7:
            ends[(f[1], f[2])] = (f[3], float(f[4]), float(f[5]), float(f[6]))
    return ends


def came_near(cue, x, y, reach=2 * 20.4 + 12.0):
    """Did the cue ball's way, carried on by one reading, touch a ball at (x, y)? Balls set up anew do not count."""
    if len(cue) < 2:
        return False
    a, b = cue[-2], cue[-1]
    way = [p[1:3] for p in cue] + [(2 * b[1] - a[1], 2 * b[2] - a[2])]
    for (x0, y0), (x1, y1) in zip(way, way[1:]):
        n = (x1 - x0) ** 2 + (y1 - y0) ** 2
        f = max(0.0, min(1.0, ((x - x0) * (x1 - x0) + (y - y0) * (y1 - y0)) / n)) if n else 0.0
        if math.hypot(x - x0 - f * (x1 - x0), y - y0 - f * (y1 - y0)) <= reach:
            return True
    return False


def until_touch(cue, x, y):
    """The cue ball's readings up to the one nearest the ball it struck, which stood at (x, y)."""
    last = range(max(0, len(cue) - 4), len(cue))
    nearest = min(last, key=lambda i: math.hypot(cue[i][1] - x, cue[i][2] - y), default=None)
    return cue if nearest is None else cue[:nearest + 1]


def at_drawn_touch(line, cue):
    """The cue ball's reading nearest the end of its line, of those that had run about as far (None: it never had)."""
    length = sum(math.hypot(b[0] - a[0], b[1] - a[1]) for a, b in zip(line, line[1:]))
    # Between two readings a rail's corner is cut.
    short = 100.0 + 40.0 * sum(p[2] == "wall" for p in line)
    last, run, best = line[0][:2], 0.0, None
    for i, (_, x, y) in enumerate(cue):
        run, last = run + math.hypot(x - last[0], y - last[1]), (x, y)
        off = math.hypot(x - line[-1][0], y - line[-1][1])
        if length - short < run < length + 100.0 and (best is None or off < best[0]):
            best = (off, i)
    return None if best is None else best[1]


def ran_past(line, cue):
    """Did the cue ball, with these readings after it was at the drawn touch, run on as if no ball stood there?"""
    (x0, y0), (x1, y1) = line[-2][:2], line[-1][:2]
    n = math.hypot(x1 - x0, y1 - y0)
    if n <= 0:
        return False
    ux, uy = (x1 - x0) / n, (y1 - y0) / n
    return any((x - x1) * ux + (y - y1) * uy > 60.0 and abs((x - x1) * uy - (y - y1) * ux) < 20.0 for _, x, y in cue)


def observed(tracks, ends, m):
    """The stroke's tracks: the cue ball to its first ball, the ball it struck and where that went."""
    shots, balls, positions = tracks
    nearby = [(abs(t - m.start), sid) for sid, (t, _) in shots.items() if abs(t - m.start) < 0.4]
    if not nearby:
        return None
    sid = min(nearby)[1]
    cue = next((b for b in balls.get(sid, []) if b[1]), None)
    if cue is None:
        return None
    seen = sorted(positions.get((sid, cue[0]), []))
    first = None
    for bid, is_cue, x, y in balls.get(sid, []):
        if is_cue or not came_near(seen, x, y):
            continue
        path = sorted(positions.get((sid, bid), []))
        for k, (t, px, py) in enumerate(path):
            if math.hypot(px - x, py - y) > 6.0 and any(math.hypot(q[1] - x, q[2] - y) > 8.0 for q in path[k + 1:k + 4]):
                if first is None or t < first[0]:
                    # Until the last reading at rest the cue ball was on its way.
                    still = path[k - 1][0] if k else t
                    first = (t, bid, x, y, path[k:], still)
                break
    rest = [(x, y) for _, is_cue, x, y in balls.get(sid, []) if not is_cue]
    out = {"shot": sid, "cue": [p for p in seen if p[0] >= shots[sid][0] - 0.05], "others": rest, "hit": None}
    moving = [p for p in out["cue"] if math.hypot(p[1] - cue[2], p[2] - cue[3]) > 4.0]
    out["cue"] = moving
    if first:
        t, bid, x, y, path, still = first
        end = ends.get((sid, bid))
        out["hit"] = {"id": bid, "t": t, "x": x, "y": y, "path": path}
        last = path[-1]
        if end and end[0] == "rest":
            out["hit"]["end"] = {"state": "rest", "x": end[2], "y": end[3]}
        else:
            j = nearest_pocket(last[1], last[2])
            near = math.hypot(last[1] - POCKETS[j][0], last[2] - POCKETS[j][1])
            out["hit"]["end"] = {"state": "pocket" if near < 110 else "lost", "pocket": j if near < 110 else None,
                                 "x": last[1], "y": last[2]}
        out["cue_to_hit"] = until_touch([p for p in moving if p[0] <= still + 0.001], x, y)
        gap = [b[0] - a[0] for a, b in zip(out["cue_to_hit"], out["cue_to_hit"][1:])]
        out["tracked"] = len(out["cue_to_hit"]) >= 3 and max(gap, default=0.0) < 0.35
    else:
        out["cue_to_hit"], out["tracked"] = moving, len(moving) >= 3
    return out


def measure(line, seen):
    """One drawn line against the tracks."""
    hit = seen["hit"]
    r = {"cue_first": None, "struck_first": None, "struck_deg": None, "cue_px": None, "same_ball": None,
         "drawn_pocket": None, "real_pocket": None, "pocket_ok": None, "end_px": None, "struck_px": None, "beyond": False}
    cue = line["cue"]
    to_ball = []
    for p in cue:
        to_ball.append(p)
        if p[2] == "ball":
            break
    struck, way, after = line["struck"], seen["cue_to_hit"], []
    if hit is None and struck:
        touch = at_drawn_touch(to_ball, way)
        if touch is not None:
            way, after = way[:touch + 1], way[touch + 1:]
    walked = walk(to_ball, way)
    r["cue_px"], r["cue_first"] = round(walked["worst"], 1), first_deviation(walked)
    if hit is None:
        # No track shows a ball moving. Followed to the drawn one, it was met as drawn and its way not
        # measured; run on over its place, it was missed; else which ball was struck is not known.
        if not struck:
            r["same_ball"] = True
        elif r["cue_first"] is None:
            r["same_ball"] = False if ran_past(to_ball, after) else True if ended_before(walked, 60.0) else None
        return r
    if not struck and ended_before(walked):
        # The guide is drawn over a limited number of rails: the ball was met beyond its end.
        r["same_ball"], r["beyond"] = True, True
        return r
    r["same_ball"] = bool(struck) and math.hypot(struck[0][0] - hit["x"], struck[0][1] - hit["y"]) < 12.0
    real = hit["end"].get("pocket") if hit["end"]["state"] == "pocket" else -1 if hit["end"]["state"] == "rest" else None
    r["real_pocket"] = real
    if not r["same_ball"]:
        return r
    path = hit["path"]
    way = first_direction(hit["x"], hit["y"], path)
    drawn_way = leg_direction(struck)
    if way is not None and drawn_way is not None:
        r["struck_deg"] = round(turn(drawn_way, way), 2)
    walked = walk(struck, path)
    r["struck_px"], r["struck_first"] = round(walked["worst"], 1), first_deviation(walked, STRUCK_TOLERANCE)
    drawn = nearest_pocket(struck[-1][0], struck[-1][1]) if struck[-1][2] == "pocket" else -1
    r["drawn_pocket"] = drawn
    if real is not None:
        r["pocket_ok"] = drawn == real
        if drawn == -1 and real == -1 and struck[-1][2] == "rest":
            r["end_px"] = round(math.hypot(struck[-1][0] - hit["end"]["x"], struck[-1][1] - hit["end"]["y"]), 1)
    return r


# ---- the engine ----

def launch_speed(p):
    return -0.991 + 26.856 * p + 0.581 * p * (1.0 - p)      # GameSimulation::launchStep


def moved_charge(p, percent):
    """The charge whose launch speed is `percent` more."""
    if percent == 0.0:
        return p
    return p + launch_speed(p) * percent / 100.0 / (26.856 + 0.581 * (1.0 - 2.0 * p))


def parse_legs(text):
    out = []
    for item in text.split(";"):
        if item:
            x, y, k = item.split(":")
            out.append((float(x), float(y), KINDS.get(int(float(k)), "end")))
    if out:
        out[0] = (out[0][0], out[0][1], "start")
    return out


class Engine:
    """PlatoVision --predict-strokes (or replay_predict)."""

    def __init__(self, exe):
        self.exe = Path(exe).resolve() if exe else None
        self.works = bool(self.exe and self.exe.exists())

    def play(self, rows):
        if not self.works or not rows:
            return {}
        with tempfile.TemporaryDirectory() as folder:
            a, b = Path(folder) / "in.csv", Path(folder) / "out.csv"
            a.write_text("\n".join(",".join(r) for r in rows) + "\n", encoding="utf-8")
            command = [str(self.exe)] + (["--predict-strokes"] if "platovision" in self.exe.name.lower() else [])
            done = subprocess.run(command + [str(a), str(b)], capture_output=True, text=True,
                                  creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
            if done.returncode != 0 or not b.exists():
                self.works = False
                print(f"The engine could not play the strokes ({done.returncode}): {done.stderr.strip()}", file=sys.stderr)
                return {}
            out = {}
            with b.open(encoding="utf-8") as f:
                for row in csv.reader(f):
                    if len(row) == 3 and row[0] != "key":
                        out[row[0]] = {"struck": parse_legs(row[1]), "cue": parse_legs(row[2])}
            return out


def stroke_row(key, line, m, seen, aim_deg=0.0, charge_percent=0.0):
    (x0, y0, _), (x1, y1, _) = line["cue"][0], line["cue"][1]
    a = math.atan2(y1 - y0, x1 - x0) + math.radians(aim_deg)
    p = m.power if m.power is not None else -1.0
    if p > 0:
        p = moved_charge(p, charge_percent)
    others = [(x, y) for x, y in seen["others"] if math.hypot(x - x0, y - y0) > 30.0]
    target = line["struck"][0] if line["struck"] else None
    hit = seen["hit"]
    if hit and (target is None or math.hypot(target[0] - hit["x"], target[1] - hit["y"]) > 12.0):
        target = (hit["x"], hit["y"])
    if target is None:
        target = others[0] if others else (0.0, 0.0)
    rest = [o for o in others if math.hypot(o[0] - target[0], o[1] - target[1]) > 12.0]
    return [key, f"{x0:.3f}", f"{y0:.3f}", f"{math.cos(a):.7f}", f"{math.sin(a):.7f}", f"{p:.5f}",
            f"{m.spin_x or 0.0:.4f}", f"{m.spin_y or 0.0:.4f}", f"{target[0]:.3f}", f"{target[1]:.3f}", "20.4",
            ";".join(f"{x:.2f}:{y:.2f}" for x, y in rest)]


# ---- a match ----

def launched(seen):
    """Without a charge reading: did the cue ball run like a struck one, or was it carried by hand?"""
    run = seen["cue_to_hit"]
    if len(run) < 5:
        return False
    length = sum(math.hypot(b[1] - a[1], b[2] - a[2]) for a, b in zip(run, run[1:]))
    chord = math.hypot(run[4][1] - run[0][1], run[4][2] - run[0][2])
    first = sum(math.hypot(b[1] - a[1], b[2] - a[2]) for a, b in zip(run[:5], run[1:5]))
    return length > 150.0 and first > 0 and chord / first > 0.98


def supported(text):
    for line in text.splitlines():
        if line.startswith("shot,"):
            f = [float(v) for v in line.split(",")[3:7]]
            return all(abs(a - b) <= 3 for a, b in zip(f, FELT))
    return False


def struck_error(r, seen):
    """The struck ball's direction error of a try; 0 where no ball was struck or drawn, None where it was another."""
    if not r["same_ball"]:
        return None
    return 0.0 if seen["hit"] is None or r["beyond"] else r["struck_deg"]


def is_wrong(r):
    return (r["same_ball"] is False or r["cue_first"] is not None or r["struck_first"] is not None or
            r["pocket_ok"] is False or (r["struck_deg"] is not None and abs(r["struck_deg"]) > GOOD_DEGREES))


def diagnose(entry, engine):
    """Every measurable owner stroke of one match, and why the others were left out."""
    files, info = entry["files"], entry["info"]
    result = {"format": FORMAT, "match": info["match"], "name": info["name"], "strokes": [], "left_out": {}}
    left = Counter()
    text = files.get(f"{ml.TRACKS}/tracks.csv")
    live, replay = ml.motions_from(files, ml.LIVE), ml.motions_from(files, ml.REPLAY)
    motions = live or replay
    if text is None:
        result["left_out"] = {"لا توجد مسارات للكرات (track_export)": sum(m.turn == "mine" for m in motions)}
        return result
    text = text.decode("utf-8")
    if not supported(text):
        result["left_out"] = {"شكل طاولة غير المسجّل": sum(m.turn == "mine" for m in motions)}
        return result
    tracks, ends = ml.read_tracks(text), tracked_ends(text)
    found = []
    for number, m in enumerate(motions, 1):
        if m.turn != "mine":
            left["ليست ضربة مؤكدة بشارة «دورك»"] += 1
            continue
        line, source, read = drawn_lines(m), "shown" if live else "rebuilt", m
        if line is None and live:
            twin = ml.near_motion(replay, m.start)
            if twin:
                line, source, read = drawn_lines(twin), "rebuilt", twin
        if line is None:
            left["لا خط مؤكد قبل الحركة"] += 1
            continue
        seen = observed(tracks, ends, m)
        if read.power is None and (seen is None or not launched(seen)):
            left["تحريك البيضاء باليد: لا شحن ولا انطلاق ضربة"] += 1
            continue
        if seen is None or len(seen["cue_to_hit"]) < 3 and seen["hit"] is None:
            left["لا مسار مرصود لهذه الحركة"] += 1
            continue
        found.append((number, read, line, source, seen))
    now = engine.play([stroke_row(str(i), f[2], f[1], f[4]) for i, f in enumerate(found)])
    asked, tries = [], {}
    for i, (number, m, line, source, seen) in enumerate(found):
        shown = measure(line, seen)
        engine_line = now.get(str(i))
        current = measure(engine_line, seen) if engine_line and len(engine_line["cue"]) >= 2 else None
        judged = current or shown
        stroke = {"motion": number, "t": round(m.start, 2), "source": source, "power": m.power, "spin_x": m.spin_x,
                  "spin_y": m.spin_y, "classes": classes(engine_line or line, m.power, m.spin_x, m.spin_y, line["wall"]),
                  "shown": shown, "now": current, "wrong": is_wrong(judged), "shown_wrong": is_wrong(shown),
                  "line": {"shown": [line["cue"], line["struck"]],
                           "now": [engine_line["cue"], engine_line["struck"]] if engine_line else None},
                  "seen": {"cue": [p[1:] for p in seen["cue"]], "struck": [p[1:] for p in seen["hit"]["path"]] if seen["hit"] else [],
                           "from": [seen["hit"]["x"], seen["hit"]["y"]] if seen["hit"] else None,
                           "end": seen["hit"]["end"] if seen["hit"] else None, "others": seen["others"]}}
        result["strokes"].append(stroke)
        if stroke["wrong"] and current:
            for a in AIMS:
                for c in (CHARGES if m.power is not None and 0 < m.power < 0.975 else (0.0,)):
                    key = f"{i}|{a}|{c}"
                    asked.append(stroke_row(key, line, m, seen, a, c))
    for key, played in engine.play(asked).items():
        i, a, c = key.split("|")
        seen = found[int(i)][4]
        if len(played["cue"]) < 2:
            continue
        r = measure(played, seen)
        tries.setdefault(int(i), []).append(
            Trial(float(a), float(c), r["cue_px"], struck_error(r, seen)))
    for i, stroke in enumerate(result["strokes"]):
        judged = stroke["now"] or stroke["shown"]
        if not stroke["wrong"]:
            stroke["cause"] = {"kind": "tracking" if judged["same_ball"] is None else "ok"}
            continue
        seen = found[i][4]
        if judged["cue_first"]:
            first = dict(judged["cue_first"], ball="cue")
        elif judged["struck_first"]:
            first = dict(judged["struck_first"], ball="struck")
        else:
            first = {"rails": 0, "ball": "struck" if judged["same_ball"] else "cue", "pixels": None, "x": None, "y": None, "t": None}
        stroke["first"] = first
        direction_ok = judged["same_ball"] and judged["struck_deg"] is not None and abs(judged["struck_deg"]) <= GOOD_DEGREES
        if direction_ok and judged["cue_first"] is None:
            # Left as drawn: what differs is further on.
            if judged["struck_first"] is None:
                kind = "pocket" if judged["pocket_ok"] is False and judged["real_pocket"] is not None and (
                    judged["drawn_pocket"] >= 0 or judged["real_pocket"] >= 0) else "travel"
            else:
                kind = "struck_rail" if judged["struck_first"]["rails"] else "small"
            stroke["cause"] = {"kind": kind, "rail": first["rails"]}
        else:
            stroke["cause"] = cause_of(tries.get(i, []), first, judged["same_ball"], seen["tracked"])
    result["left_out"] = dict(left)
    return result


# ---- reports ----

def quantile(v, q):
    if not v:
        return None
    v, at = sorted(v), q * (len(v) - 1)
    low = int(at)
    return v[low] + (at - low) * (v[min(low + 1, len(v) - 1)] - v[low])


def numbers(strokes, which):
    rows = [s[which] for s in strokes if s[which]]
    e = [abs(r["struck_deg"]) for r in rows if r["struck_deg"] is not None]
    pots = [r for r in rows if r["pocket_ok"] is not None and r["same_ball"]]
    drawn_in = [r for r in pots if r["drawn_pocket"] >= 0]
    return {"strokes": len(rows), "measured": len(e), "median_deg": quantile(e, 0.5), "p90_deg": quantile(e, 0.9),
            "over_10deg": sum(v > 10 for v in e), "under_2deg": sum(v <= 2 for v in e),
            "other_ball": sum(r["same_ball"] is False for r in rows),
            "not_measured": sum(r["same_ball"] is None for r in rows),
            # The ball as drawn, or none, but no direction to compare.
            "no_direction": sum(r["same_ball"] is True and r["struck_deg"] is None for r in rows),
            "cue_off": sum(r["cue_first"] is not None for r in rows),
            "pocket_verdicts": len(pots), "pocket_right": sum(r["pocket_ok"] for r in pots),
            "drawn_in": len(drawn_in), "drawn_in_right": sum(r["pocket_ok"] for r in drawn_in)}


def numbers_text(n):
    show = lambda v: ml.NOT_MEASURED if v is None else f"{v:.1f}°"  # noqa: E731
    return (f"{n['strokes']} ضربة؛ اتجاه الكرة المستهدفة: وسيط {show(n['median_deg'])}، p90 {show(n['p90_deg'])}، "
            f"≤2° {n['under_2deg']} من {n['measured']}، >10° {n['over_10deg']}؛ كرة أخرى {n['other_ball']}؛ "
            f"غير مقاس {n['not_measured']}؛ الكرة صحيحة بلا اتجاه مقاس {n['no_direction']}؛ "
            f"حكم الجيب الصحيح {n['pocket_right']} من {n['pocket_verdicts']} (رُسم داخلًا {n['drawn_in']}، دخل {n['drawn_in_right']})")


def cause_text(stroke):
    c = stroke["cause"]
    text = CAUSES[c["kind"]]
    if c["kind"] in ("rail", "struck_rail") and c.get("rail"):
        text += f" بعد الجدار {c['rail']}"
    if "aim_deg" in c:
        parts = []
        if c["aim_deg"]:
            parts.append(f"{c['aim_deg']:+.2f}° في الاتجاه")
        if c["charge_percent"]:
            parts.append(f"{c['charge_percent']:+.2f}% في السرعة")
        text += " (" + " و".join(parts or ["بلا تغيير"]) + ")"
    return text


def first_text(stroke):
    f = stroke.get("first")
    if not f or f.get("pixels") is None:
        return "—"
    ball = "البيضاء" if f["ball"] == "cue" else "المستهدفة"
    return f"{ball} عند ({f['x']:.0f}، {f['y']:.0f})، بعد {f['rails']} جدار، {f['pixels']:.0f} بكسل"


def breakdown(strokes):
    """Errors by class: where the next improvement pays most."""
    out = {}
    for name, key in (("عدد الجدران قبل الكرة", "rails"), ("القوة", "power"), ("السبين", "spin"), ("القطع", "cut"),
                      ("أول جدار", "wall"), ("مكان البيضاء", "cue_place"), ("مكان المستهدفة", "struck_place")):
        groups = {}
        for s in strokes:
            groups.setdefault(s["classes"][key], []).append(s)
        out[name] = {k: {**numbers(v, "now" if all(s["now"] for s in v) else "shown"),
                         "causes": dict(Counter(s["cause"]["kind"] for s in v if s["wrong"]))}
                     for k, v in sorted(groups.items())}
    return out


def picture(stroke, width=300):
    """The table with what was shown (dashes), the engine's line now and the balls' tracks."""
    x0, y0, w, h = FELT
    k = width / (w + 40)
    at = lambda p: f"{(p[0] - x0 + 20) * k:.1f},{(p[1] - y0 + 20) * k:.1f}"  # noqa: E731
    line = lambda pts, color, extra="": (f'<polyline points="{" ".join(at(p) for p in pts)}" fill="none" '  # noqa: E731
                                         f'stroke="{color}" stroke-width="2" {extra}/>') if len(pts) > 1 else ""
    parts = [f'<svg viewBox="0 0 {width} {(h + 40) * k:.0f}" width="{width}" role="img">',
             f'<rect x="{20 * k:.1f}" y="{20 * k:.1f}" width="{w * k:.1f}" height="{h * k:.1f}" fill="#1f5f45"/>']
    parts += [f'<circle cx="{at(p).split(",")[0]}" cy="{at(p).split(",")[1]}" r="{32 * k:.1f}" fill="#0c1a14"/>' for p in POCKETS]
    parts += [f'<circle cx="{at(p).split(",")[0]}" cy="{at(p).split(",")[1]}" r="{20.4 * k:.1f}" fill="#8fa39a" opacity="0.5"/>'
              for p in stroke["seen"]["others"]]
    shown, now = stroke["line"]["shown"], stroke["line"]["now"]
    parts += [line(shown[0], "#ffffff", 'stroke-dasharray="5 4" opacity="0.8"'), line(shown[1], "#ffd24a", 'stroke-dasharray="5 4" opacity="0.8"')]
    if now:
        parts += [line(now[0], "#ffffff"), line(now[1], "#ffd24a")]
    for pts, color in ((stroke["seen"]["cue"], "#58c7ff"), (stroke["seen"]["struck"], "#ff6b5e")):
        parts += [f'<circle cx="{at(p).split(",")[0]}" cy="{at(p).split(",")[1]}" r="1.8" fill="{color}"/>' for p in pts]
    f = stroke.get("first")
    if f and f.get("x") is not None:
        cx, cy = at((f["x"], f["y"])).split(",")
        parts.append(f'<circle cx="{cx}" cy="{cy}" r="8" fill="none" stroke="#ff3df2" stroke-width="2"/>')
    return "".join(parts) + "</svg>"


STYLE = """body{font:15px/1.7 'Segoe UI',Tahoma,sans-serif;margin:24px auto;max-width:1100px;padding:0 16px;background:#f6f7f5;color:#1c2420}
h1{font-size:22px}h2{font-size:17px;margin-top:32px}table{border-collapse:collapse;width:100%;background:#fff}
td,th{border:1px solid #d7ddd8;padding:5px 8px;text-align:right;font-size:13.5px}
.strokes{display:grid;grid-template-columns:repeat(auto-fill,minmax(310px,1fr));gap:18px}
.stroke{background:#fff;border:1px solid #d7ddd8;padding:10px}.stroke p{margin:4px 0}.ok{color:#2b7a4b}.bad{color:#b3371f}
.key span{margin-inline-end:16px}"""
KEY = ('<p class="key"><span>أبيض/أصفر متصل: خط النسخة الحالية</span><span>متقطع: الخط المسجّل قبل الضربة</span>'
       '<span>نقاط زرقاء: البيضاء فعليًا</span><span>نقاط حمراء: المستهدفة فعليًا</span><span>دائرة بنفسجية: أول انحراف</span>'
       '<span>«النسخة الحالية» تُلعب على مواقع الكرات في المسارات، فلا يظهر فيها أثر كرة قرأها البرنامج خطأً وقتها</span></p>')


def table(rows, head):
    cells = lambda r, tag: "<tr>" + "".join(f"<{tag}>{html.escape(str(v))}</{tag}>" for v in r) + "</tr>"  # noqa: E731
    return "<table>" + cells(head, "th") + "".join(cells(r, "td") for r in rows) + "</table>"


def severity(stroke):
    r = stroke["now"] or stroke["shown"]
    return (stroke["wrong"], (r["pocket_ok"] is False) * 8 + (r["same_ball"] is False) * 20 + min(30.0, abs(r["struck_deg"] or 0.0)))


def page(title, strokes, left_out, pictures=True):
    causes = Counter(s["cause"]["kind"] for s in strokes if s["wrong"])
    e = lambda v: "—" if v is None else f"{v:+.1f}°"  # noqa: E731
    body = [f"<h1>{html.escape(title)}</h1>",
            f"<p>الخط المسجّل قبل الضربة: {html.escape(numbers_text(numbers(strokes, 'shown')))}</p>",
            f"<p>خط النسخة الحالية من نفس القراءات: {html.escape(numbers_text(numbers(strokes, 'now')))}</p>",
            "<h2>أسباب الأخطاء الباقية</h2>",
            table([(CAUSES[k], n) for k, n in causes.most_common()], ("السبب", "الضربات")),
            "<h2>أين تتركز</h2>"]
    for name, groups in breakdown(strokes).items():
        body.append(table([(k, g["strokes"], e(g["median_deg"]).replace("+", ""), g["over_10deg"],
                            f"{g['pocket_right']}/{g['pocket_verdicts']}",
                            "، ".join(f"{CAUSES[c]} {n}" for c, n in sorted(g["causes"].items(), key=lambda q: -q[1])[:3]))
                           for k, g in groups.items()], (name, "الضربات", "وسيط الخطأ", ">10°", "حكم الجيب", "أكثر الأسباب")) + "<br>")
    if left_out:
        body += ["<h2>ما استُبعد</h2>", table(sorted(left_out.items(), key=lambda q: -q[1]), ("السبب", "الحركات"))]
    if pictures:
        body += ["<h2>الضربات، الأكبر خطأ أولًا</h2>", KEY, '<div class="strokes">']
        for s in sorted(strokes, key=severity, reverse=True):
            r, shown = s["now"] or s["shown"], s["shown"]
            c = s["classes"]
            body.append(f'<div class="stroke">{picture(s)}<p><b>{html.escape(s.get("name", ""))} عند {ml.clock(s["t"])}</b> '
                        f'({"الخط كما ظهر مباشرة" if s["source"] == "shown" else "خط معاد بناؤه من التسجيل"})</p>'
                        f'<p class="{"bad" if s["wrong"] else "ok"}">{html.escape(cause_text(s))}</p>'
                        f'<p>أول انحراف: {html.escape(first_text(s))}</p>'
                        f'<p>اتجاه المستهدفة: المسجّل {e(shown["struck_deg"])}، الحالي {e(r["struck_deg"])}</p>'
                        f'<p>{html.escape("، ".join((c["rails"] + " جدار", c["power"], c["spin"], c["cut"])))}</p></div>')
        body.append("</div>")
    return (f'<!DOCTYPE html><html lang="ar" dir="rtl"><head><meta charset="utf-8"><title>{html.escape(title)}</title>'
            f'<style>{STYLE}</style></head><body>{"".join(body)}</body></html>')


def write_totals(folder):
    """All matches diagnosed so far, the held-out one aside."""
    strokes, left = [], Counter()
    matches = []
    for path in sorted(folder.glob(f"{ml.PREFIX}*.json")):
        number = path.stem[len(ml.PREFIX):]
        if number.isdigit() and not counts_in_totals(int(number)):
            continue
        result = json.loads(path.read_text(encoding="utf-8"))
        if result.get("format") != FORMAT or not counts_in_totals(result["match"]):
            continue
        matches.append(result["name"])
        for s in result["strokes"]:
            strokes.append(dict(s, name=result["name"]))
        left.update(result["left_out"])
    title = f"تشخيص كل المباريات: {len(matches)} مباراة، {len(strokes)} ضربة"
    worst = sorted((s for s in strokes if s["wrong"]), key=severity, reverse=True)[:60]
    text = page(title, strokes, left, pictures=False)
    cards = page("أكبر الأخطاء", worst, {}, pictures=True).split('<h2>الضربات، الأكبر خطأ أولًا</h2>')[1]
    (folder / "الكل.html").write_text(text.replace("</body></html>", "<h2>أكبر 60 خطأ</h2>" + cards), encoding="utf-8")
    summary = {"matches": matches, "shown": numbers(strokes, "shown"), "now": numbers(strokes, "now"),
               "causes": dict(Counter(s["cause"]["kind"] for s in strokes if s["wrong"])), "classes": breakdown(strokes)}
    (folder / "الكل.json").write_text(json.dumps(summary, ensure_ascii=False, indent=1), encoding="utf-8")
    return summary


def stamp(engine):
    s = engine.exe.stat() if engine.works else None
    return f"{FORMAT}:{int(s.st_mtime)}:{s.st_size}" if s else FORMAT


def run(out, engine, only=None, everything=False):
    """Diagnose the matches new, changed or last played by another engine (all of them with `everything`)."""
    out = Path(out)
    folder = out / FOLDER
    folder.mkdir(parents=True, exist_ok=True)
    made = []
    # The held-out match is opened only when asked for by its number.
    skip = HELD_OUT - set(only or ())
    for n, entry in sorted(ml.discover(out, skip).items()):
        target = folder / f"{entry['info']['name']}.json"
        if only and n not in only:
            continue
        if target.exists() and not everything and not only:
            old = json.loads(target.read_text(encoding="utf-8"))
            if (old.get("hash"), old.get("format"), old.get("engine")) == (entry["hash"], FORMAT, stamp(engine)):
                continue
        result = diagnose(entry, engine)
        result.update(hash=entry["hash"], engine=stamp(engine))
        target.write_text(json.dumps(result, ensure_ascii=False), encoding="utf-8")
        strokes = [dict(s, name=result["name"]) for s in result["strokes"]]
        (folder / f"{result['name']}.html").write_text(
            page(f"تشخيص {result['name']}: {len(strokes)} ضربة", strokes, result["left_out"]), encoding="utf-8")
        made.append(result)
    return made, write_totals(folder)


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("--out", default="MatchLogs")
    parser.add_argument("--engine", default=str(Path("x64") / "Release" / "PlatoVision.exe"))
    parser.add_argument("--matches", type=int, nargs="*")
    parser.add_argument("--all", action="store_true", help="also the matches already diagnosed")
    for stream in (sys.stdout, sys.stderr):
        if hasattr(stream, "reconfigure"):
            stream.reconfigure(encoding="utf-8")
    args = parser.parse_args(argv)
    engine = Engine(args.engine)
    if not engine.works:
        print(f"Warning: {args.engine} is missing; causes are named from the geometry alone.", file=sys.stderr)
    made, totals = run(args.out, engine, set(args.matches) if args.matches else None, args.all)
    folder = (Path(args.out) / FOLDER).resolve()
    for r in made:
        print(f"{r['name']}: {numbers_text(numbers(r['strokes'], 'shown'))}")
        for kind, n in Counter(s["cause"]["kind"] for s in r["strokes"] if s["wrong"]).most_common():
            print(f"   {CAUSES[kind]}: {n}")
        print(f"   {folder / (r['name'] + '.html')}")
    print(f"الكل — المسجّل: {numbers_text(totals['shown'])}")
    print(f"الكل — الحالي: {numbers_text(totals['now'])}")
    print(folder / "الكل.html")
    return 0


if __name__ == "__main__":
    sys.exit(main())
