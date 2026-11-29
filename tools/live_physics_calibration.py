"""Learn from timestamped white-ball tracks and validate using PlatoVision's replay CLI."""

import argparse
from contextlib import contextmanager
import csv
from dataclasses import dataclass
import hashlib
import io
import json
import math
import os
from pathlib import Path
import subprocess
import tempfile
import time

# A calibration run shares the machine with the stream and the video decoder.
for variable in ("OMP_NUM_THREADS", "OPENBLAS_NUM_THREADS", "MKL_NUM_THREADS"):
    os.environ[variable] = "1"

import numpy as np
from scipy.optimize import least_squares
from sklearn.metrics import mean_absolute_error
from sklearn.model_selection import GroupKFold


SCHEMA = "plato-live-v1"
WALLS = ("left", "right", "top", "bottom")
NORMALS = np.array(((1, 0), (-1, 0), (0, 1), (0, -1)))
REPLAY_HEADER = [
    "clip", "partition", "table_x", "table_y", "table_width", "table_height", "ball_radius",
    "launch_x", "launch_y", "aim_dx", "aim_dy", "observed_x", "observed_y", "shot_power",
] + [
    f"{name}{ordinal}{suffix}"
    for ordinal in range(1, 4)
    for name, suffix in (("wall", ""), ("x", ""), ("y", ""), ("in", "_deg"), ("out", "_deg"))
] + [f"p{i}_{field}" for i in range(6) for field in ("x", "y", "r")]


@dataclass
class Shot:
    path: Path
    meta: np.ndarray
    bounds: np.ndarray
    pockets: list
    contacts: list
    points: np.ndarray

    @property
    def key(self):
        return f"{self.path.parent.name}/{self.path.stem}"

    @property
    def session(self):
        return self.path.parent.name

    @property
    def radius(self):
        return self.meta[4]

    @property
    def power(self):
        return self.meta[11]


@dataclass
class Profile:
    aspect: float
    radius_fraction: float
    offsets: list
    rules: list

    @property
    def stage(self):
        return max([1] + [rule[0] for rule in self.rules])

    def text(self):
        lines = [f"{SCHEMA} {self.aspect:.9g} {self.radius_fraction:.9g}",
                 " ".join(f"{v:.9g}" for v in self.offsets)]
        for ordinal, previous, wall, *values in self.rules:
            lines.append(f"bounce {ordinal} {previous} {wall} " +
                         " ".join(f"{v:.9g}" for v in values))
        return "\n".join(lines) + "\n"


def read_shot(path):
    with path.open(newline="", encoding="utf-8") as handle:
        rows = csv.reader(handle)
        if next(rows, None) != [SCHEMA]:
            raise ValueError("unexpected shot schema")
        values = {"shot": [], "bounds": [], "pocket": [], "contact": [], "point": []}
        for tag, *data in rows:
            matrix = np.array(data, dtype=float)
            if not np.all(np.isfinite(matrix)):
                raise ValueError("nonfinite observation")
            values[tag].append(matrix)
    (meta,), (bounds,) = values["shot"], values["bounds"]
    pockets, contacts, points = values["pocket"], values["contact"], np.array(values["point"])
    if (len(meta) != 14 or len(bounds) != 4 or len(pockets) != 6 or
            len(contacts) > 3 or any(len(p) != 3 or p[2] <= 0 for p in pockets) or
            points.ndim != 2 or points.shape[1] != 3 or len(points) < 3 or
            not np.all(np.diff(points[:, 0]) > 0) or not np.all(meta[2:5] > 0) or
            not all(len(v) == 10 and v[1] in (0, 1, 2, 3) for v in contacts) or
            not np.all(np.diff([meta[12], *[c[0] for c in contacts]]) > 0) or
            meta[11] != -1 and not 0 <= meta[11] <= 1):
        raise ValueError("invalid shot dimensions or chronology")
    return Shot(path, meta, bounds, pockets, contacts, points)


def atomic_write(path, data):
    with tempfile.NamedTemporaryFile(mode="w", encoding="utf-8", newline="\n",
                                     dir=path.parent, delete=False) as handle:
        temp = Path(handle.name)
        handle.write(data)
    try:
        os.replace(temp, path)
    finally:
        temp.unlink(missing_ok=True)


@contextmanager
def single_worker(directory):
    # OS locks are released even if the training window is closed abruptly.
    with (directory / "worker.lock").open("a+b") as handle:
        if os.name == "nt":
            import msvcrt
            handle.seek(0)
            msvcrt.locking(handle.fileno(), msvcrt.LK_NBLCK, 1)
        else:
            import fcntl
            fcntl.flock(handle, fcntl.LOCK_EX | fcntl.LOCK_NB)
        yield


