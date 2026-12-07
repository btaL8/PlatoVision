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


# Matches dialFreshSeconds in PlatoVision/SpinIndicator.h.
DIAL_FRESH_SECONDS = 0.40
SCHEMA = "plato-live-v1"
TURNS = ("mine", "other", "unsettled")
# Shots record up to four cushion contacts. The replay format and the fitted
# rebound stages cover the first three.
REPLAYED_CONTACTS = 3
WALLS = ("left", "right", "top", "bottom")
SEGMENTS = ("top", "bottom", "left_upper", "left_lower", "right_upper", "right_lower")
SEGMENT_WALLS = (2, 3, 0, 0, 1, 1)
NORMALS = np.array(((1, 0), (-1, 0), (0, 1), (0, -1)))
REPLAY_HEADER = [
    "clip", "partition", "table_x", "table_y", "table_width", "table_height", "ball_radius",
    "launch_x", "launch_y", "aim_dx", "aim_dy", "observed_x", "observed_y", "shot_power",
] + [
    f"{name}{ordinal}{suffix}"
    for ordinal in range(1, 4)
    for name, suffix in (("wall", ""), ("x", ""), ("y", ""), ("in", "_deg"), ("out", "_deg"))
] + [f"p{i}_{field}" for i in range(6) for field in ("x", "y", "r")] + ["side_spin"]


@dataclass
class Shot:
    path: Path
    meta: np.ndarray
    bounds: np.ndarray
    pockets: list
    contacts: list
    points: np.ndarray
    capture: np.ndarray | None = None
    spin_key: int | None = None
    spin_tip: np.ndarray | None = None
    # Whose turn the player bar showed before the shot: "mine", "other",
    # "unsettled", or None for files saved before the turn check.
    turn: str | None = None

    @property
    def spin_source(self):
        if self.spin_tip is not None:
            return "indicator"
        if self.spin_key:
            return "manual"
        return "unknown"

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

    @property
    def cue_center_gap(self):
        return float(np.linalg.norm(self.meta[5:7] - self.meta[7:9]))

    @property
    def cue_centers_consistent(self):
        # Both estimates come from the same ball in one capture. A separation
        # larger than half the recorded radius is incompatible with refinement.
        return self.cue_center_gap <= 0.5 * self.radius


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
        version = 3 if any(len(rule) == 11 for rule in self.rules) else 2
        lines = [f"plato-profile-v{version} {self.aspect:.9g} {self.radius_fraction:.9g}",
                 " ".join(f"{v:.9g}" for v in self.offsets)]
        for ordinal, previous, wall, *values in self.rules:
            tag = "power_bounce" if len(values) == 8 else "bounce"
            lines.append(f"{tag} {ordinal} {previous} {wall} " +
                         " ".join(f"{v:.9g}" for v in values))
        return "\n".join(lines) + "\n"


