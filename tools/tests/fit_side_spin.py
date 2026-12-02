"""Refit the side-spin response on recorded contacts with session cross-validation.

    rebound_error_map <sessions> > contacts.csv
    python tools/tests/fit_side_spin.py contacts.csv

Only contacts with a dial reading are used. Each candidate model is fitted on
all spin sessions but one and scored on the held-out session, in turn, so a
model is preferred only if it predicts sessions it has not seen. The model
reproduces ReboundCalibration::applySideSpin, applied to the built-in
spin-free prediction.
"""

import csv
import math
import sys

import numpy as np
from scipy.optimize import minimize

CENTER_NOISE = 0.025


def load(path):
    rows = []
    with open(path, newline="", encoding="utf-8") as handle:
        for r in csv.DictReader(handle):
            if r["spin_source"] != "dial" or abs(float(r["side_spin"])) <= CENTER_NOISE:
                continue
            rows.append({
                "session": r["session"], "shot": r["shot"], "contact": int(r["contact"]),
                "wall": r["wall"], "spin": float(r["side_spin"]), "in": float(r["in_deg"]),
                "n": np.array([float(r["normal_x"]), float(r["normal_y"])]),
                "p": np.array([float(r["plain_x"]), float(r["plain_y"])]),
                "o": np.array([float(r["observed_x"]), float(r["observed_y"])]),
            })
    return rows


def weight(angle, low, high, fade=2.0):
    return min(max(min(angle - low, high - angle) / fade, 0.0), 1.0)


def predict(row, params, model):
    n, p, spin = row["n"], row["p"], row["spin"]
    prior = row["contact"] - 1
    side_rail = n[1] == 0.0
    angle = math.degrees(math.atan2(abs(p[1]), abs(p[0])))
    tangent = np.array([n[1], -n[0]])
    if model == "current":
        gain = 0.42 * 0.83 ** prior
        if prior == 0 and side_rail:
            gain += weight(angle, 0.0, 51.75) * (0.466 - 0.42)
    elif model == "retention":
        base, retention = params
        gain = base * retention ** prior
        if prior == 0 and side_rail:
            gain += weight(angle, 0.0, 51.75) * (0.466 - base)
    elif model == "per_contact":
        end_first, side_first, second, third = params
        gain = [end_first if not side_rail else side_first, second, third][min(prior, 2)]
    elif model == "per_contact_angle":
        # Gains per contact order, with a linear change in the outgoing angle.
        end_first, side_first, second, third, slope = params
        gain = [end_first if not side_rail else side_first, second, third][min(prior, 2)]
        gain *= max(0.0, 1.0 + slope * (angle - 30.0) / 30.0)
    elif model == "later_angle":
        # Keep the first contact. Later contacts: gain per order, linear in
        # the spin-free outgoing angle from the normal.
        second, second_slope, third, third_slope = params
        outgoing = math.degrees(math.atan2(abs(p @ tangent), abs(p @ n)))
        if prior == 0:
            gain = 0.42
            if side_rail:
                gain += weight(angle, 0.0, 51.75) * (0.466 - 0.42)
        else:
            a, b = (second, second_slope) if prior == 1 else (third, third_slope)
            gain = max(0.0, a + b * (outgoing - 30.0) / 30.0)
    elif model in ("second_angle", "second_top"):
        # check_first_third, with the second-contact gain falling linearly with
        # the spin-free outgoing angle (second_angle), or a separate gain for
        # the top rail (second_top).
        if model == "second_angle":
            check_first, second, second_slope, third_running, third_check = params
        else:
            check_first, second, second_top, third_running, third_check = params
        widens = (p @ tangent) * spin * (p @ n) > 0.0
        slope = abs(p @ tangent) / abs(p @ n)
        blend = min(slope / math.tan(math.radians(5.0)), 1.0)
        outgoing = math.degrees(math.atan(slope))
        if prior == 0:
            gain = 0.42
            if side_rail:
                gain += weight(angle, 0.0, 51.75) * (0.466 - 0.42)
            if not widens:
                gain *= 1.0 + blend * (check_first - 1.0)
        elif prior == 1:
            if model == "second_angle":
                gain = max(0.0, second + second_slope * max(0.0, outgoing - 30.0) / 10.0)
            else:
                gain = second_top if n[1] > 0 else second
        else:
            gain = third_running + (0.0 if widens else blend * (third_check - third_running))
    elif model == "check_first_third":
        # As check_first, with separate running and check gains at the third
        # and later contacts.
        check_first, second, third_running, third_check = params
        widens = (p @ tangent) * spin * (p @ n) > 0.0
        slope = abs(p @ tangent) / abs(p @ n)
        blend = min(slope / math.tan(math.radians(5.0)), 1.0)
        if prior == 0:
            gain = 0.42
            if side_rail:
                gain += weight(angle, 0.0, 51.75) * (0.466 - 0.42)
            if not widens:
                gain *= 1.0 + blend * (check_first - 1.0)
        elif prior == 1:
            gain = second
        else:
            gain = third_running + (0.0 if widens else blend * (third_check - third_running))
    elif model in ("check_first", "check_all"):
        # Running spin (it widens the rebound) keeps the current first-contact
        # gain. Check spin (it narrows it) is scaled separately. Later
        # contacts use one gain per order.
        if model == "check_first":
            check_first, second, third = params
            check_later = 1.0
        else:
            check_first, check_later, second, third = params
        widens = (p @ tangent) * spin * (p @ n) > 0.0
        # Near a perpendicular rebound there is no motion along the rail to
        # oppose the spin. Blend in the check scale over the first 5 degrees.
        slope = abs(p @ tangent) / abs(p @ n)
        blend = min(slope / math.tan(math.radians(5.0)), 1.0)
        if prior == 0:
            gain = 0.42
            if side_rail:
                gain += weight(angle, 0.0, 51.75) * (0.466 - 0.42)
            if not widens:
                gain *= 1.0 + blend * (check_first - 1.0)
        else:
            gain = second if prior == 1 else third
            if not widens:
                gain *= 1.0 + blend * (check_later - 1.0)
    else:
        raise ValueError(model)
    effect = min(max((abs(spin) - CENTER_NOISE) / (0.08 - CENTER_NOISE), 0.0), 1.0)
    out = p + tangent * (p @ n) * gain * max(-1.0, min(1.0, spin)) * effect
    return out / np.linalg.norm(out)


