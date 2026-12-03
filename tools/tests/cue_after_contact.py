"""Measure what the cue ball does after it hits an object ball, from tracked shots.

  python tools/tests/cue_after_contact.py <tracks.csv>... [--csv out.csv]

Every earlier check stops at the cue ball's first ball contact. This one
starts there. For each shot whose cue ball meets a resting ball first:

  incoming   straight-line fit of the cue samples in the 0.12 s before contact
  contact    the point on that line two radii from the object ball's rest
             position; n = unit line of centers (the object ball's direction)
  cut        angle between the incoming direction d and n
  tangent    t = d - (d.n) n, normalized: where the engine sends the cue ball
  outgoing   the cue ball's direction from the contact point to its samples
             3-9 radii away, before it nears a cushion or another ball
  bend       signed angle from t to the outgoing direction, positive toward
             n (forward, follow-like), negative away from it (draw-like)
  speeds     incoming speed just before contact and outgoing speed just after
  travel     distance the cue ball covers after contact until it stops, when
             it stops without touching a cushion or another ball

Distances are in ball radii and speeds in radii per second. Nothing is
fitted here; the rows let a model be compared by recording.
"""
import csv
import math
import sys
from collections import defaultdict


def load(path, tag):
    shots, balls, pos, ends = {}, {}, defaultdict(list), {}
    with open(path, newline="") as f:
        for row in csv.reader(f):
            if not row:
                continue
            k = row[0]
            need = {"shot": 12, "ball": 9, "pos": 7, "end": 7}.get(k)
            if need is None or len(row) < need or row[1] in ("id", "shot"):
                continue
            if k == "shot":
                shots[int(row[1])] = dict(launch=float(row[2]), table=tuple(map(float, row[3:7])),
                                          radius=float(row[7]), power=float(row[8]), tag=tag, id=int(row[1]))
            elif k == "ball":
                balls[(int(row[1]), int(row[2]))] = dict(cue=row[3] == "1", rest=(float(row[4]), float(row[5])))
            elif k == "pos":
                pos[(int(row[1]), int(row[2]))].append((float(row[3]), float(row[4]), float(row[5])))
            else:
                ends[(int(row[1]), int(row[2]))] = (row[3], float(row[4]), float(row[5]), float(row[6]))
    return shots, balls, pos, ends


def fit_line(samples):
    """Least-squares position = p0 + v * t over (t, x, y); returns p0, v, rms."""
    n = len(samples)
    mt = sum(s[0] for s in samples) / n
    mx = sum(s[1] for s in samples) / n
    my = sum(s[2] for s in samples) / n
    stt = sum((s[0] - mt) ** 2 for s in samples)
    if stt <= 0:
        return None
    vx = sum((s[0] - mt) * (s[1] - mx) for s in samples) / stt
    vy = sum((s[0] - mt) * (s[2] - my) for s in samples) / stt
    rms = math.sqrt(sum((s[1] - (mx + vx * (s[0] - mt))) ** 2 + (s[2] - (my + vy * (s[0] - mt))) ** 2
                        for s in samples) / n)
    return (mx, my, mt), (vx, vy), rms