def save_diagnostics(path, rows):
    names = list(next(iter(rows.values())))
    stream = io.StringIO(newline="")
    writer = csv.DictWriter(stream, fieldnames=names, lineterminator="\n")
    writer.writeheader()
    writer.writerows(rows.values())
    atomic_write(path, stream.getvalue())


def write_replay(path, shots):
    with path.open("w", newline="", encoding="utf-8") as handle:
        writer = csv.writer(handle, lineterminator="\n")
        writer.writerow(REPLAY_HEADER)
        for shot in shots:
            m = shot.meta
            row = [shot.key, shot.session, *[int(x) for x in m[:4]], m[4], *m[5:7],
                   *m[9:11], *m[7:9], "" if shot.power < 0 else shot.power]
            for c in shot.contacts:
                row += [WALLS[int(c[1])], *c[2:4], *c[8:10]]
            row += [""] * (5 * (3 - len(shot.contacts)))
            row += [item for pocket in shot.pockets for item in pocket]
            writer.writerow(row)


def replay(engine, path, profile=None):
    command = [str(engine), "--analyze-cue-replays", str(path)]
    if profile is not None:
        command += ["--live-profile", str(profile)]
    result = subprocess.run(command, check=True, capture_output=True, text=True,
                            encoding="utf-8", timeout=45,
                            creationflags=getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0))
    rows = list(csv.DictReader(io.StringIO(result.stdout)))
    if not rows:
        raise ValueError("engine returned no validation rows")
    found = {(r["clip"], int(r["contact"])): r for r in rows}
    if len(found) != len(rows):
        raise ValueError("duplicate validation rows from engine")
    return found


def observations(shots, baseline, ordinal):
    for s in shots:
        if len(s.contacts) < ordinal:
            continue
        c = s.contacts[ordinal - 1]
        wall = int(c[1])
        previous = -1 if ordinal == 1 else int(s.contacts[ordinal - 2][1])
        normal = NORMALS[wall]
        tangent = abs(normal[::-1])
        incoming, outgoing = c[4:6], c[6:8]
        speed = np.linalg.norm(incoming)
        if speed <= 0:
            continue
        components = np.array((-incoming @ normal, incoming @ tangent,
                               outgoing @ normal, outgoing @ tangent)) / speed
        if (not 6 <= abs(c[8]) <= 78 or not 0.20 <= np.linalg.norm(components[2:]) <= 1.02 or
                components[0] <= 0 or components[2] <= 0 or components[1] * components[3] <= 0):
            continue
        row = baseline.get((s.key, ordinal))
        if row is not None:
            yield s, c, wall, previous, components, row


def fit_coefficients(data):
    def residual(p):
        return (data[:, :2] * p - data[:, 2:]).ravel()
    return least_squares(residual, (0.8, 0.7), bounds=(0.05, 1), loss="soft_l1", f_scale=0.04).x


def angle_mae(data, p):
    predicted = np.degrees(np.arctan2(data[:, 1] * p[1], data[:, 0] * p[0]))
    observed = np.degrees(np.arctan2(data[:, 3], data[:, 2]))
    return mean_absolute_error(observed, predicted)


def fit_rules(shots, baseline, ordinal):
    bins = {}
    for s, c, wall, previous, components, row in observations(shots, baseline, ordinal):
        bins.setdefault((previous, wall, s.power >= 0), []).append(
            (s.session, s.power, abs(c[8]), components, abs(float(row["isolated_rebound_error_deg"]))))
    rules = []
    for (previous, wall, known_power), items in sorted(bins.items()):
        groups, powers, angles, components, baseline_angle = map(np.asarray, zip(*items))
        if len(items) < 24 or len(set(groups)) < 3 or np.ptp(angles) < 10:
            continue
        cross_errors = []
        for train, test in GroupKFold(n_splits=3).split(components, groups=groups):
            cross_errors.append((len(test), angle_mae(components[test], fit_coefficients(components[train])),
                                 np.mean(baseline_angle[test])))
        weights, fitted, original = zip(*cross_errors)
        if np.average(fitted, weights=weights) >= 0.9 * np.average(original, weights=weights):
            continue
        restitution, tangent = fit_coefficients(components)
        rules.append((ordinal, previous, wall, restitution, tangent,
                      min(angles), max(angles), min(powers) if known_power else -1,
                      max(powers) if known_power else -1))
    return rules