def read_shot(path):
    with path.open(newline="", encoding="utf-8") as handle:
        rows = csv.reader(handle)
        if next(rows, None) != [SCHEMA]:
            raise ValueError("unexpected shot schema")
        # tail_point rows follow the last contact for offline re-measurement only.
        # spin_age is a diagnostic for shots saved without a dial reading.
        values = {"shot": [], "bounds": [], "pocket": [], "contact": [], "point": [], "tail_point": [],
                  "capture": [], "spin": [], "spin_tip": [], "spin_age": []}
        turn = None
        for tag, *data in rows:
            if tag == "turn":
                if turn is not None or len(data) != 4 or data[0] not in TURNS:
                    raise ValueError("invalid turn row")
                turn = data[0]
                continue
            matrix = np.array(data, dtype=float)
            if not np.all(np.isfinite(matrix)):
                raise ValueError("nonfinite observation")
            values[tag].append(matrix)
    (meta,), (bounds,) = values["shot"], values["bounds"]
    pockets, contacts, points = values["pocket"], values["contact"], np.array(values["point"])
    captures = values["capture"]
    if (len(meta) != 14 or len(bounds) != 4 or len(pockets) != 6 or
            len(contacts) > 4 or any(len(p) != 3 or p[2] <= 0 for p in pockets) or
            points.ndim != 2 or points.shape[1] != 3 or len(points) < 3 or
            not np.all(np.diff(points[:, 0]) > 0) or not np.all(meta[2:5] > 0) or
            not all(len(v) in (10, 11) and v[1] in (0, 1, 2, 3) for v in contacts) or
            not np.all(np.diff([meta[12], *[c[0] for c in contacts]]) > 0) or
            meta[11] != -1 and not 0 <= meta[11] <= 1):
        raise ValueError("invalid shot dimensions or chronology")
    capture = None
    if captures:
        (capture,) = captures
        if (len(capture) != 5 or not 0 <= capture[0] <= capture[2] <= meta[12] <= capture[3] or
                capture[4] not in (0, 1) or
                (meta[11] < 0 and capture[1] != -1) or
                (meta[11] >= 0 and not 0 <= capture[1] <= capture[2])):
            raise ValueError("invalid capture timestamps")
    for contact in contacts:
        if len(contact) == 11 and (
                contact[10] not in range(len(SEGMENTS)) or
                SEGMENT_WALLS[int(contact[10])] != int(contact[1])):
            raise ValueError("invalid cushion segment")
    spin_key = None
    if values["spin"]:
        (spin,), = values["spin"]
        if spin not in range(10):
            raise ValueError("invalid spin label")
        spin_key = int(spin)
    tip = None
    if values["spin_tip"]:
        (tip,) = values["spin_tip"]
        if (len(tip) != 3 or np.linalg.norm(tip[:2]) > 1 or not spin_key or capture is None or
                not 0 <= tip[2] <= capture[2] or capture[3] - tip[2] > DIAL_FRESH_SECONDS + 0.001):
            raise ValueError("invalid spin indicator reading")
    elif values["spin_age"] and capture is not None:
        # Saved while the live window was 0.20 s: the last dial reading,
        # still current under the 0.40 s window, is the shot's spin.
        (age_row,) = values["spin_age"]
        if (len(age_row) == 3 and 0 <= age_row[0] <= DIAL_FRESH_SECONDS and
                np.linalg.norm(age_row[1:]) <= 1):
            tip = np.array([age_row[1], age_row[2], capture[3] - age_row[0]])
    return Shot(path, meta, bounds, pockets, contacts, points, capture, spin_key, tip, turn)


def owner_shots(shots):
    """The shots taken on the owner's confirmed turn, and how many of the
    rest were another player's, unsettled, or saved before the turn check."""
    used = [s for s in shots if s.turn == "mine"]
    excluded = {"other": 0, "unsettled": 0, "untagged": 0}
    for shot in shots:
        if shot.turn != "mine":
            excluded[shot.turn or "untagged"] += 1
    return used, excluded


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
            # The replay format holds three contacts; fourth contacts are not replayed.
            for c in shot.contacts[:REPLAYED_CONTACTS]:
                row += [WALLS[int(c[1])], *c[2:4], *c[8:10]]
            row += [""] * (5 * (REPLAYED_CONTACTS - len(shot.contacts[:REPLAYED_CONTACTS])))
            row += [item for pocket in shot.pockets for item in pocket]
            side = shot.spin_tip[0] if shot.spin_tip is not None else (
                0.6 * ((shot.spin_key - 1) % 3 - 1) if shot.spin_key else "")
            writer.writerow([*row, side])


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


def coefficients_at(coefficients, fraction):
    if fraction is None:
        return coefficients
    return coefficients[:2] + np.asarray(fraction)[..., None] * (coefficients[2:] - coefficients[:2])


def fit_coefficients(data, fraction=None):
    def residual(p):
        return (data[:, :2] * coefficients_at(p, fraction) - data[:, 2:]).ravel()
    initial = (0.8, 0.7) if fraction is None else (0.8, 0.7, 0.8, 0.7)
    return least_squares(residual, initial, bounds=(0.05, 1), loss="soft_l1", f_scale=0.04).x