def analyze(shot, balls, pos, ends):
    sid = shot["id"]
    R = shot["radius"]
    tx, ty, tw, th = shot["table"]
    cue = [b for (s, b), info in balls.items() if s == sid and info["cue"]]
    if len(cue) != 1:
        return None
    cue = cue[0]
    track = sorted(pos.get((sid, cue), []))
    if len(track) < 10:
        return None
    rests = {b: info["rest"] for (s, b), info in balls.items() if s == sid and b != cue}

    def rail_distance(x, y):
        return min(x - tx, tx + tw - x, y - ty, ty + th - y)

    # First sample within 2.3 radii of a resting ball.
    contact_index, target = None, None
    for i, (t, x, y) in enumerate(track):
        for b, (bx, by) in rests.items():
            if math.hypot(x - bx, y - by) < 2.3 * R:
                contact_index, target = i, b
                break
        if contact_index is not None:
            break
    if contact_index is None or contact_index < 4:
        return None
    t_hit = track[contact_index][0]
    before = [s for s in track[:contact_index] if s[0] >= t_hit - 0.12]
    if len(before) < 3:
        return None
    line = fit_line(before)
    if line is None:
        return None
    (mx, my, mt), (vx, vy), rms = line
    speed_in = math.hypot(vx, vy)
    if speed_in <= 0 or rms > 0.35 * R:
        return None
    d = (vx / speed_in, vy / speed_in)
    bx, by = rests[target]
    # Point on the incoming line two radii from the object ball, before it.
    px, py = mx - bx, my - by
    bq = px * d[0] + py * d[1]
    disc = bq * bq - (px * px + py * py - 4 * R * R)
    if disc < 0:
        return None
    s = -bq - math.sqrt(disc)
    cx, cy = mx + d[0] * s, my + d[1] * s
    n = ((bx - cx) / (2 * R), (by - cy) / (2 * R))
    dn = d[0] * n[0] + d[1] * n[1]
    if dn <= 0.05:
        return None
    cut = math.degrees(math.acos(max(-1.0, min(1.0, dn))))
    t_raw = (d[0] - dn * n[0], d[1] - dn * n[1])
    tl = math.hypot(*t_raw)
    if tl < 1e-6:
        return None
    t_dir = (t_raw[0] / tl, t_raw[1] / tl)

    # Outgoing samples: after the contact, 3-9 radii from the contact point,
    # stopping at the first sample near a cushion or another resting ball.
    after = [s for s in track[contact_index:] if s[0] > t_hit]
    usable = []
    for (t, x, y) in after:
        if rail_distance(x, y) < 1.3 * R:
            break
        if any(math.hypot(x - ox, y - oy) < 2.3 * R for b, (ox, oy) in rests.items() if b != target):
            break
        usable.append((t, x, y))
    far = [u for u in usable if 3 * R <= math.hypot(u[1] - cx, u[2] - cy) <= 9 * R]
    bend = None
    if len(far) >= 2:
        ox = sum(u[1] for u in far) / len(far) - cx
        oy = sum(u[2] for u in far) / len(far) - cy
        ol = math.hypot(ox, oy)
        o = (ox / ol, oy / ol)
        cross = t_dir[0] * o[1] - t_dir[1] * o[0]
        dot = t_dir[0] * o[0] + t_dir[1] * o[1]
        bend = math.degrees(math.atan2(cross, dot))
        # Positive toward n: n lies on the side of t given by the sign of t x n.
        side = t_dir[0] * n[1] - t_dir[1] * n[0]
        bend = bend if side > 0 else -bend
    near = [u for u in usable if u[0] <= t_hit + 0.15]
    speed_out = None
    if len(near) >= 3:
        fl = fit_line(near)
        if fl:
            speed_out = math.hypot(*fl[1]) / R

    # Travel to rest: the cue ball's end is a rest and every sample after the
    # contact stays clear of cushions and other balls.
    travel = None
    end = ends.get((sid, cue))
    if end and end[0] == "rest" and len(usable) == len(after) and after:
        travel = 0.0
        lx, ly = cx, cy
        for (_, x, y) in after:
            travel += math.hypot(x - lx, y - ly)
            lx, ly = x, y
        travel /= R

    # Travel to rest allowing cushions (rails cost the budget nothing): the
    # cue ball stops on the table without coming near another resting ball.
    travel_any = None
    if end and end[0] == "rest" and after:
        clear = all(math.hypot(x - ox, y - oy) >= 2.3 * R
                    for (_, x, y) in after for b, (ox, oy) in rests.items() if b != target)
        if clear:
            travel_any = 0.0
            lx, ly = cx, cy
            for (_, x, y) in after:
                travel_any += math.hypot(x - lx, y - ly)
                lx, ly = x, y
            travel_any /= R
    # The engine's budget left at the contact: the charge's travel distance
    # (ReboundCalibration::shotTravelDistance on the power reference span)
    # less the measured path from the rest spot to the contact.
    budget_left = None
    if shot["power"] >= 0.40:
        span = (1959.5 - 675.5) / 1360.0 * th
        budget = (2.54538 * min(shot["power"], 1.0) - 0.24253) * span
        rx, ry = balls[(sid, cue)]["rest"]
        walked = 0.0
        for (_, x, y) in track[:contact_index]:
            walked += math.hypot(x - rx, y - ry)
            rx, ry = x, y
        walked += math.hypot(cx - rx, cy - ry)
        budget_left = (budget - walked) / R

    # Distance the cue ball rolled before the contact since its last cushion
    # (or the launch): how far it had to settle into rolling.
    run = 0.0
    lx, ly = cx, cy
    for (t, x, y) in reversed(track[:contact_index]):
        if rail_distance(x, y) < 1.3 * R:
            break
        run += math.hypot(x - lx, y - ly)
        lx, ly = x, y
    cushion_first = any(rail_distance(x, y) < 1.3 * R for (_, x, y) in track[:contact_index])
    return dict(geometry=dict(contact=(cx, cy), d=d, n=n, t=t_dir, samples=usable, t_hit=t_hit, R=R),
                recording=shot["tag"], shot=sid, power=shot["power"], cut=cut, bend=bend,
                speed_in=speed_in / R, speed_out=speed_out, travel=travel, travel_any=travel_any,
                budget_left=budget_left, run=run / R,
                cushion_first=int(cushion_first), time_to_contact=t_hit - track[0][0])


def main():
    files, out = [], None
    args = sys.argv[1:]
    while args:
        a = args.pop(0)
        if a == "--csv":
            out = args.pop(0)
        else:
            files.append(a)
    rows = []
    for f in files:
        tag = f.split("tracks_")[-1].split(".csv")[0]
        shots, balls, pos, ends = load(f, tag)
        for shot in shots.values():
            r = analyze(shot, balls, pos, ends)
            if r:
                rows.append(r)
    keys = ["recording", "shot", "power", "cut", "bend", "speed_in", "speed_out", "travel", "travel_any",
            "budget_left", "run", "cushion_first", "time_to_contact"]
    w = csv.writer(open(out, "w", newline="") if out else sys.stdout)
    w.writerow(keys)
    for r in rows:
        w.writerow([("%.3f" % r[k]) if isinstance(r[k], float) else r[k] for k in keys])


if __name__ == "__main__":
    main()
