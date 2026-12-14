"""Score drawn paths against what the balls did, on the owner strokes of the evaluation archive.

    python tools/accuracy_eval.py --archive <evaluation scratchpad> --pred master=master.csv --pred new=new.csv

The archive holds pk/strokes.json (each owner stroke: inputs, cue ball points) and pk/diag.json (the struck
ball's rest centre, observed first direction and outcome). Each --pred file is replay_predict output for the
same strokes (key,object,cue legs "x:y:type;..."). Per prediction it prints, by power and by half of the matches:
- arrival: where the drawn cue ball meets the struck ball against where it did (px, at the struck ball),
- struck: the drawn struck ball's first direction against the observed one (degrees),
- pots: drawn into a pocket against the outcome, on strokes whose reference passed the audit.
Audit (P0): a stroke is left out of the pot count when the drawn struck ball is not the tracked one, or the
cue ball never came within 50 px of touching the tracked ball (it went elsewhere). Points of logs written
before the outline centre (cf5f940) are brightness centres; --cue-shift moves them (default 1.0,3.25).
"""
import argparse
import csv
import json
import math
from pathlib import Path

POCKETS = [(199.43, 644.34), (878.00, 644.35), (199.45, 1988.26), (878.03, 1988.29), (180.65, 1316.22), (896.82, 1316.15)]
NOTICE_S = 0.015
OTHER_BALL = "the drawn struck ball is not the tracked one"
CUE_ELSEWHERE = "the cue ball went elsewhere"
BANDS = [("<50%", lambda p: p < 0.5), ("50-80%", lambda p: 0.5 <= p < 0.8), (">=80%", lambda p: p >= 0.8)]


def unit(x, y):
    n = math.hypot(x, y)
    return (x / n, y / n) if n > 1e-9 else None


def angle_deg(a, b):
    return math.degrees(math.atan2(a[0] * b[1] - a[1] * b[0], a[0] * b[0] + a[1] * b[1]))


def line_offset(p, u, o):
    """Signed distance of o from the line through p along u (positive on the +90 degree side)."""
    return u[0] * (o[1] - p[1]) - u[1] * (o[0] - p[0])


def fit_line(points):
    """Total least squares line through (x, y) points, directed from the first point to the last."""
    mx = sum(p[0] for p in points) / len(points)
    my = sum(p[1] for p in points) / len(points)
    sxx = sum((p[0] - mx) ** 2 for p in points)
    syy = sum((p[1] - my) ** 2 for p in points)
    sxy = sum((p[0] - mx) * (p[1] - my) for p in points)
    th = 0.5 * math.atan2(2 * sxy, sxx - syy)
    u = (math.cos(th), math.sin(th))
    if (points[-1][0] - points[0][0]) * u[0] + (points[-1][1] - points[0][1]) * u[1] < 0:
        u = (-u[0], -u[1])
    return (mx, my), u


def struck_direction(p0, u, o, touch, run):
    """The struck ball's direction when a cue ball on the line p0 + t u meets it: the line of centres with the
    cue centre `run` px past the geometric touch (the engine's late notice), or None if the line misses."""
    b = line_offset(p0, u, o)
    if abs(b) >= touch:
        return None
    along = u[0] * (o[0] - p0[0]) + u[1] * (o[1] - p0[1])
    q = math.sqrt(touch * touch - b * b)
    t = along - q + min(run, 2 * q)
    return unit(o[0] - p0[0] - t * u[0], o[1] - p0[1] - t * u[1])


def last_leg(points, max_turn_deg=4.0, keep=6):
    """The last straight run of (x, y, ...) points: walk back while the step heading stays within max_turn_deg."""
    if len(points) < 2:
        return []
    last = unit(points[-1][0] - points[-2][0], points[-1][1] - points[-2][1])
    j = len(points) - 2
    while j > 0 and last:
        h = unit(points[j][0] - points[j - 1][0], points[j][1] - points[j - 1][1])
        if h is None or abs(angle_deg(h, last)) > max_turn_deg:
            break
        j -= 1
    return points[max(j, len(points) - keep):]


def arrival_offset(drawn_legs, observed, o):
    """How far the observed arrival line passes from the drawn one at the struck ball o (px, positive on the
    drawn direction's +90 degree side). drawn_legs: [(x, y, type)] up to the ball event; observed: [(x, y, ...)]."""
    a, b = drawn_legs[-2], drawn_legs[-1]
    du = unit(b[0] - a[0], b[1] - a[1])
    leg = last_leg(observed)
    if du is None or len(leg) < 4:
        return None
    p, u = fit_line([(q[0], q[1]) for q in leg])
    return line_offset((a[0], a[1]), du, o) - line_offset(p, u, o)


def audit_reason(drawn_start, tracked, closest_gap):
    """Why a stroke's reference outcome cannot judge the drawn pot, or None."""
    if drawn_start is not None and math.hypot(drawn_start[0] - tracked[0], drawn_start[1] - tracked[1]) > 20:
        return OTHER_BALL
    if closest_gap > 50:
        return CUE_ELSEWHERE
    return None


def pot_verdicts(rows):
    """rows: (drawn pocket or -1, real pocket or -1)."""
    drawn_in = [r for r in rows if r[0] >= 0]
    went_in = sum(1 for d, r in drawn_in if d == r)
    return {"n": len(rows), "drawn_in": len(drawn_in), "went_in": went_in, "missed": len(drawn_in) - went_in,
            "drawn_out_but_in": sum(1 for d, r in rows if d < 0 and r >= 0), "right": sum(1 for d, r in rows if d == r)}