def error(row, params, model):
    q = predict(row, params, model)
    o = row["o"]
    return math.degrees(math.atan2(q[0] * o[1] - q[1] * o[0], q @ o))


def mean_abs(rows, params, model):
    return float(np.mean([abs(error(r, params, model)) for r in rows]))


START = {
    "retention": [0.42, 0.83],
    "per_contact": [0.42, 0.466, 0.42 * 0.83, 0.42 * 0.83 ** 2],
    "per_contact_angle": [0.42, 0.466, 0.42 * 0.83, 0.42 * 0.83 ** 2, 0.0],
    "later_angle": [0.42 * 0.83, 0.0, 0.42 * 0.83 ** 2, 0.0],
    "check_first": [1.0, 0.42 * 0.83, 0.42 * 0.83 ** 2],
    "check_all": [1.0, 1.0, 0.42 * 0.83, 0.42 * 0.83 ** 2],
    "check_first_third": [0.3353, 0.3894, 0.2393, 0.2393],
    "second_angle": [0.3353, 0.3894, 0.0, 0.1498, 0.2751],
    "second_top": [0.3353, 0.3894, 0.3894, 0.1498, 0.2751],
}


def fit(rows, model):
    result = minimize(lambda x: mean_abs(rows, x, model), START[model], method="Nelder-Mead",
                      options={"xatol": 1e-4, "fatol": 1e-4, "maxiter": 4000})
    return result.x


def main(path):
    rows = load(path)
    sessions = sorted({r["session"] for r in rows})
    print(f"{len(rows)} dial-read spin contacts in {len(sessions)} sessions")
    for s in sessions:
        print(f"  {s[:16]}: {sum(r['session'] == s for r in rows)}")

    print("\nmodel               in-sample   held-out (mean over sessions)   per held-out session")
    current = [abs(error(r, None, "current")) for r in rows]
    print(f"{'current':<19} {np.mean(current):9.3f}")
    for model in START:
        fitted = fit(rows, model)
        held = []
        per_session = []
        for s in sessions:
            train = [r for r in rows if r["session"] != s]
            test = [r for r in rows if r["session"] == s]
            params = fit(train, model)
            errors = [abs(error(r, params, model)) for r in test]
            base = [abs(error(r, None, "current")) for r in test]
            held += errors
            per_session.append(f"{np.mean(errors) - np.mean(base):+.2f}")
        print(f"{model:<19} {mean_abs(rows, fitted, model):9.3f}   {np.mean(held):9.3f}"
              f"                     {' '.join(per_session)}")
        print(f"{'':<19} params {np.round(fitted, 4).tolist()}")

    print("\nheld-out change per session is fitted model minus current (negative is better)")


if __name__ == "__main__":
    main(sys.argv[1])
