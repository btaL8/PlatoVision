"""Where the struck ball goes at a cue-ball contact: the touch distance and
the late notice of the touch.

    python -I tools/tests/ball_contact_notice.py [--rows] tracks_*.csv

Input: track_export files (one per recording). Each shot whose cue ball first
meets a resting ball gives one contact:
  - the cue's incoming line, fitted to its samples in the 0.12 s before it
    comes within 2.3 radii of the ball;
  - the struck ball's rest spot B and its outgoing direction, from its samples
    1.5-8 radii from B before a rail or another ball.
Kept: the struck ball's samples lie within 0.2 radii of a line from B, the
cut is 5-70 degrees, and the cue stayed 1.3 radii or more from the rails over
the fitted samples (a rebound inside them bends the incoming line).

Distances are on the scale of a felt 697 pixels across, where the balls are
drawn 40.8 apart when they touch. Models of the struck ball's direction:
  touch   the line of centers where the circles first touch (40.8)
  const   a single smaller touch distance D, fitted
  notice  touch at 40.8; the cue center runs on into the overlap by
          speed x tau (at most through it) and the line of centers halfway
          along that run is the direction; tau fitted. The speed is what the
          engine knows before the shot: the charge gives the roll distance
          (ReboundCalibration::shotTravelDistance), the distance already
          rolled to the contact is taken off, and the cloth slowing
          (travelAfterImpact) turns the rest into the arriving speed.
  typical as notice, with the same tau, and every cue ball arriving at the
          median speed of the training recordings (the engine's fallback
          without a charge reading: 0.70 table heights per second)
Each recording is held out in turn: parameters are fitted on the others and
scored on it. Errors are the angle between the drawn and the real outgoing
direction of the struck ball, in degrees; a model that misses the ball scores
20.

2026-12-04, 34 contacts in six recordings (one more left out: its incoming
samples crossed a rail rebound): touch 5.28 mean / 4.06 median, const 4.06 /
3.15 (D 34.5-36.0), notice 3.18 / 2.68 (tau 0.8-0.9 frames of 1/60 s),
typical 3.96 / 3.07. The speed known before the shot follows the measured
one (correlation 0.84)."""
import math
import statistics as st
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from cue_after_contact import fit_line, load  # noqa: E402

FELT = 697.0          # felt short side of the reference scale
TOUCH = 40.8          # drawn diameter on that scale
HEIGHT = 1360.0       # table height on that scale
MISS = 20.0           # score of a model that misses the ball


def unit(v):
    length = math.hypot(*v)
    return (v[0] / length, v[1] / length)


def cross(a, b):
    return a[0] * b[1] - a[1] * b[0]


def roll_distance(v, c, k=0.717):
    return 0.0 if v <= 0 else v / k - (c / (k * k)) * math.log1p(k * v / c)


def arrival_speed(remaining, c):
    lo, hi = 0.0, 1e6
    for _ in range(80):
        mid = 0.5 * (lo + hi)
        if roll_distance(mid, c) < remaining:
            lo = mid
        else:
            hi = mid
    return lo


