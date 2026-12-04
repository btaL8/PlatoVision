"""Score live cushion-contact angles against the video track of the same recording.

    python -I tools/tests/contact_vs_track.py \
        --pair live-calibration-data/sessions/<session> tracks.csv [--pair ...] \
        replay_a.csv [replay_b.csv ...]

--pair     a live session and the track_export output of the recording it was taken from
           (session times are the recording's media times). Shots are matched by launch time.
replay_*   remeasure_contacts output; each file becomes one column, next to the angles
           stored in the shot files.

Truth is the tracked cue ball itself. For each contact it fits a straight line to the
track positions over WINDOW seconds after the contact (before it, for the incoming
angle), leaving out positions within CLEAR radii of the deepest point the ball reached
into the rail and stopping at the next contact. Rows whose track is not straight
(another ball, a second rail) are dropped. Angles are from the rail normal, in degrees.

2026-12-04, seven recordings, 126 contacts: outgoing 0.37 -> 0.18 degrees with the
tracker that leaves out samples still on the cushion; incoming 0.13 both ways. Then
0.18 -> 0.10 with the samples from shadowed detections refined (the 16 samples replaced
by what the new refinement gave on the same frames in a replay) and no approaching
sample on the outgoing side.
"""
import argparse
import csv
import glob
import math
import os
import statistics as st

NORMALS = {0: (1, 0), 1: (-1, 0), 2: (0, 1), 3: (0, -1)}
CLEAR = 0.6
WINDOWS = (0.3, 0.6)


def load_shot(path):
    shot = dict(contacts=[])
    for row in csv.reader(open(path, newline="")):
        if not row:
            continue
        if row[0] == "shot":
            shot.update(h=float(row[4]), r=float(row[5]), power=float(row[12]), launch=float(row[13]))
        elif row[0] == "contact":
            shot["contacts"].append(dict(t=float(row[1]), wall=int(row[2]), vin=(float(row[5]), float(row[6])),
                                         ind=abs(float(row[9])), outd=abs(float(row[10]))))
    return shot


def load_tracks(path):
    launches, cue, positions = {}, {}, {}
    for row in csv.reader(open(path, newline="")):
        if not row:
            continue
        if row[0] == "shot":
            launches[int(row[1])] = float(row[2])
        elif row[0] == "ball" and row[3] == "1":
            cue[int(row[1])] = int(row[2])
        elif row[0] == "pos":
            positions.setdefault((int(row[1]), int(row[2])), []).append(
                (float(row[3]), float(row[4]), float(row[5])))
    return [(t, sorted(positions.get((k, cue[k]), []))) for k, t in launches.items() if k in cue]


def line(points):
    n = len(points)
    mx = sum(p[1] for p in points) / n
    my = sum(p[2] for p in points) / n
    xx = sum((p[1] - mx) ** 2 for p in points)
    yy = sum((p[2] - my) ** 2 for p in points)
    xy = sum((p[1] - mx) * (p[2] - my) for p in points)
    a = 0.5 * math.atan2(2 * xy, xx - yy)
    d = (math.cos(a), math.sin(a))
    residual = math.sqrt(sum(((p[1] - mx) * d[1] - (p[2] - my) * d[0]) ** 2 for p in points) / n)
    extent = math.hypot(points[-1][1] - points[0][1], points[-1][2] - points[0][2])
    return d, residual, extent