def legs(text):
    return [tuple(map(float, q.split(":"))) for q in text.split(";") if q]


def drawn_pocket(obj):
    if len(obj) >= 2 and int(obj[-1][2]) == 3:
        return min(range(6), key=lambda i: math.hypot(obj[-1][0] - POCKETS[i][0], obj[-1][1] - POCKETS[i][1]))
    return -1


def stroke_rows(archive, pred, cue_shift):
    strokes = json.load(open(Path(archive) / "pk" / "strokes.json", encoding="utf-8"))
    diag = json.load(open(Path(archive) / "pk" / "diag.json", encoding="utf-8"))
    rows = []
    for d in diag:
        if not d["found"] or d["outcome"] in ("lost", "not reached") or d["key"] not in pred:
            continue
        s = strokes[d["key"]]
        obj, cue = legs(pred[d["key"]]["object"]), legs(pred[d["key"]]["cue"])
        o, touch = tuple(d["O"]), 2 * s["radius"]
        t_obj = d["track"][0][0] if d.get("track") else float("inf")
        points = [(x + cue_shift[0], y + cue_shift[1], t - s["launch"]) for t, x, y in s["points"]]
        gap = min((math.hypot(p[0] - o[0], p[1] - o[1]) for p in points if p[2] <= t_obj + 0.05), default=1e9) - touch
        row = {"key": d["key"], "match": int(s["match"]), "power": s["power"],
               "audit": audit_reason((obj[0][0], obj[0][1]) if obj else None, o, gap),
               "drawn_pocket": drawn_pocket(obj), "real_pocket": d["real_pocket"] if d["outcome"] == "pocket" else -1,
               "struck_err": None, "arrival": None}
        if len(obj) >= 2 and d.get("odir"):
            row["struck_err"] = abs(angle_deg(unit(obj[1][0] - obj[0][0], obj[1][1] - obj[0][1]), d["odir"]))
        ball = next((i for i, e in enumerate(cue) if int(e[2]) == 1), None)
        if ball is not None and ball >= 1 and row["audit"] is None:
            before = [p for p in points if p[2] < t_obj and math.hypot(p[0] - o[0], p[1] - o[1]) > touch + 1.0]
            row["arrival"] = arrival_offset(cue[:ball + 1], before, o)
        rows.append(row)
    return rows


def median(v):
    v = sorted(v)
    n = len(v)
    return (v[n // 2] + v[(n - 1) // 2]) / 2 if v else float("nan")


def quantile(v, q):
    v = sorted(v)
    return v[int(q * (len(v) - 1))] if v else float("nan")


def report(name, rows, groups):
    print(name)
    for g, sel in groups:
        rs = [r for r in rows if sel(r)]
        arr = [r["arrival"] for r in rs if r["arrival"] is not None]
        st = [r["struck_err"] for r in rs if r["struck_err"] is not None]
        v = pot_verdicts([(r["drawn_pocket"], r["real_pocket"]) for r in rs if r["audit"] is None])
        cell = (f"arrival |db| median {median([abs(a) for a in arr]):.2f} p90 {quantile([abs(a) for a in arr], 0.9):.1f} px, "
                f"<=2 px {100 * sum(abs(a) <= 2 for a in arr) / len(arr):.0f}% (n {len(arr)})" if arr else "arrival غير مقاس")
        print(f"  {g:10s} {cell} | struck median {median(st):.2f} p90 {quantile(st, 0.9):.1f} deg (n {len(st)}) | pots n {v['n']}: drawn in "
              f"{v['drawn_in']}, went in {v['went_in']}, missed {v['missed']}, drawn out but in {v['drawn_out_but_in']}, "
              f"right {v['right']}")


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--archive", required=True, help="evaluation scratchpad (pk/strokes.json, pk/diag.json)")
    ap.add_argument("--pred", action="append", required=True, help="name=replay_predict output csv")
    ap.add_argument("--matches", default="1-38", help="match range, e.g. 1-38 or 39")
    ap.add_argument("--cue-shift", default="1.0,3.25", help="added to logged cue points (brightness -> outline)")
    a = ap.parse_args(argv)
    lo, _, hi = a.matches.partition("-")
    lo, hi = int(lo), int(hi or lo)
    shift = tuple(float(x) for x in a.cue_shift.split(","))
    mid = (lo + hi) // 2
    groups = [(b, lambda r, f=f: r["power"] is not None and f(r["power"])) for b, f in BANDS]
    groups += [(f"{lo:04d}-{mid:04d}", lambda r: r["match"] <= mid), (f"{mid + 1:04d}-{hi:04d}", lambda r: r["match"] > mid),
               ("all", lambda r: True)]
    audit_counts = {}
    for spec in a.pred:
        name, _, path = spec.partition("=")
        pred = {r["key"]: r for r in csv.DictReader(open(path, encoding="utf-8"))}
        rows = [r for r in stroke_rows(a.archive, pred, shift) if lo <= r["match"] <= hi]
        for r in rows:
            audit_counts.setdefault(name, {}).setdefault(r["audit"] or "kept", 0)
            audit_counts[name][r["audit"] or "kept"] += 1
        report(name, rows, groups if hi > lo else [("all", lambda r: True)] + groups[:3])
    print("audit:", json.dumps(audit_counts, ensure_ascii=False))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