def contacts(path):
    tag = Path(path).stem.replace('tracks_', '')[-8:]
    shots, balls, pos, _ = load(path, tag)
    found = []
    for sid, shot in shots.items():
        R = shot['radius']
        tx, ty, tw, th = shot['table']
        scale = FELT / min(tw, th)
        cue = [b for (s, b), i in balls.items() if s == sid and i['cue']]
        if len(cue) != 1:
            continue
        cue = cue[0]
        track = sorted(pos.get((sid, cue), []))
        rests = {b: i['rest'] for (s, b), i in balls.items() if s == sid and b != cue}
        hit = target = None
        for i, (t, x, y) in enumerate(track):
            for b, (bx, by) in rests.items():
                if math.hypot(x - bx, y - by) < 2.3 * R:
                    hit, target = i, b
                    break
            if hit is not None:
                break
        if hit is None or hit < 4:
            continue
        t_hit = track[hit][0]
        before = [s for s in track[:hit] if s[0] >= t_hit - 0.12]
        if len(before) < 3:
            continue
        fitted = fit_line(before)
        if not fitted:
            continue
        (mx, my, _), v, rms = fitted
        if rms > 0.35 * R or math.hypot(*v) <= 0:
            continue
        d = unit(v)
        B = rests[target]

        def rail(x, y):
            return min(x - tx, tx + tw - x, y - ty, ty + th - y)

        obj = [p for p in sorted(pos.get((sid, target), [])) if p[0] >= t_hit - 0.05]
        use = []
        for (t, x, y) in obj:
            if rail(x, y) < 1.3 * R:
                break
            if any(math.hypot(x - ox, y - oy) < 2.3 * R for b, (ox, oy) in rests.items() if b != target):
                break
            if 1.5 * R <= math.hypot(x - B[0], y - B[1]) <= 8 * R:
                use.append((t, x, y))
        if len(use) < 2:
            continue
        n = unit((sum(u[1] - B[0] for u in use), sum(u[2] - B[1] for u in use)))
        spread = max(abs(cross((u[1] - B[0], u[2] - B[1]), n)) for u in use) / R
        cut = math.degrees(math.acos(max(-1.0, min(1.0, d[0] * n[0] + d[1] * n[1]))))
        if spread >= 0.2 or not 5 <= cut <= 70:
            continue
        if min(rail(x, y) for (_, x, y) in before) < 1.3 * R:
            continue
        # The speed the engine knows: roll distance from the charge, less the
        # distance rolled from the rest spot to the contact.
        rest = balls[(sid, cue)]['rest']
        rolled = math.hypot(track[0][1] - rest[0], track[0][2] - rest[1])
        rolled += sum(math.hypot(b[1] - a[1], b[2] - a[2]) for a, b in zip(track[:hit], track[1:hit + 1]))
        p = shot['power']
        reference = th * 1284.0 / 1360.0
        budget = ((2.54538 * p - 0.24253) if p >= 0.40 else (p / 0.40) ** 2 * (2.54538 * 0.40 - 0.24253)) * reference
        speed = arrival_speed(max(0.0, budget - rolled), 0.041 * th)
        found.append(dict(rec=tag, shot=sid, m=(mx, my), d=d, B=B, out=n, scale=scale, cut=cut,
                          power=p, measured=math.hypot(*v) / th, speed=speed * scale / 60.0))
    return found


def angle(a, b):
    return abs(math.degrees(math.atan2(a[0] * b[1] - a[1] * b[0], a[0] * b[0] + a[1] * b[1])))


def entry(c, distance):
    """Path position along the incoming line where the cue center is `distance`
    from the struck ball (first touch), and the chord through that circle."""
    D = distance / c['scale']
    (mx, my), d, B = c['m'], c['d'], c['B']
    px, py = mx - B[0], my - B[1]
    along = px * d[0] + py * d[1]
    disc = along * along - (px * px + py * py - D * D)
    if disc < 0:
        return None
    return -along - math.sqrt(disc), 2.0 * math.sqrt(disc)


def direction_at(c, s):
    (mx, my), d, B = c['m'], c['d'], c['B']
    x, y = mx + d[0] * s, my + d[1] * s
    return unit((B[0] - x, B[1] - y))


def touch_error(c, distance):
    e = entry(c, distance)
    return MISS if e is None else angle(direction_at(c, e[0]), c['out'])


def notice_error(c, speed, tau):
    """speed in px per 1/60 s on the 697 scale, tau in frames of 1/60 s."""
    e = entry(c, TOUCH)
    if e is None:
        return MISS
    start, chord = e
    run = min(speed * tau / c['scale'], chord)
    return angle(direction_at(c, start + 0.5 * run), c['out'])


