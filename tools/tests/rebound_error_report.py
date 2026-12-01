"""Summarize rebound_error_map output.

    rebound_error_map <sessions> > contacts.csv
    python -I tools/tests/rebound_error_report.py contacts.csv

Errors are predicted minus measured outgoing angle from the cushion normal,
in degrees. Positive means the prediction leaves the rail too wide.
"""

import csv
import sys

import numpy as np


def load(path):
    with open(path, newline="", encoding="utf-8") as handle:
        rows = list(csv.DictReader(handle))
    numeric = ["contact", "power", "speed_heights_per_s", "side_spin", "tip_y", "in_deg", "out_deg",
               "tangent_ratio", "predicted_plain_deg", "predicted_spin_deg", "error_plain_deg",
               "error_spin_deg", "signed_error_spin_deg", "dial_age_s"]
    for row in rows:
        for key in numeric:
            row[key] = float(row[key]) if row[key] not in ("", "nan") else float("nan")
    return rows


def describe(label, values, width=34):
    values = np.asarray([v for v in values if np.isfinite(v)])
    if not len(values):
        return
    print(f"{label:<{width}} n={len(values):>3}  bias={values.mean():+6.2f}  "
          f"MAE={np.abs(values).mean():5.2f}  median|e|={np.median(np.abs(values)):5.2f}  "
          f"p90|e|={np.percentile(np.abs(values), 90):5.2f}")


def group(rows, key, title, error="error_spin_deg", minimum=3):
    print(f"\n## {title}")
    buckets = {}
    for row in rows:
        buckets.setdefault(key(row), []).append(row[error])
    for name in sorted(buckets, key=str):
        if len(buckets[name]) >= minimum:
            describe(str(name), buckets[name])


def correlation(rows, x_key, y_key="error_spin_deg"):
    pairs = np.array([(r[x_key], r[y_key]) for r in rows
                      if np.isfinite(r[x_key]) and np.isfinite(r[y_key])])
    if len(pairs) < 5 or np.std(pairs[:, 0]) == 0:
        return float("nan"), len(pairs), float("nan")
    slope = np.polyfit(pairs[:, 0], pairs[:, 1], 1)[0]
    return float(np.corrcoef(pairs[:, 0], pairs[:, 1])[0, 1]), len(pairs), float(slope)


def main(path):
    everything = load(path)
    # A spin label of 0 means the tip was not read, so the prediction cannot
    # be judged. Legacy sessions were recorded with a centred tip.
    unknown = [r for r in everything if r["spin_source"] == "unknown"]
    rows = [r for r in everything if r["spin_source"] != "unknown"]
    print(f"contacts {len(everything)}, shots {len({(r['session'], r['shot']) for r in everything})}; "
          f"{len(unknown)} contacts with an unknown tip are reported separately")

    print("\n## Overall (known tip)")
    describe("built-in, without side spin", [r["error_plain_deg"] for r in rows])
    describe("built-in, with side spin", [r["error_spin_deg"] for r in rows])
    describe("legacy centred-tip sessions", [r["error_spin_deg"] for r in rows if r["spin_source"] == "legacy"])
    describe("unknown tip (not judged)", [r["error_spin_deg"] for r in unknown])
    ages = np.array([r["dial_age_s"] for r in unknown if np.isfinite(r["dial_age_s"])])
    if len(ages):
        read = ages[ages >= 0]
        print(f"{'unknown tip: dial age at launch':<34} n={len(ages):>3}  never read={int(np.sum(ages < 0))}  "
              f"median age={np.median(read) if len(read) else float('nan'):.2f} s")

    group(rows, lambda r: f"{int(r['contact'])} {r['wall']:<6} after {r['previous_wall'] or '-'}",
          "By contact order, wall and previous wall")

    def band(r):
        low = int(r["in_deg"] // 10) * 10
        return f"{int(r['contact'])} {'side' if r['wall'] in ('left', 'right') else 'end '} {low:>2}-{low + 10:<2} deg"
    group(rows, band, "By incoming angle band")

    spun = [r for r in rows if abs(r["side_spin"]) > 0.025]
    centred = [r for r in rows if abs(r["side_spin"]) <= 0.025]
    print("\n## Side spin")
    describe("centred tip", [r["error_spin_deg"] for r in centred])
    describe("side spin, without adjustment", [r["error_plain_deg"] for r in spun])
    describe("side spin, with adjustment", [r["error_spin_deg"] for r in spun])
    for source in ("dial", "keypad"):
        subset = [r for r in spun if r["spin_source"] == source]
        describe(f"  {source}, without adjustment", [r["error_plain_deg"] for r in subset])
        describe(f"  {source}, with adjustment", [r["error_spin_deg"] for r in subset])
    # How much of the measured change does the spin model explain? 1 is exact.
    ratios = []
    for r in spun:
        model = r["predicted_spin_deg"] - r["predicted_plain_deg"]
        needed = r["out_deg"] - r["predicted_plain_deg"]
        if abs(model) > 0.5:
            ratios.append(needed / model)
    if ratios:
        ratios = np.array(ratios)
        print(f"{'needed / modelled spin effect':<34} n={len(ratios):>3}  median={np.median(ratios):+5.2f}  "
              f"IQR=[{np.percentile(ratios, 25):+5.2f}, {np.percentile(ratios, 75):+5.2f}]")
    group(spun, lambda r: f"{int(r['contact'])} {r['wall']:<6} {'right' if r['side_spin'] > 0 else 'left '}",
          "Side-spin contacts by order, wall and direction")

    print("\n## What the residual follows (correlation with error, slope per unit)")
    for key, label in (("tip_y", "vertical tip offset (dial)"), ("power", "charge"),
                       ("speed_heights_per_s", "incoming speed"), ("in_deg", "incoming angle")):
        subset = [r for r in rows if not (key == "tip_y" and r["spin_source"] != "dial")
                  and not (key == "power" and r["power"] < 0)]
        rho, n, slope = correlation(subset, key)
        print(f"{label:<34} n={n:>3}  r={rho:+5.2f}  slope={slope:+7.3f} deg/unit")

    print("\n## Largest errors")
    for r in sorted(rows, key=lambda r: -abs(r["error_spin_deg"]))[:12]:
        print(f"{r['session'][:16]} shot {r['shot']:>3} c{int(r['contact'])} {r['wall']:<6} "
              f"in {r['in_deg']:5.1f} out {r['out_deg']:5.1f} pred {r['predicted_spin_deg']:5.1f} "
              f"err {r['error_spin_deg']:+6.2f} spin {r['side_spin']:+.2f} ({r['spin_source']}) "
              f"power {r['power']:.2f}")


if __name__ == "__main__":
    main(sys.argv[1])