def angle_mae(data, p):
    outgoing = data[:, :2] * p
    predicted = np.degrees(np.arctan2(outgoing[:, 1], outgoing[:, 0]))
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
        # Only compare low and high charge where several sessions sampled
        # both at overlapping angles. This keeps a changed aim from standing
        # in for a changed pull.
        mid = (min(powers) + max(powers)) / 2
        low = powers < mid
        varied = (known_power and np.ptp(powers) >= 0.20 and
                  len(set(groups[low]) & set(groups[~low])) >= 3 and
                  min(np.max(angles[low]), np.max(angles[~low])) -
                  max(np.min(angles[low]), np.min(angles[~low])) >= 10)
        fixed_errors, curve_errors, original_errors, weights = [], [], [], []
        for train, test in GroupKFold(n_splits=3).split(components, groups=groups):
            weights.append(len(test))
            original_errors.append(np.mean(baseline_angle[test]))
            fixed = fit_coefficients(components[train])
            fixed_errors.append(angle_mae(components[test], fixed))
            if varied and np.ptp(powers[train]) >= 0.20:
                lo, hi = min(powers[train]), max(powers[train])
                curve = fit_coefficients(components[train], (powers[train] - lo) / (hi - lo))
                t = np.clip((powers[test] - lo) / (hi - lo), 0, 1)
                curve_errors.append(angle_mae(components[test], coefficients_at(curve, t)))
        use_curve = (len(curve_errors) == len(fixed_errors) and
                     np.average(curve_errors, weights=weights) < 0.90 * np.average(fixed_errors, weights=weights))
        errors = curve_errors if use_curve else fixed_errors
        if np.average(errors, weights=weights) >= 0.90 * np.average(original_errors, weights=weights):
            continue
        lo, hi = min(powers), max(powers)
        fitted = fit_coefficients(components, (powers - lo) / (hi - lo) if use_curve else None)
        rules.append((ordinal, previous, wall, *fitted[:2], min(angles), max(angles), lo, hi, *fitted[2:]))
    return rules


def fit_offsets(shots, baseline):
    offsets = []
    for wall in range(4):
        values = []
        for s in shots:
            c = s.contacts[0]
            if c[1] != wall:
                continue
            axis = wall // 2
            error = baseline[s.key, 1]["plane_error_px"]
            if error:
                # Native replay uses the current contact planes for old captures too.
                shift = -float(error) * NORMALS[wall, axis]
                values.append((s.session, s.meta[axis + 2], shift, s.radius))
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
    expected = {(s.key, i + 1) for s in shots for i in range(min(len(s.contacts), REPLAYED_CONTACTS))}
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
        detected = [(key[0], float(row["endpoint_error_px"]), float(proposed[key]["endpoint_error_px"]))
                    for key, row in reference.items() if key[1] == i and
                    row["status"] == proposed[key]["status"] == "matched"]
        detected_errors = [
            [entry[column] / lookup[entry[0]].radius for entry in detected] for column in (1, 2)
        ]
        detected_p90 = [float(np.quantile(errors, 0.9)) if errors else None
                        for errors in detected_errors]
        ordinal_scores.append({"ordinal": i, "n": len(matched),
                               "old_endpoint_ball_radii": float(old.mean()),
                               "new_endpoint_ball_radii": float(new.mean()),
                               "detected_aim_endpoint_p90_ball_radii": detected_p90})
        if (new.mean() > old.mean() + 0.03 or
                len(detected) >= 10 and detected_p90[1] > detected_p90[0] + 0.03):
            return False, {"reason": "accumulated endpoint error increased", "contacts": ordinal_scores}
        improves_endpoint |= i >= stage and len(matched) >= 10 and group_improvement(old, new, groups)

    isolated_reports = []
    isolated_success = False
    for ordinal, previous, wall, *p in rules:
        if ordinal != stage:
            continue
        min_angle, max_angle, min_power, max_power = p[2:6]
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
        if len(p) == 8:
            # Check independent shots on both sides of a graded rule.
            low = np.asarray([s.power < (min_power + max_power) * 0.5 for s, _ in rows])
            for mask in (low, ~low):
                sessions = {s.session for (s, _), use in zip(rows, mask) if use}
                if len(sessions) < 2 or np.mean(np.asarray(new)[mask]) >= np.mean(np.asarray(old)[mask]):
                    return False, {"reason": "power range not confirmed on holdout", "wall": WALLS[wall]}
        normal = NORMALS[wall]
        tangent = abs(normal[::-1])
        observed_speeds, fitted_speeds = [], []
        for shot, contact in rows:
            coefficients = p[:2]
            if len(p) == 8:
                fraction = (shot.power - min_power) / (max_power - min_power)
                coefficients = coefficients_at(np.asarray(p[:2] + p[6:]), fraction)
            incoming, outgoing = contact[4:6], contact[6:8]
            observed_speeds.append(np.linalg.norm(outgoing))
            fitted_speeds.append(math.hypot(coefficients[0] * (incoming @ normal), coefficients[1] * (incoming @ tangent)))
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