def fit_offsets(shots):
    offsets = []
    for wall in range(4):
        values = []
        for s in shots:
            c = s.contacts[0]
            if c[1] != wall:
                continue
            axis = wall // 2
            plane = s.bounds[axis] + (s.bounds[axis + 2] if wall % 2 else 0)
            values.append((s.session, s.meta[axis + 2], c[axis + 2] - plane, s.radius))
        if len(values) < 24 or len({v[0] for v in values}) < 3:
            offsets.append(0.0)
            continue
        sessions, scale, change, radius = zip(*values)
        scale, change, radius = map(np.asarray, (scale, change, radius))

        def fit(indices):
            return least_squares(lambda p: (scale[indices] * p[0] - change[indices]) / radius[indices],
                                 [0.0], bounds=(-0.01, 0.01), loss="soft_l1", f_scale=0.1).x[0]

        errors = np.empty(len(values))
        for train, test in GroupKFold(n_splits=3).split(scale, groups=sessions):
            errors[test] = (scale[test] * fit(train) - change[test]) / radius[test]
        offset = fit(np.arange(len(values))) if np.mean(abs(errors)) < 0.9 * np.mean(abs(change / radius)) else 0.0
        offsets.append(offset)
    return offsets


def group_improvement(original, candidate, groups):
    original, candidate = np.asarray(original), np.asarray(candidate)
    by_session = [np.mean((original - candidate)[groups == g]) for g in np.unique(groups)]
    if len(by_session) < 2:
        return False
    random = np.random.default_rng(71)
    bootstrap = random.choice(by_session, (1200, len(by_session)), replace=True).mean(axis=1)
    return bool(np.mean(candidate) < 0.90 * np.mean(original) and np.quantile(bootstrap, 0.05) > 0)


def same_keys(reference, proposed, shots):
    expected = {(s.key, i + 1) for s in shots for i in range(len(s.contacts))}
    return expected == reference.keys() == proposed.keys()


def score_stage(stage, reference, proposed, shots, offsets, rules):
    if not same_keys(reference, proposed, shots):
        return False, {"reason": "incomplete C++ validation replay"}

    lookup = {s.key: s for s in shots}
    for key, old in reference.items():
        fresh = proposed[key]
        if (old["measured_launch_status"] == "matched" and fresh["measured_launch_status"] != "matched" or
                old["status"] == "matched" and fresh["status"] != "matched"):
            return False, {"reason": "previously matched wall lost", "shot": key[0], "ordinal": key[1]}

    ordinal_scores = []
    improves_endpoint = False
    for i in range(1, 4):
        matched = [(key[0], float(old["measured_launch_endpoint_px"]), float(proposed[key]["measured_launch_endpoint_px"]))
                   for key, old in reference.items() if key[1] == i and
                   old["measured_launch_status"] == proposed[key]["measured_launch_status"] == "matched"]
        if not matched:
            continue
        old = np.array([a / lookup[key].radius for key, a, _ in matched])
        new = np.array([b / lookup[key].radius for key, _, b in matched])
        groups = np.asarray([lookup[key].session for key, _, _ in matched])
        ordinal_scores.append({"ordinal": i, "n": len(matched),
                               "old_endpoint_ball_radii": float(old.mean()),
                               "new_endpoint_ball_radii": float(new.mean())})
        if new.mean() > old.mean() + 0.03:
            return False, {"reason": "accumulated endpoint error increased", "contacts": ordinal_scores}
        improves_endpoint |= i >= stage and len(matched) >= 10 and group_improvement(old, new, groups)

    isolated_reports = []
    isolated_success = False
    for ordinal, previous, wall, *p in rules:
        if ordinal != stage:
            continue
        min_angle, max_angle, min_power, max_power = p[2:]
        rows = [(s, c) for s, c, w, prev, _, _ in observations(shots, reference, ordinal)
                if w == wall and prev == previous and min_angle <= abs(c[8]) <= max_angle and
                ((s.power < 0 and min_power < 0) or 0 <= min_power <= s.power <= max_power)]
        if len(rows) < 10:
            return False, {"reason": "independent bounce observations missing", "wall": WALLS[wall]}
        old, new = [[abs(float(engine_rows[s.key, ordinal]["isolated_rebound_error_deg"])) for s, _ in rows]
                    for engine_rows in (reference, proposed)]
        if not group_improvement(old, new, np.asarray([s.session for s, _ in rows])):
            return False, {"reason": "rebound angle did not improve on holdout", "wall": WALLS[wall],
                           "old_angle_deg": float(np.mean(old)), "new_angle_deg": float(np.mean(new))}
        normal = NORMALS[wall]
        tangent = abs(normal[::-1])
        observed_speeds, fitted_speeds = [], []
        for _, contact in rows:
            incoming, outgoing = contact[4:6], contact[6:8]
            observed_speeds.append(np.linalg.norm(outgoing))
            fitted_speeds.append(math.hypot(p[0] * (incoming @ normal), p[1] * (incoming @ tangent)))
        isolated_reports.append({"wall": WALLS[wall], "previous": WALLS[previous] if previous >= 0 else None,
                                 "n": len(rows), "old_angle_deg": float(np.mean(old)),
                                 "new_angle_deg": float(np.mean(new)),
                                 "mean_outgoing_speed_error_px_per_second":
                                     float(mean_absolute_error(observed_speeds, fitted_speeds))})
        isolated_success = True

    # A wall-plane change must also reduce accumulated error in the actual engine.
    if stage == 1:
        for wall, offset in enumerate(offsets):
            if offset == 0:
                continue
            rows = [s for s in shots if s.contacts[0][1] == wall]
            if len(rows) < 10:
                return False, {"reason": "independent wall observations missing", "wall": WALLS[wall]}
            scores = [[abs(float(engine_rows[s.key, 1]["plane_error_px"])) / s.radius for s in rows]
                      for engine_rows in (reference, proposed)]
            if not group_improvement(*scores, np.asarray([s.session for s in rows])):
                return False, {"reason": "wall geometry did not improve on holdout", "wall": WALLS[wall]}
        if any(offsets) and not improves_endpoint:
            return False, {"reason": "geometry correction did not improve replay endpoints", "contacts": ordinal_scores}

    return isolated_success or improves_endpoint, {"contacts": ordinal_scores,
                                                    "rebound_angle_checks": isolated_reports,
                                                    "isolated_rebound_improved": isolated_success,
                                                    "replay_endpoint_improved": improves_endpoint}