def truth(track, contact, previous, following, radius, window, side):
    n = NORMALS[contact["wall"]]
    t = contact["t"]
    near = [p for p in track if abs(p[0] - t) < 0.15]
    if not near:
        return None
    deepest = min(p[1] * n[0] + p[2] * n[1] for p in near)
    if side == "out":
        points = [p for p in track if t < p[0] < min(following, t + 0.05 + window)]
    else:
        points = [p for p in track if max(previous, t - 0.05 - window) < p[0] < t]
    points = [p for p in points if p[1] * n[0] + p[2] * n[1] - deepest > CLEAR * radius]
    if len(points) < 4:
        return None
    d, residual, extent = line(points)
    if residual > 0.2 * radius or extent < 1.5 * radius:
        return None
    return math.degrees(math.atan2(abs(d[0] * n[1] - d[1] * n[0]), abs(d[0] * n[0] + d[1] * n[1])))


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--pair", nargs=2, action="append", required=True, metavar=("SESSION", "TRACKS"))
    ap.add_argument("replays", nargs="*")
    args = ap.parse_args()

    names = [os.path.splitext(os.path.basename(p))[0] for p in args.replays]
    replays = [{(r["session"], r["shot"], r["contact"]): r for r in csv.DictReader(open(p, newline=""))
                if r["status"] == "matched"} for p in args.replays]
    rows = []
    for session_dir, tracks_path in args.pair:
        session = os.path.basename(os.path.normpath(session_dir))
        tracks = load_tracks(tracks_path)
        for path in glob.glob(os.path.join(session_dir, "*.csv")):
            if path.endswith("events.csv"):
                continue
            shot = load_shot(path)
            if "launch" not in shot:
                continue
            match = [track for launch, track in tracks if abs(launch - shot["launch"]) < 0.2]
            if not match:
                continue
            name = os.path.splitext(os.path.basename(path))[0]
            contacts = shot["contacts"]
            for i, c in enumerate(contacts):
                following = contacts[i + 1]["t"] if i + 1 < len(contacts) else 1e9
                previous = contacts[i - 1]["t"] if i else -1e9
                row = dict(session=session[:16], shot=name, contact=i + 1, power=shot["power"],
                           speed=math.hypot(*c["vin"]) / shot["h"], stored_in=c["ind"], stored_out=c["outd"],
                           true_in=truth(match[0], c, previous, following, shot["r"], 0.3, "in"))
                for w in WINDOWS:
                    row[f"true_out_{w}"] = truth(match[0], c, previous, following, shot["r"], w, "out")
                for label, replay in zip(names, replays):
                    r = replay.get((session, name, str(i + 1)))
                    row[label + "_in"] = abs(float(r["new_in_deg"])) if r else None
                    row[label + "_out"] = abs(float(r["new_out_deg"])) if r else None
                rows.append(row)

    def report(title, key, columns, truth_column):
        use = [r for r in rows if r[truth_column] is not None and all(r[c] is not None for c in columns)]
        print(f"\n{title}: mean |measured - video| in degrees, rows where every column has a value")
        groups = {}
        for r in use:
            groups.setdefault(key(r), []).append(r)
        for g in sorted(groups) + ["all"]:
            rs = use if g == "all" else groups[g]
            cells = "  ".join(f"{c}: {st.mean(abs(r[c] - r[truth_column]) for r in rs):5.2f}"
                              f" (>2: {sum(abs(r[c] - r[truth_column]) > 2 for r in rs)})" for c in columns)
            print(f"  {str(g):10} n={len(rs):3}  {cells}")

    speed = lambda r: ("<0.5" if r["speed"] < 0.5 else "0.5-0.8" if r["speed"] < 0.8
                       else "0.8-1.1" if r["speed"] < 1.1 else ">=1.1")
    charge = lambda r: ("unknown" if r["power"] < 0 else "<50%" if r["power"] < 0.5
                        else "50-80%" if r["power"] < 0.8 else ">=80%")
    outs = ["stored_out"] + [n + "_out" for n in names]
    ins = ["stored_in"] + [n + "_in" for n in names]
    for w in WINDOWS:
        report(f"outgoing, truth over {w} s, by arriving speed (table heights per second)", speed, outs,
               f"true_out_{w}")
    report("outgoing, by charge", charge, outs, "true_out_0.3")
    report("outgoing, by recording", lambda r: r["session"], outs, "true_out_0.3")
    report("incoming, by arriving speed", speed, ins, "true_in")


if __name__ == "__main__":
    main()