def drag_samples(shot):
    # Individual straight legs provide a diagnostic in table widths/s^2.
    # Range and power prediction in the game engine is validated separately.
    values = []
    start, time = shot.meta[7:9], shot.meta[12]
    endpoints = [(c[0], c[2:4]) for c in shot.contacts]
    if not endpoints or shot.capture is not None and shot.capture[4] == 1:
        endpoints.append((shot.points[-1, 0], shot.points[-1, 1:3]))
    for end_time, end_point in endpoints:
        axis = end_point - start
        crop = shot.points[(shot.points[:, 0] > time + 0.045) & (shot.points[:, 0] < end_time - 0.045)]
        if len(crop) >= 8 and crop[-1, 0] - crop[0, 0] >= 0.25 and np.linalg.norm(axis) > 0:
            t = crop[:, 0] - crop[0, 0]
            distance = ((crop[:, 1:3] - crop[0, 1:3]) @ (axis / np.linalg.norm(axis))) / shot.meta[2]
            fit = least_squares(lambda p: p[0] * t + p[1] * t**2 - distance, (1, -0.2),
                                loss="soft_l1", f_scale=0.008).x
            if fit[0] > 0 and fit[0] + 2 * fit[1] * t[-1] > 0 and fit[1] < 0:
                values.append(-2 * fit[1])
        start, time = end_point, end_time
    return values


def measure_drag(shots):
    values = [value for shot in shots if shot.contacts or shot.power >= 0 for value in drag_samples(shot)]
    return {"straight_legs": len(values),
            "median_table_widths_per_second_squared": float(np.median(values)) if values else None}


def launch_diagnostics(shot):
    points, meta = shot.points, shot.meta
    wall_time = shot.contacts[0][0] if shot.contacts else math.inf
    early = points[(points[:, 0] < wall_time) & (points[:, 0] - points[0, 0] <= 0.12)]
    speed = fitted_error = residual = None
    if len(early) >= 3:
        t = early[:, 0] - early[0, 0]
        design = np.column_stack((np.ones_like(t), t))
        position = early[:, 1:3]
        model = np.linalg.lstsq(design, position, rcond=None)[0]
        velocity = model[1]
        noise = np.linalg.norm(position - design @ model, axis=1)
        if np.linalg.norm(velocity) * t[-1] > shot.radius:
            residual = float(np.sqrt(np.mean(noise**2)) / shot.radius)
            direction = meta[9:11]
            cross = direction[0] * velocity[1] - direction[1] * velocity[0]
            fitted_error = math.degrees(math.atan2(cross, direction @ velocity))
            speed = float(np.linalg.norm(velocity))

    stop_distance = None
    if shot.capture is not None and shot.capture[4] == 1:
        path = np.array([meta[7:9], *[contact[2:4] for contact in shot.contacts], points[-1, 1:3]])
        if not shot.contacts or points[-1, 0] > shot.contacts[-1][0]:
            stop_distance = float(np.linalg.norm(np.diff(path, axis=0), axis=1).sum())

    return {
        "shot": shot.key,
        "session": shot.session,
        "power_percent": float(100 * shot.power) if shot.power >= 0 else None,
        "spin_source": shot.spin_source,
        "spin_key": shot.spin_key or None,
        "spin_x": float(shot.spin_tip[0]) if shot.spin_tip is not None else None,
        "spin_y": float(shot.spin_tip[1]) if shot.spin_tip is not None else None,
        "wall_contacts": len(shot.contacts),
        "cue_center_gap_px": shot.cue_center_gap,
        "cue_centers_consistent": shot.cue_centers_consistent,
        "stored_aim_error_deg": float(meta[13]),
        "early_motion_aim_error_deg": fitted_error,
        "early_motion_residual_ball_radii": residual,
        "early_speed_px_per_second": speed,
        "complete_stop_path_px": stop_distance,
        "deceleration_widths_per_second_squared": (
            float(np.median(deceleration)) if (deceleration := drag_samples(shot)) else None),
        "launch_bracket_ms": (float(1000 * (shot.capture[3] - shot.capture[2]))
                              if shot.capture is not None else None),
        "aim_age_at_first_motion_ms": (float(1000 * (shot.capture[3] - shot.capture[0]))
                                       if shot.capture is not None else None),
        "power_age_at_first_motion_ms": (float(1000 * (shot.capture[3] - shot.capture[1]))
                                         if shot.capture is not None and shot.power >= 0 else None),
    }