def measure_drag(shots):
    # Individual straight legs provide a diagnostic in table widths/s^2.
    # Range and power prediction in the game engine is validated separately.
    values = []
    for s in shots:
        start = s.meta[7:9]
        time = s.meta[12]
        endpoints = [(c[0], c[2:4]) for c in s.contacts]
        if not endpoints:
            endpoints = [(s.points[-1, 0], s.points[-1, 1:3])]
        for end_time, end_point in endpoints:
            axis = end_point - start
            crop = s.points[(s.points[:, 0] > time + 0.045) & (s.points[:, 0] < end_time - 0.045)]
            if len(crop) >= 8 and crop[-1, 0] - crop[0, 0] >= 0.25 and np.linalg.norm(axis) > 0:
                t = crop[:, 0] - crop[0, 0]
                distance = ((crop[:, 1:3] - crop[0, 1:3]) @ (axis / np.linalg.norm(axis))) / s.meta[2]
                fit = least_squares(lambda p: p[0] * t + p[1] * t**2 - distance, (1, -0.2),
                                    loss="soft_l1", f_scale=0.008).x
                if fit[0] > 0 and fit[0] + 2 * fit[1] * t[-1] > 0 and fit[1] < 0:
                    values.append(-2 * fit[1])
            start, time = end_point, end_time
    return {"straight_legs": len(values),
            "median_table_widths_per_second_squared": float(np.median(values)) if values else None}


