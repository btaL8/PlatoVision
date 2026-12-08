"""Old build against new build on the same owner strokes, rail by rail.

    python -I tools/tests/rail_ab_report.py <old motions.csv> <new motions.csv> [out.csv]

Both motions.csv files come from replaying one recording, once with each
build (PlatoVision.exe --replay <video> <dir>). A stroke counts when the
"دورك" badge settled it as the owner's (turn mine), its charge was read and
the spin dial sat at the centre (|x| <= 0.05); the others are listed as
excluded. Strokes are paired by start time (within 0.10 s).

Each rail is measured on the cue ball's own path (match_logs.compare_cue, up
to the fourth rail, nothing after the cue ball meets another ball). Rows are
grouped by the drawn order of the first two rails (for example right-top),
split into medium (< 0.95) and full (>= 0.95) charge, and for each rail give
how many drawn rails were measured, the contact error in pixels and the exit
angle error in degrees (absolute mean and signed mean), old then new.
"""
import csv
import statistics
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import match_logs as ml  # noqa: E402

sys.stdout.reconfigure(encoding="utf-8")
NAMES = {0: "left", 1: "right", 2: "top", 3: "bottom"}
CENTRE_SPIN = 0.05


def owner_strokes(motions):
    kept, excluded = [], []
    for m in motions:
        if m.turn != "mine":
            continue
        if m.power is None:
            excluded.append((m, "no charge reading"))
        elif m.spin_x is None or abs(m.spin_x) > CENTRE_SPIN or (m.spin_y is not None and abs(m.spin_y) > CENTRE_SPIN):
            excluded.append((m, "spin dial off centre or unread"))
        else:
            kept.append(m)
    return kept, excluded


def sequence(m):
    walls = [NAMES.get(p[3], "?") for p in sorted(m.predicted, key=lambda p: p[1])
             if p[0] == "cue" and p[1] >= 1 and p[2] == "wall"]
    chain = [p for p in sorted(m.predicted, key=lambda p: p[1]) if p[0] == "cue" and p[1] >= 1]
    if not chain or chain[0][2] != "wall":
        return "no rail first"
    return "-".join(walls[:2]) if len(walls) >= 2 else walls[0] + " only"


def stats(values):
    if not values:
        return ml.NOT_MEASURED
    return (f"n {len(values)} mean {statistics.mean(values):.2f} median {statistics.median(values):.2f}"
            f" max {max(values):.2f}")


def main(argv):
    old_all = ml.parse_motions(Path(argv[1]).read_text(encoding="utf-8"))
    new_all = ml.parse_motions(Path(argv[2]).read_text(encoding="utf-8"))
    lines = ml.cushion_lines(old_all + new_all)
    old, old_excluded = owner_strokes(old_all)
    new, _ = owner_strokes(new_all)
    numbers = {m.id: i for i, m in enumerate(new_all, 1)}
    pairs, unpaired = [], []
    for o in old:
        twin = [n for n in new if abs(n.start - o.start) < 0.10]
        (pairs.append((o, twin[0])) if twin else unpaired.append(o))
    for m, why in old_excluded:
        print(f"excluded t={m.start:.2f}s: {why}")
    for m in unpaired:
        print(f"excluded t={m.start:.2f}s: no owner stroke at this time in the new replay")

    rows = []
    for o, n in pairs:
        band = "full" if n.power >= 0.95 else "medium"
        a = {r["order"]: r for r in ml.compare_cue(o, o.radius, lines)}
        b = {r["order"]: r for r in ml.compare_cue(n, n.radius, lines)}
        for order in range(1, ml.MAX_RAILS + 1):
            ra, rb = a.get(order), b.get(order)
            if not ra and not rb:
                continue
            rows.append({"motion": numbers[n.id], "start_s": round(n.start, 3), "power": n.power, "band": band,
                         "sequence": sequence(n), "rail": order,
                         "wall": NAMES.get((rb or ra)["wall"], ""),
                         "old_status": ra["status"] if ra else "", "old_point_px": (ra or {}).get("point_px"),
                         "old_exit_deg": (ra or {}).get("error_deg"),
                         "new_status": rb["status"] if rb else "", "new_point_px": (rb or {}).get("point_px"),
                         "new_exit_deg": (rb or {}).get("error_deg"),
                         "new_reason": rb["reason"] if rb else ""})
    if len(argv) > 3 and rows:
        with open(argv[3], "w", newline="", encoding="utf-8-sig") as f:
            writer = csv.DictWriter(f, fieldnames=list(rows[0]))
            writer.writeheader()
            writer.writerows(rows)

    print(f"\npaired owner strokes: {len(pairs)}")
    groups = sorted({(r["sequence"], r["band"]) for r in rows})
    for seq, band in groups:
        sel = [r for r in rows if r["sequence"] == seq and r["band"] == band]
        powers = sorted({r["power"] for r in sel})
        print(f"\n== {seq}, {band} ({len({r['motion'] for r in sel})} strokes, charge {powers[0]:.2f}-{powers[-1]:.2f})")
        for order in range(1, ml.MAX_RAILS + 1):
            rr = [r for r in sel if r["rail"] == order]
            if not rr:
                continue
            for tag in ("old", "new"):
                drawn = sum(r[f"{tag}_status"] != "" for r in rr)
                points = [r[f"{tag}_point_px"] for r in rr if r[f"{tag}_point_px"] is not None]
                exits = [r[f"{tag}_exit_deg"] for r in rr if r[f"{tag}_exit_deg"] is not None]
                other = {}
                for r in rr:
                    if r[f"{tag}_status"] not in ("", ml.COMPARED):
                        other[r[f"{tag}_status"]] = other.get(r[f"{tag}_status"], 0) + 1
                signed = f" signed {statistics.mean(exits):+.2f}" if exits else ""
                print(f" rail {order} {tag}: measured {len(points)}/{drawn} | contact px {stats(points)}"
                      f" | exit |deg| {stats([abs(e) for e in exits])}{signed} | {other or ''}")


if __name__ == "__main__":
    main(sys.argv)