def angle_summary(rows):
    errors = np.array([abs(row["stored_aim_error_deg"]) for row in rows])
    return {"shots": len(errors), "mae_deg": float(errors.mean()) if len(errors) else None,
            "median_deg": float(np.median(errors)) if len(errors) else None,
            "p90_deg": float(np.quantile(errors, 0.9)) if len(errors) else None}


def power_study(rows, shots, field, pixel_units=True):
    by_key = {s.key: s for s in shots}
    sample = [(row["power_percent"] / 100,
               row[field] / (by_key[row["shot"]].meta[2] if pixel_units else 1), row["session"])
              for row in rows if row["power_percent"] is not None and row[field] is not None and
              (row["wall_contacts"] or field != "early_speed_px_per_second" or
               row["early_motion_residual_ball_radii"] <= 0.35)]
    groups = np.asarray([r[2] for r in sample])
    result = {"shots": len(sample), "sessions": len(set(groups)), "status": "collecting"}
    if not sample:
        return result
    x, y = np.array([row[:2] for row in sample]).T
    result["observed_power_percent"] = [float(100 * x.min()), float(100 * x.max())]
    if len(sample) < 9 or len(set(groups)) < 3:
        return result

    prediction, reference, observed = [], [], []
    for train, test in GroupKFold(n_splits=3).split(x, groups=groups):
        a, b = x[train], y[train]
        if len(set(np.round(a, 2))) < 3:
            continue
        fit = least_squares(lambda p: p[0] + p[1] * a - b,
                            [np.median(b), 0.0],
                            bounds=([0, 0 if pixel_units else -np.inf], np.inf), loss="soft_l1",
                            f_scale=max(0.1 * np.median(b), 1e-6)).x
        covered = test[(x[test] >= a.min()) & (x[test] <= a.max())]
        observed.extend(y[covered])
        prediction.extend(fit[0] + fit[1] * x[covered])
        reference.extend([float(np.median(b))] * len(covered))
    if len(observed) >= 3:
        result.update(status="grouped_diagnostic", tested_shots=len(observed),
                      constant_mae=float(mean_absolute_error(observed, reference)),
                      power_mae=float(mean_absolute_error(observed, prediction)))
    return result


def wall_measurements(directory, shots):
    rows = {}
    by_wall = {}
    for shot in shots:
        for ordinal, contact in enumerate(shot.contacts, start=1):
            index = int(contact[1])
            axis = index // 2
            plane = shot.bounds[axis] + (shot.bounds[axis + 2] if index % 2 else 0)
            speed_in = float(np.linalg.norm(contact[4:6]))
            speed_out = float(np.linalg.norm(contact[6:8]))
            rows[shot.key, ordinal] = {
                "shot": shot.key, "ordinal": ordinal, "wall": WALLS[index],
                "segment": SEGMENTS[int(contact[10])] if len(contact) == 11 else None,
                "spin_key": shot.spin_key or None,
                "spin_source": shot.spin_source,
                "spin_x": float(shot.spin_tip[0]) if shot.spin_tip is not None else None,
                "spin_y": float(shot.spin_tip[1]) if shot.spin_tip is not None else None,
                "power_percent": float(100 * shot.power) if shot.power >= 0 else None,
                "plane_offset_px": float(contact[axis + 2] - plane),
                "plane_offset_ball_radii": float((contact[axis + 2] - plane) / shot.radius),
                "incoming_deg": float(contact[8]), "outgoing_deg": float(contact[9]),
                "incoming_speed_px_per_second": speed_in, "outgoing_speed_px_per_second": speed_out,
                "speed_ratio": speed_out / speed_in if speed_in else None,
                "normal_restitution": float(-(contact[6:8] @ NORMALS[index]) /
                                            (contact[4:6] @ NORMALS[index]))
                if contact[4:6] @ NORMALS[index] < 0 else None,
                "deflection_from_reflection_deg": float(contact[9] - contact[8]),
            }
            by_wall.setdefault((WALLS[index], ordinal), []).append(rows[shot.key, ordinal])
    if rows:
        save_diagnostics(directory / "wall-diagnostics.csv", rows)
    return [{"wall": wall, "ordinal": ordinal, "contacts": len(group),
             "median_plane_offset_ball_radii": float(np.median([r["plane_offset_ball_radii"] for r in group])),
             "power_readings": sum(r["power_percent"] is not None for r in group)}
            for (wall, ordinal), group in sorted(by_wall.items())]