def calibrate(directory, engine, shots, rejected):
    bounces = [s for s in shots if s.contacts]
    report = {"schema": SCHEMA, "shots": len(shots), "invalid_files": rejected, "stages": [],
              "rebound_shots": len(bounces),
              "mean_absolute_aim_error_deg": float(np.mean([abs(s.meta[13]) for s in shots])) if shots else None}
    if not shots:
        report["status"] = "waiting_for_shots"
        return report

    sessions = sorted({s.session for s in bounces})
    report["sessions"] = len(sessions)
    if len(sessions) < 5:
        report["status"] = "waiting_for_independent_sessions"
        report["drag"] = measure_drag(shots)
        return report

    # All shots from a single recording session belong to only one partition.
    test_sessions = set(sessions[-max(2, math.ceil(len(sessions) / 4)):])
    train = [s for s in bounces if s.session not in test_sessions]
    aspect = float(np.median([s.meta[3] / s.meta[2] for s in train]))
    radius_fraction = float(np.median([s.radius / s.meta[2] for s in train]))

    def fits_layout(s):
        return (abs(s.meta[3] / s.meta[2] - aspect) <= 0.02 * aspect and
                abs(s.radius / s.meta[2] - radius_fraction) <= 0.15 * radius_fraction)

    train = [s for s in train if fits_layout(s)]
    test = [s for s in bounces if s.session in test_sessions and fits_layout(s)]
    report["training_shots"], report["holdout_shots"] = len(train), len(test)
    report["drag"] = {
        "training": measure_drag([s for s in shots if s.session in sessions and
                                  s.session not in test_sessions and fits_layout(s)]),
        "holdout": measure_drag([s for s in shots if s.session in test_sessions and fits_layout(s)]),
    }
    if len(train) < 24 or len(test) < 10 or len({s.session for s in train}) < 3 or len({s.session for s in test}) < 2:
        report["status"] = "waiting_for_matching_layout_and_holdout"
        return report

    with tempfile.TemporaryDirectory(dir=directory) as td:
        train_path, test_path, candidate_path = (Path(td) / name for name in ("train.csv", "test.csv", "candidate.profile"))
        write_replay(train_path, train)
        write_replay(test_path, test)
        train_reference = replay(engine, train_path)
        reference = replay(engine, test_path)
        save_diagnostics(directory / "holdout-baseline.csv", reference)
        offsets = fit_offsets(train)
        kept_rules = []
        accepted = None
        for stage in (1, 2, 3):
            rules = fit_rules(train, train_reference, stage)
            if not rules and (stage > 1 or not any(offsets)):
                report["stages"].append({"stage": stage, "passed": False, "reason": "no cross-validated fit"})
                break
            candidate = Profile(aspect, radius_fraction, offsets, kept_rules + rules)
            candidate_path.write_text(candidate.text(), encoding="ascii")
            proposed = replay(engine, test_path, candidate_path)
            save_diagnostics(directory / "holdout-tested.csv", proposed)
            passed, scores = score_stage(stage, reference, proposed, test, offsets, candidate.rules)
            report["stages"].append({"stage": stage, "passed": passed,
                                     "candidate": candidate.text(), **scores})
            if not passed:
                break
            accepted = candidate
            kept_rules = candidate.rules
            reference = proposed

        approved_path = directory / "approved.profile"
        report["status"] = "no_profile_passed"
        if accepted is not None:
            report["tested_profile"] = accepted.text()
            if approved_path.exists():
                # Keep a proven release until a new candidate improves independently.
                incumbent = replay(engine, test_path, approved_path)
                old_stage = max([1] + [int(line.split()[1]) for line in approved_path.read_text().splitlines()
                                        if line.startswith("bounce ")])
                passed, comparison = score_stage(accepted.stage, incumbent, reference, test,
                                                 accepted.offsets, accepted.rules)
                report["against_approved"] = comparison
                if not passed or accepted.stage < old_stage:
                    report["status"] = "previous_profile_kept"
                    return report
            content = accepted.text()
            version = hashlib.sha256(content.encode("ascii")).hexdigest()[:16]
            history = directory / "profiles"
            history.mkdir(exist_ok=True)
            atomic_write(history / f"{version}.profile", content)
            atomic_write(approved_path, content)
            report["status"] = "approved"
            report["approved_stage"] = accepted.stage
            report["approved_version"] = version
    return report


def run(directory, engine, watch, interval):
    cache = {}
    previous = None
    while True:
        paths = sorted(directory.glob("sessions/*/*.csv"))
        if paths != previous:
            previous = paths
            for path in paths:
                if path not in cache:
                    try:
                        cache[path] = read_shot(path)
                    except (ValueError, OSError, KeyError):
                        cache[path] = None
            shots = [cache[path] for path in paths if cache[path] is not None]
            try:
                report = calibrate(directory, engine, shots, len(paths) - len(shots))
            except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
                report = {"status": "validation_error", "error": str(error)[:1200]}
                previous = None
            atomic_write(directory / "report.json", json.dumps(report, indent=2, allow_nan=False) + "\n")
            print(f"Live calibration {report['status']} ({len(shots)} shots)", flush=True)
            if not watch and report["status"] == "validation_error":
                return 2
        if not watch:
            return 0
        time.sleep(interval)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("directory", type=Path)
    parser.add_argument("--engine", required=True, type=Path)
    parser.add_argument("--watch", action="store_true")
    parser.add_argument("--interval", type=float, default=120.0)
    args = parser.parse_args()
    directory = args.directory.resolve()
    directory.mkdir(parents=True, exist_ok=True)
    engine = args.engine.resolve()
    if not engine.is_file() or not math.isfinite(args.interval) or args.interval <= 0:
        parser.error("The built PlatoVision executable and a positive interval are required.")
    with single_worker(directory):
        return run(directory, engine, args.watch, args.interval)


if __name__ == "__main__":
    raise SystemExit(main())
