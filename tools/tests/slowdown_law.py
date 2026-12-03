"""How does a rolling ball slow down in the game? Tested on tracked shots.

  python tools/tests/slowdown_law.py <tracks.csv>...

For every cue ball that stops on the table without touching another ball,
its speed is measured along the way (central differences over 0.1 s) with the
distance it still had to go. Two laws are compared:

  constant friction   v^2 = 2 a * remaining      -> remaining ~ v^2
  linear damping      v   = k * remaining        -> remaining ~ v

For each shot both are fitted through the origin by least squares on the
remaining distance, and the relative RMS of each fit is reported, plus a
power-law exponent fitted in log space (2 = constant friction, 1 = linear
damping). Cushion contacts are kept: the travel budget already loses
nothing at cushions (retention 1.0). Distances in radii, speeds in radii/s.
"""
import csv
import math
import sys
from collections import defaultdict


def main():
    exps, rel = [], defaultdict(list)
    per_recording = defaultdict(list)
    for path in sys.argv[1:]:
        tag = path.split("tracks_")[-1].split(".csv")[0]
        shots, cue, pos, ends, rests = {}, {}, defaultdict(list), {}, defaultdict(dict)
        for row in csv.reader(open(path, newline="")):
            if not row:
                continue
            k = row[0]
            need = {"shot": 12, "ball": 9, "pos": 7, "end": 7}.get(k)
            if need is None or len(row) < need or row[1] in ("id", "shot"):
                continue
            s = int(row[1])
            if k == "shot":
                shots[s] = dict(radius=float(row[7]), power=float(row[8]))
            elif k == "ball":
                rests[s][int(row[2])] = (float(row[4]), float(row[5]))
                if row[3] == "1":
                    cue[s] = int(row[2])
            elif k == "pos":
                pos[(s, int(row[2]))].append((float(row[3]), float(row[4]), float(row[5])))
            else:
                ends[(s, int(row[2]))] = row[3]
        for s, info in shots.items():
            if s not in cue:
                continue
            c = cue[s]
            R = info["radius"]
            track = sorted(pos.get((s, c), []))
            if ends.get((s, c)) != "rest" or len(track) < 20:
                continue
            # No other ball may have moved: the cue ball touched nothing.
            moved = False
            for b, (rx, ry) in rests[s].items():
                if b == c:
                    continue
                p = pos.get((s, b), [])
                if p and max(math.hypot(x - rx, y - ry) for _, x, y in p) > 1.0 * R:
                    moved = True
                    break
            if moved:
                continue
            # Arc length along the track.
            arc = [0.0]
            for i in range(1, len(track)):
                arc.append(arc[-1] + math.hypot(track[i][1] - track[i - 1][1], track[i][2] - track[i - 1][2]))
            total = arc[-1]
            if total < 10 * R:
                continue
            pts = []
            j0 = 0
            for i in range(len(track)):
                t = track[i][0]
                lo = next((j for j in range(i, -1, -1) if track[j][0] <= t - 0.05), None)
                hi = next((j for j in range(i, len(track)) if track[j][0] >= t + 0.05), None)
                if lo is None or hi is None:
                    continue
                v = (arc[hi] - arc[lo]) / (track[hi][0] - track[lo][0]) / R
                remaining = (total - arc[i]) / R
                if v > 0.5 and remaining > 0.5 and track[i][0] - track[0][0] > 0.2:
                    pts.append((v, remaining))
            if len(pts) < 8:
                continue
            # Fits through the origin: remaining = A v^2 and remaining = B v.
            a = sum(r * v * v for v, r in pts) / sum(v ** 4 for v, r in pts)
            b = sum(r * v for v, r in pts) / sum(v * v for v, r in pts)
            mean_r = sum(r for v, r in pts) / len(pts)
            e2 = math.sqrt(sum((r - a * v * v) ** 2 for v, r in pts) / len(pts)) / mean_r
            e1 = math.sqrt(sum((r - b * v) ** 2 for v, r in pts) / len(pts)) / mean_r
            lv = [math.log(v) for v, r in pts]
            lr = [math.log(r) for v, r in pts]
            mv, mr = sum(lv) / len(lv), sum(lr) / len(lr)
            exponent = sum((x - mv) * (y - mr) for x, y in zip(lv, lr)) / sum((x - mv) ** 2 for x in lv)
            exps.append(exponent)
            rel["constant friction"].append(e2)
            rel["linear damping"].append(e1)
            per_recording[tag].append(exponent)
            print(f"{tag},{s},power={info['power']:.2f},travel={total / R:.1f}r,"
                  f"exponent={exponent:.2f},rms_v2={e2:.2f},rms_v1={e1:.2f},n={len(pts)}")

    def med(v):
        v = sorted(v)
        return v[len(v) // 2] if v else float("nan")

    print(f"\nshots {len(exps)}  median exponent {med(exps):.2f}  (2 = constant friction, 1 = linear damping)")
    for k, v in rel.items():
        print(f"  {k:18s} median relative RMS {med(v):.3f}")
    for tag, v in sorted(per_recording.items()):
        print(f"  {tag}: n={len(v)} median exponent {med(v):.2f}")


if __name__ == "__main__":
    main()