def segment_and_spin_study(shots):
    # The label describes the selected cue-tip position, not measured rotation.
    # Fit a diagnostic angle model on each physical cushion and bounce order.
    cells = {(segment, ordinal): [] for segment in SEGMENTS for ordinal in range(1, 4)}
    for shot in shots:
        for ordinal, contact in enumerate(shot.contacts[:REPLAYED_CONTACTS], 1):
            if len(contact) == 11:
                cells[SEGMENTS[int(contact[10])], ordinal].append((shot, contact))

    result = []
    for (segment, ordinal), contacts in cells.items():
        labeled = [(shot, contact) for shot, contact in contacts if shot.spin_key]
        report = {"segment": segment, "ordinal": ordinal, "contacts": len(contacts),
                  "labeled_contacts": len(labeled), "angle_study": "waiting_for_labeled_sessions"}
        result.append(report)
        groups = np.array([shot.session for shot, _ in labeled])
        if len(labeled) < 24 or len(set(groups)) < 3:
            continue
        keys = np.array([shot.spin_key - 1 for shot, _ in labeled])
        lateral, vertical = keys % 3 - 1, keys // 3 - 1
        if all(shot.spin_tip is not None for shot, _ in labeled):
            lateral, vertical = np.array([shot.spin_tip[:2] for shot, _ in labeled]).T
            report["spin_features"] = "indicator_offsets"
        else:
            report["spin_features"] = "keypad_regions"
        if len(set(keys)) < 2:
            continue
        features = np.array([[1, c[8] / 90, s.power, np.linalg.norm(c[4:6]) / s.meta[2]]
                             for s, c in labeled])
        with_spin = np.column_stack((features, lateral, vertical))
        observed = np.array([c[9] for _, c in labeled])
        errors = [np.empty(len(observed)), np.empty(len(observed))]
        tested = True
        for train, test in GroupKFold(n_splits=3).split(features, groups=groups):
            if not set(keys[test]).issubset(keys[train]):
                tested = False
                break
            for matrix, error in zip((features, with_spin), errors):
                fitted = least_squares(lambda p: matrix[train] @ p - observed[train],
                                       np.zeros(matrix.shape[1]), loss="soft_l1", f_scale=2)
                error[test] = abs(observed[test] - matrix[test] @ fitted.x)
        if tested:
            report.update(angle_study="grouped_validation",
                          baseline_mae_deg=float(np.mean(errors[0])),
                          spin_mae_deg=float(np.mean(errors[1])))
    return result