def main():
    args = [a for a in sys.argv[1:] if not a.startswith('--')]
    rows = []
    for path in args:
        rows += contacts(path)
    taus = [x * 0.1 for x in range(0, 41)]
    models = {
        'touch': (lambda c, p, train: touch_error(c, TOUCH), [None]),
        'const': (lambda c, p, train: touch_error(c, p), [x * 0.5 for x in range(60, 84)]),
        'notice': (lambda c, p, train: notice_error(c, c['speed'], p), taus),
    }
    recs = sorted({c['rec'] for c in rows})
    held, chosen = {m: {} for m in models}, {m: {} for m in models}
    for name, (score, grid) in models.items():
        for rec in recs:
            train = [c for c in rows if c['rec'] != rec]
            best = min(grid, key=lambda p: sum(score(c, p, train) for c in train))
            chosen[name][rec] = best
            for c in rows:
                if c['rec'] == rec:
                    held[name][(rec, c['shot'])] = score(c, best, train)
        everything = min(grid, key=lambda p: sum(score(c, p, rows) for c in rows))
        print(f'{name:8} fitted on all recordings: {everything}')
    models['typical'] = None
    held['typical'], chosen['typical'] = {}, {}
    for rec in recs:
        train = [c for c in rows if c['rec'] != rec]
        typical = st.median(c['speed'] for c in train)
        chosen['typical'][rec] = typical * 60.0 / HEIGHT
        for c in rows:
            if c['rec'] == rec:
                held['typical'][(rec, c['shot'])] = notice_error(c, typical, chosen['notice'][rec])
    measured = [c['measured'] * HEIGHT / 60.0 for c in rows]
    known = [c['speed'] for c in rows]
    mm, mk = st.mean(measured), st.mean(known)
    r = sum((a - mm) * (b - mk) for a, b in zip(measured, known)) / math.sqrt(
        sum((a - mm) ** 2 for a in measured) * sum((b - mk) ** 2 for b in known))
    print(f'arriving speed, h/s: measured median {st.median(measured) * 60 / HEIGHT:.2f}, '
          f'known before the shot median {st.median(known) * 60 / HEIGHT:.2f}, correlation {r:.2f}')
    print(f'\n{len(rows)} contacts in {len(recs)} recordings, each recording held out '
          '(mean |error| deg; parameter fitted on the others):')
    for rec in recs:
        keys = [(rec, c['shot']) for c in rows if c['rec'] == rec]
        print(f'  {rec} n={len(keys):2} ' + '  '.join(
            f'{m} {st.mean(held[m][k] for k in keys):5.2f}'
            + (f' ({chosen[m][rec]:.1f})' if chosen[m][rec] is not None else '') for m in models))
    for m in models:
        e = list(held[m].values())
        line = f'{m:8} mean {st.mean(e):5.2f}  median {st.median(e):5.2f}'
        if m != 'touch':
            base = held['touch']
            line += (f'  vs touch: better {sum(held[m][k] < base[k] - 0.05 for k in base)},'
                     f' worse {sum(held[m][k] > base[k] + 0.05 for k in base)}')
        print(line)
    for label, field, bands in (('speed h/s', 'measured', ((0, 0.6), (0.6, 0.9), (0.9, 9))),
                                ('charge', 'power', ((0, 0.6), (0.6, 0.9), (0.9, 1.01))),
                                ('cut deg', 'cut', ((5, 25), (25, 45), (45, 71)))):
        for lo, hi in bands:
            keys = [(c['rec'], c['shot']) for c in rows if lo <= c[field] < hi]
            if keys:
                print(f'{label} {lo}-{hi} n={len(keys):2}: ' + '  '.join(
                    f'{m} {st.mean(held[m][k] for k in keys):5.2f}' for m in models))
    if '--rows' in sys.argv:
        print('\nrecording shot cut charge speed | ' + ' '.join(models))
        for c in sorted(rows, key=lambda c: (c['rec'], c['shot'])):
            k = (c['rec'], c['shot'])
            print(f"{c['rec']} {c['shot']:>3} {c['cut']:5.1f} {c['power']:.2f} {c['measured']:.2f} | "
                  + ' '.join(f'{held[m][k]:5.2f}' for m in models))


if __name__ == '__main__':
    main()
