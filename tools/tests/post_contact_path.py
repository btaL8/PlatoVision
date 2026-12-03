"""Does the cue ball's path after a ball contact bend forward? Tested on tracks.

  python tools/tests/post_contact_path.py <tracks.csv>...

The engine draws the cue ball leaving a ball contact along the tangent line
(the incoming direction minus its part along the line of centers). A ball
that arrives with forward roll keeps that spin, and cloth friction then
turns the spin into speed along the original direction until the ball rolls
again: the path curves forward and ends straight along

    u_f = 5/7 u0 + 2/7 w,   u0 = v sin(cut) t,   w = s v d

where d is the incoming direction, t the tangent, v the arriving speed and s
the share of a natural roll the ball carried (1 rolling, 0 sliding). While
it slides it accelerates by a (radii/s^2) against the slip u - w, which
stays in one direction, so the curve is a parabola for |u0 - w| / (3.5 a)
seconds.

For every tracked contact (cue_after_contact.py's geometry) each measured
cue center from 1 to the first cushion or ball is compared with the drawn
path: the mean distance per shot, in radii. The straight tangent (now) is
compared with the curve for a grid of (s, a), choosing them on all but one
recording and scoring the one held out.

2026-12-03, 32 contacts in four recordings: straight tangent median 2.03
radii; the curve chosen on the other recordings was worse held out (2.23,
better on 8 of 32), and a natural roll (s = 1) much worse (2.7-4.0). The
measured forward bend (median +4.7 degrees, spread 9.7) follows no quantity
known before the shot; the large ones seen in pictures were contact
geometry, not a bend. The engine keeps the straight tangent.
"""
import math
import os
import statistics as st
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import cue_after_contact as cac  # noqa: E402


def contacts(files):
    out = []
    for f in files:
        tag = f.split("tracks_")[-1].split(".csv")[0]
        shots, balls, pos, ends = cac.load(f, tag)
        for shot in shots.values():
            r = cac.analyze(shot, balls, pos, ends)
            if not r or not (5.0 <= r["cut"] <= 85.0):
                continue
            g = r["geometry"]
            R = g["R"]
            cx, cy = g["contact"]
            pts = [((x - cx) / R, (y - cy) / R) for (_, x, y) in g["samples"]]
            pts = [p for p in pts if math.hypot(*p) >= 1.0]
            if len(pts) < 4 or max(math.hypot(*p) for p in pts) < 4.0:
                continue
            out.append(dict(tag=tag, shot=r["shot"], cut=r["cut"], v=r["speed_in"], d=g["d"], n=g["n"],
                            t=g["t"], pts=pts, power=r["power"]))
    return out


def path(c, s, a):
    """Polyline of the drawn path from the contact, radii."""
    v, th = c["v"], math.radians(c["cut"])
    t, d = c["t"], c["d"]
    u0 = (v * math.sin(th) * t[0], v * math.sin(th) * t[1])
    if s == 0.0 and a is None:
        return [(0.0, 0.0), (u0[0] / v * 80, u0[1] / v * 80)]
    w = (s * v * d[0], s * v * d[1])
    c0 = (u0[0] - w[0], u0[1] - w[1])
    cl = math.hypot(*c0)
    pts = [(0.0, 0.0)]
    if cl < 1e-9:
        return [(0.0, 0.0), (u0[0] / v * 80, u0[1] / v * 80)]
    ch = (c0[0] / cl, c0[1] / cl)
    T = cl / (3.5 * a)
    for i in range(1, 41):
        tt = T * i / 40
        pts.append((u0[0] * tt - 0.5 * a * ch[0] * tt * tt, u0[1] * tt - 0.5 * a * ch[1] * tt * tt))
    uf = (u0[0] - 2 / 7 * c0[0], u0[1] - 2 / 7 * c0[1])
    ul = math.hypot(*uf)
    if ul > 1e-9:
        pts.append((pts[-1][0] + uf[0] / ul * 80, pts[-1][1] + uf[1] / ul * 80))
    return pts


def distance(p, poly):
    best = 1e18
    for (ax, ay), (bx, by) in zip(poly, poly[1:]):
        dx, dy = bx - ax, by - ay
        L = dx * dx + dy * dy
        u = 0.0 if L <= 0 else max(0.0, min(1.0, ((p[0] - ax) * dx + (p[1] - ay) * dy) / L))
        best = min(best, math.hypot(p[0] - ax - u * dx, p[1] - ay - u * dy))
    return best


def shot_error(c, s, a):
    poly = path(c, s, a)
    return st.mean(distance(p, poly) for p in c["pts"])


def main():
    cs = contacts(sys.argv[1:])
    tags = sorted(set(c["tag"] for c in cs))
    print("contacts", len(cs), {t: sum(c["tag"] == t for c in cs) for t in tags})
    grid = [(s / 10.0, a) for s in range(-5, 13) for a in (10, 20, 40, 80, 160, 320, 640)]
    straight = {id(c): shot_error(c, 0.0, None) for c in cs}
    cache = {(g, id(c)): shot_error(c, *g) for g in grid for c in cs}

    def score(group, g):
        return st.median(cache[(g, id(c))] for c in group)

    print(f"\nall shots: straight tangent median {st.median(straight.values()):.2f} r")
    best = min(grid, key=lambda g: score(cs, g))
    print(f"best on all: s={best[0]:.1f} a={best[1]} median {score(cs, best):.2f} r")
    print(f"natural roll s=1: " + "  ".join(f"a={a}: {score(cs, (1.0, a)):.2f}" for a in (20, 40, 80, 160, 320)))
    print("\nheld out (chosen on the other recordings):")
    held_new, held_old = [], []
    for t in tags:
        train = [c for c in cs if c["tag"] != t]
        test = [c for c in cs if c["tag"] == t]
        g = min(grid, key=lambda g: score(train, g))
        new = [cache[(g, id(c))] for c in test]
        old = [straight[id(c)] for c in test]
        held_new += new
        held_old += old
        better = sum(n < o for n, o in zip(new, old))
        print(f"  {t}: chose s={g[0]:.1f} a={g[1]}  n={len(test)}  straight {st.median(old):.2f}  curve {st.median(new):.2f} r"
              f"  (better on {better}/{len(test)})")
    print(f"  all held out: straight {st.median(held_old):.2f}  curve {st.median(held_new):.2f} r, "
          f"mean {st.mean(held_old):.2f} -> {st.mean(held_new):.2f}, better on {sum(n < o for n, o in zip(held_new, held_old))}/{len(held_new)}")


if __name__ == "__main__":
    main()