def measurement_summary(directory, shots):
    rows = [launch_diagnostics(shot) for shot in shots]
    if rows:
        save_diagnostics(directory / "launch-diagnostics.csv", {row["shot"]: row for row in rows})
    wall = [r for r in rows if r["wall_contacts"]]
    charged = [r for r in rows if not r["wall_contacts"] and r["power_percent"] is not None]
    ambiguous = [r for r in rows if not r["wall_contacts"] and r["power_percent"] is None]
    gap = [r["launch_bracket_ms"] for r in rows if r["launch_bracket_ms"] is not None]
    intervals = np.concatenate([np.diff(s.points[:, 0]) for s in shots]) if shots else np.array([])
    usable_rows = [r for r in rows if r["cue_centers_consistent"]]
    usable_wall = [r for r in usable_rows if r["wall_contacts"]]
    return {
        "aim": {"all": angle_summary(rows), "wall_observed": angle_summary(wall),
                "power_read_no_wall": angle_summary(charged), "unconfirmed_launch": angle_summary(ambiguous)},
        "timing": {"median_track_sample_interval_ms": float(1000 * np.median(intervals)) if len(intervals) else None,
                   "launch_brackets": len(gap),
                   "median_launch_bracket_ms": float(np.median(gap)) if gap else None},
        "spin_sources": {source: sum(s.spin_source == source for s in shots)
                         for source in ("indicator", "manual", "unknown")},
        "walls": wall_measurements(directory, shots),
        "cushion_segments": segment_and_spin_study(
            [s for s in shots if s.cue_centers_consistent]),
        "power": {"readings": sum(r["power_percent"] is not None for r in rows),
                  "launch_speed_widths_per_second": power_study(usable_rows, shots, "early_speed_px_per_second"),
                  "stop_distance_no_wall_widths": power_study(
                      [r for r in usable_rows if not r["wall_contacts"]], shots, "complete_stop_path_px"),
                  "stop_distance_after_wall_widths": power_study(usable_wall, shots, "complete_stop_path_px"),
                  "deceleration_widths_per_second_squared": power_study(
                      usable_rows, shots, "deceleration_widths_per_second_squared", pixel_units=False)},
    }


def replay_contacts_summary(rows):
    result = []
    for ordinal in range(1, 4):
        contacts = [row for (_, i), row in rows.items() if i == ordinal]
        if not contacts:
            continue
        errors = [float(r["endpoint_error_px"]) for r in contacts if r["status"] == "matched"]
        result.append({"ordinal": ordinal, "contacts": len(contacts), "matched": len(errors),
                       "median_endpoint_error_px": float(np.median(errors)) if errors else None,
                       "p90_endpoint_error_px": float(np.quantile(errors, 0.9)) if errors else None})
    return result


def calibrate(directory, engine, shots, rejected):
    usable = [s for s in shots if s.cue_centers_consistent]
    bounces = [s for s in usable if s.contacts]
    report = {"schema": SCHEMA, "shots": len(shots), "invalid_files": rejected, "stages": [],
              "rebound_shots": sum(bool(s.contacts) for s in shots),
              "usable_rebound_shots": len(bounces),
              "suspect_cue_records": [s.key for s in shots if not s.cue_centers_consistent],
              "mean_absolute_aim_error_deg": float(np.mean([abs(s.meta[13]) for s in shots])) if shots else None,
              **measurement_summary(directory, shots)}
    if not shots:
        report["status"] = "waiting_for_shots"
        return report

    baseline = {}
    if bounces:
        with tempfile.TemporaryDirectory(dir=directory) as td:
            replay_path = Path(td) / "baseline.csv"
            write_replay(replay_path, bounces)
            baseline = replay(engine, replay_path)
        save_diagnostics(directory / "replay-baseline.csv", baseline)
    else:
        (directory / "replay-baseline.csv").unlink(missing_ok=True)
    report["replay_baseline"] = replay_contacts_summary(baseline)
    # Legacy sessions were collected under the centered-tip protocol. New
    # sessions may mix spin types, so only explicitly centered shots can fit
    # or validate the existing spin-free production profile.
    bounces = [s for s in bounces if s.spin_key in (None, 5)
               and (s.spin_tip is None or np.linalg.norm(s.spin_tip[:2]) <= 0.08)]
    report["centered_profile_rebound_shots"] = len(bounces)
    sessions = sorted({s.session for s in bounces})
    report["sessions"] = len(sessions)
    if len(sessions) < 5:
        report["status"] = "waiting_for_independent_sessions"
        report["drag"] = measure_drag(usable)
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
        "training": measure_drag([s for s in usable if s.session in sessions and
                                  s.session not in test_sessions and fits_layout(s)]),
        "holdout": measure_drag([s for s in usable if s.session in test_sessions and fits_layout(s)]),
    }
    if len(train) < 24 or len(test) < 10 or len({s.session for s in train}) < 3 or len({s.session for s in test}) < 2:
        report["status"] = "waiting_for_matching_layout_and_holdout"
        return report

    with tempfile.TemporaryDirectory(dir=directory) as td:
        test_path, candidate_path = (Path(td) / name for name in ("test.csv", "candidate.profile"))
        write_replay(test_path, test)
        train_reference = {(s.key, i): baseline[s.key, i] for s in train
                           for i in range(1, min(len(s.contacts), REPLAYED_CONTACTS) + 1)}
        reference = {(s.key, i): baseline[s.key, i] for s in test
                     for i in range(1, min(len(s.contacts), REPLAYED_CONTACTS) + 1)}
        save_diagnostics(directory / "holdout-baseline.csv", reference)
        offsets = fit_offsets(train, train_reference)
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


def summarize_frame_logs(directory):
    sessions = {}
    for path in sorted(directory.glob("sessions/*/timing/frames.csv")):
        count = analyzed = repeats = measured = over_budget = sequence_gaps = 0
        charge_frames = skipped_charge_frames = 0
        first_pts = last_pts = None
        first_analyzed_pts = last_analyzed_pts = None
        max_gap = max_analyzed_gap = 0
        previous_sequence = 0
        try:
            with path.open(newline="", encoding="ascii") as stream:
                reader = csv.DictReader(stream)
                logs_charge = "shot_power" in (reader.fieldnames or ())
                for row in reader:
                    pts, sequence = int(row["capture_pts_us"]), int(row["sequence"])
                    if sequence <= previous_sequence or (last_pts is not None and pts <= last_pts):
                        raise ValueError("nonmonotonic frame timing")
                    if first_pts is None:
                        first_pts = pts
                    if last_pts is not None:
                        max_gap = max(max_gap, pts - last_pts)
                    sequence_gaps += sequence - previous_sequence - 1
                    count += 1
                    repeats += int(row["same_pixels"])
                    if row.get("shot_power"):
                        charge_frames += 1
                        skipped_charge_frames += row.get("analyzed") == "0"
                    # Older logs contain analyzed rows only.
                    if row.get("analyzed", "1") == "1":
                        if first_analyzed_pts is None:
                            first_analyzed_pts = pts
                        if last_analyzed_pts is not None:
                            max_analyzed_gap = max(max_analyzed_gap, pts - last_analyzed_pts)
                        last_analyzed_pts = pts
                        analyzed += 1
                        measured += bool(row["cue_x_px"]) and bool(row["cue_y_px"])
                        over_budget += float(row["analysis_ms"]) > 1000 / 60
                    previous_sequence, last_pts = sequence, pts
        except (OSError, ValueError, KeyError, TypeError, csv.Error) as error:
            sessions[path.parents[1].name] = {"error": str(error)}
            continue
        sessions[path.parents[1].name] = {
            "logged_frames": count, "analyzed_frames": analyzed, "skipped_analysis_frames": count - analyzed,
            "identical_pixel_frames": repeats, "measured_cue_frames": measured,
            "charge_frames": charge_frames if logs_charge else None,
            "charge_on_skipped_frames": skipped_charge_frames if logs_charge else None,
            "source_pts_fps": (count - 1) * 1e6 / (last_pts - first_pts) if count > 1 else None,
            "analyzed_pts_fps": ((analyzed - 1) * 1e6 / (last_analyzed_pts - first_analyzed_pts)
                                 if analyzed > 1 else None),
            "largest_analyzed_pts_gap_ms": max_analyzed_gap / 1000 if analyzed > 1 else None,
            "largest_pts_gap_ms": max_gap / 1000 if count > 1 else None,
            "sequence_gaps": sequence_gaps, "frames_over_60fps_budget": over_budget,
        }
    return sessions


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
            readable = [cache[path] for path in paths if cache[path] is not None]
            # Only the owner's confirmed shots are fitted (the turn row).
            shots, excluded = owner_shots(readable)
            try:
                report = calibrate(directory, engine, shots, len(paths) - len(readable))
            except (OSError, ValueError, KeyError, subprocess.SubprocessError) as error:
                report = {"status": "validation_error", "error": str(error)[:1200]}
                previous = None
            report["not_owner_shots"] = excluded
            if not watch:
                report["frame_sessions"] = summarize_frame_logs(directory)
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
