"""Fit a physical ball/cushion model to the recorded rebounds and compare it,
session by held-out session, with the built-in response.

    rebound_error_map <sessions> > contacts.csv
    python -I tools/tests/fit_cushion_physics.py live-calibration-data/sessions contacts.csv [planar|physics]

planar (the default) is the law a game engine would apply in the table plane:
the rail returns e of the normal speed (less e_speed per table height per
second of approach), and friction opposes the slip of the contact point
(tangential speed plus spin) with at most mu times the normal impulse, or the
fraction grip of the slip when that is smaller. Side spin starts at
tip_scale * dial x * launch speed, decays on the cloth and changes by
spin_transfer times each rail's friction impulse. Seven numbers for every
rail and every contact order. See tools/PhysicsAccuracy.md for the results.

physics is a 3D rigid-ball model:

  * The cue sets both from the dial tip: a hit b radii off center gives an
    angular speed of 2.5 b v0 / R about the matching axis.
  * On the cloth the contact point slides until it rolls; friction is a
    constant deceleration (slide) in the slip direction, which bends the path
    (swerve). Spin about the vertical axis decays at a constant rate (spin).
  * At a cushion the contact point lies above the center (sin_theta of the
    radius). The normal impulse returns a fraction e of the approach speed;
    friction (mu) opposes the slip of the contact point, and cannot exceed
    what stops the slip.

Its outgoing direction is measured the way the tracker does, by a straight
fit to the positions over the first samples after the contact, so a swerve
after the rail is part of the prediction. It fitted the recorded rebounds
worse than the planar law, and could not match direction and speed together.

Every model is scored against the built-in response
(ReboundCalibration::adjustDirection + applySideSpin) on the same contacts.
"""

import csv
import math
import sys

import numpy as np
from scipy.optimize import least_squares

sys.path.insert(0, __import__("os").path.dirname(__file__))
import shot_data  # noqa: E402

DOWN = np.array([0.0, 0.0, 1.0])  # Image x right, y down: z points into the table.
LEG_SECONDS = 0.19                # Samples the tracker fits after a contact.

# e falls with the approach speed: e - e_speed * normal speed (table heights/s).
NAMES = ["e", "mu", "sin_theta", "slide", "spin_decay", "tip_scale", "e_speed"]
START = [0.90, 0.20, 0.20, 1.0, 1.0, -0.7, 0.10]
LOWER = [0.30, 0.00, 0.00, 0.05, 0.0, -1.50, -0.5]
UPPER = [1.00, 0.80, 0.70, 30.0, 40.0, 1.50, 0.8]
# Weight of the measured speed ratio against the direction error: a ratio
# off by 0.05 counts like one degree.
SPEED_WEIGHT = 20.0


def h3(v):
    return np.array([v[0], v[1], 0.0])


def launch_speed(shot, scale):
    """Speed over the first samples after launch, table heights per second."""
    first_contact = shot["contacts"][0]["t"] if shot["contacts"] else math.inf
    pts = [p for p in shot["points"] if shot["launch"] <= p[0] < min(first_contact, shot["launch"] + 0.12)]
    if len(pts) < 3:
        return None
    t = np.array([p[0] for p in pts])
    xy = np.array([[p[1], p[2]] for p in pts]) / scale
    vx = np.polyfit(t, xy[:, 0], 1)[0]
    vy = np.polyfit(t, xy[:, 1], 1)[0]
    return math.hypot(vx, vy)


def build_contacts(root, baseline):
    """One record per measured contact with everything the model needs."""
    records = []
    for session, shots in shot_data.sessions(root):
        for shot in shots:
            if shot["source"] not in ("dial", "legacy") or not shot["contacts"]:
                continue
            scale = shot["rect"][3]
            v0 = launch_speed(shot, scale) or np.linalg.norm(shot["contacts"][0]["incoming"]) / scale
            tip = shot["tip"] if shot["tip"] is not None else np.zeros(2)
            chain = []
            for i, c in enumerate(shot["contacts"]):
                key = (session, shot["shot"], i + 1)
                if key not in baseline:
                    break
                n = np.array(shot_data.WALL_NORMALS[c["wall"]])
                nxt = shot["contacts"][i + 1]["t"] if i + 1 < len(shot["contacts"]) else math.inf
                leg = [p[0] - c["t"] for p in shot["points"] if c["t"] < p[0] <= min(nxt, c["t"] + LEG_SECONDS)]
                if len(leg) < 3:
                    # Older files keep no samples after the contact: use the
                    # tracker's usual window at 60 fps.
                    leg = list(np.arange(1, 10) / 60.0)
                chain.append({
                    "t": c["t"] - shot["launch"], "normal": n,
                    "incoming": c["incoming"] / scale, "observed": c["outgoing"] / np.linalg.norm(c["outgoing"]),
                    "out_speed": np.linalg.norm(c["outgoing"]) / scale,
                    "leg": np.array(leg), "base": baseline[key],
                })
            if chain:
                records.append({"session": session, "shot": shot["shot"], "source": shot["source"],
                                "tip": tip, "v0": v0, "R": shot["radius"] / scale,
                                "power": shot["power"], "contacts": chain})
    return records


def cushion(v, w, normal, R, e, mu, sin_theta, e_speed=0.0):
    """Impulsive rebound. v horizontal velocity (3D, z=0), w angular velocity."""
    cos_theta = math.sqrt(1.0 - sin_theta ** 2)
    toward = -h3(normal)                                 # From the center toward the rail.
    n = cos_theta * toward - sin_theta * DOWN            # Center to contact point, above center.
    r = R * n
    u = v + np.cross(w, r)
    approach = u @ n
    if approach <= 0:
        return v, w
    e = min(1.0, max(0.0, e - e_speed * approach))
    pn = (1.0 + e) * approach
    ut = u - (u @ n) * n
    slip = np.linalg.norm(ut)
    p = -pn * n
    if slip > 1e-9:
        p = p - min(mu * pn, 2.0 / 7.0 * slip) * ut / slip
    v2 = v + p
    w2 = w + np.cross(r, p) / (0.4 * R * R)
    v2[2] = 0.0                                          # The table takes the vertical part.
    return v2, w2


def slide_positions(v, w, R, slide, times):
    """Positions on the cloth after the rail: sliding friction until rolling."""
    u = v + np.cross(w, R * DOWN)
    u[2] = 0.0
    slip = np.linalg.norm(u)
    out = []
    if slip < 1e-9 or slide <= 0:
        return np.array([v[:2] * t for t in times])
    direction = u / slip
    t_roll = 2.0 * slip / (7.0 * slide)
    v_roll = v - slide * t_roll * direction
    for t in times:
        ts = min(t, t_roll)
        pos = v * ts - 0.5 * slide * ts * ts * direction
        if t > t_roll:
            pos = pos + v_roll * (t - t_roll)
        out.append(pos[:2])
    return np.array(out)


def line_velocity(points, times):
    vx = np.polyfit(times, points[:, 0], 1)[0]
    vy = np.polyfit(times, points[:, 1], 1)[0]
    return np.array([vx, vy])


def line_direction(points, times):
    d = line_velocity(points, times)
    return d / np.linalg.norm(d)


def signed_angle(a, b):
    """Angle from b to a, degrees."""
    return math.degrees(math.atan2(b[0] * a[1] - b[1] * a[0], a @ b))


def simulate(shot, params, spin_scale=1.0):
    """Predicted outgoing direction for every contact, using each measured
    incoming velocity and carrying the slip and the vertical spin forward."""
    e, mu, sin_theta, slide, spin_decay, tip_scale, e_speed = params
    R, v0 = shot["R"], shot["v0"]
    side = 2.5 * tip_scale * shot["tip"][0] * spin_scale * v0 / R
    follow = 2.5 * tip_scale * shot["tip"][1] * v0 / R
    # At the cue: slip of the cloth contact relative to rolling, along the shot.
    slip0 = v0 * (1.0 - follow * R / v0) if v0 > 0 else 0.0
    slip_dir = None
    slip = abs(slip0)
    slip_sign = 1.0 if slip0 >= 0 else -1.0
    spin = side          # About the downward axis.
    last_t = 0.0
    out = []
    for c in shot["contacts"]:
        dt = c["t"] - last_t
        v = h3(c["incoming"])
        speed = np.linalg.norm(v)
        heading = v / speed
        # Remaining cloth slip: decays at 3.5 slide; carried along the heading
        # at the cue, as a vector after a rail.
        slip = max(0.0, slip - 3.5 * slide * dt)
        if slip_dir is None:
            u = heading * slip * slip_sign
        else:
            u = slip_dir * slip
        spin = math.copysign(max(0.0, abs(spin) - spin_decay * dt / R), spin)
        # Angular velocity that gives this slip at the cloth: v + w x (R z) = u.
        w_h = np.cross(v - u, DOWN) / R
        w = w_h + spin * DOWN
        v2, w2 = cushion(v, w, c["normal"], R, e, mu, sin_theta, e_speed)
        pos = slide_positions(v2, w2, R, slide, c["leg"])
        out.append(line_velocity(pos, c["leg"]))
        u2 = v2 + np.cross(w2, R * DOWN)
        u2[2] = 0.0
        slip = np.linalg.norm(u2)
        slip_dir = u2 / slip if slip > 1e-9 else np.zeros(3)
        spin = w2 @ DOWN
        last_t = c["t"]
    return out


# Planar cushion law, as a game engine would apply it: the rail returns e of
# the normal speed; friction at the rail opposes the slip of the contact point
# (tangential speed plus spin times radius) and at most removes the fraction
# grip of it, or mu times the normal impulse when that is smaller.
NAMES_2D = ["e", "mu", "grip", "spin_decay", "tip_scale", "e_speed", "spin_transfer"]
START_2D = [0.85, 0.20, 0.40, 0.5, -0.6, 0.05, 2.5]
LOWER_2D = [0.30, 0.00, 0.00, 0.0, -3.0, -0.5, 0.0]
UPPER_2D = [1.00, 2.00, 1.00, 40.0, 3.0, 0.8, 10.0]


def simulate_2d(shot, params, spin_scale=1.0):
    e0, mu, grip, spin_decay, tip_scale, e_speed, transfer = params
    R, v0 = shot["R"], shot["v0"]
    spin = tip_scale * shot["tip"][0] * spin_scale * v0      # Spin times radius, table heights/s.
    last_t = 0.0
    out = []
    for c in shot["contacts"]:
        spin = math.copysign(max(0.0, abs(spin) - spin_decay * (c["t"] - last_t)), spin)
        n = c["normal"]
        t_dir = np.array([n[1], -n[0]])
        v = c["incoming"]
        vn, vt = -(v @ n), v @ t_dir
        e = min(1.0, max(0.0, e0 - e_speed * vn))
        slip = vt + spin
        j = -math.copysign(min(mu * (1.0 + e) * vn, grip * abs(slip)), slip)
        vt2 = vt + j
        spin += transfer * j
        out.append(n * (e * vn) + t_dir * vt2)
        last_t = c["t"]
    return out


def rotate(v, degrees):
    a = math.radians(degrees)
    return np.array([v[0] * math.cos(a) - v[1] * math.sin(a), v[0] * math.sin(a) + v[1] * math.cos(a)])


def errors(shots, params, model):
    rows = []
    for shot in shots:
        phys = simulate_2d(shot, params) if model == "planar" else simulate(shot, params)
        plain = simulate(shot, params, spin_scale=0.0) if model == "hybrid" else None
        for i, c in enumerate(shot["contacts"]):
            if model == "current":
                err = c["base"]["current"]
            elif model in ("physics", "planar"):
                err = signed_angle(phys[i][:2], c["observed"])
            else:
                turned = rotate(c["base"]["plain"], signed_angle(phys[i][:2], plain[i][:2]))
                err = signed_angle(turned, c["observed"])
            rows.append((shot, i, err))
    return rows


def speed_errors(shots, params, model="physics"):
    """Predicted minus measured outgoing/incoming speed ratio, per contact."""
    rows = []
    for shot in shots:
        for c, v in zip(shot["contacts"], simulate_2d(shot, params) if model == "planar" else simulate(shot, params)):
            incoming = np.linalg.norm(c["incoming"])
            rows.append((shot, np.linalg.norm(v) / incoming - c["out_speed"] / incoming))
    return rows


def fit(shots, model, start=None, use_speed=True):
    planar = model == "planar"
    start = start if start is not None else (START_2D if planar else START)
    bounds = (LOWER_2D, UPPER_2D) if planar else (LOWER, UPPER)

    def residuals(p):
        angles = [err for _, _, err in errors(shots, p, model)]
        speeds = [SPEED_WEIGHT * err for _, err in speed_errors(shots, p, model)] if use_speed else []
        return np.array(angles + speeds)
    result = least_squares(residuals, start, bounds=bounds, loss="soft_l1", f_scale=2.0)
    return result.x


def summarize(label, errs):
    a = np.abs(np.array(errs)) if errs else np.array([np.nan])
    return f"{label:<10} n={len(errs):4d} mean {a.mean():5.2f}  median {np.median(a):5.2f}  p90 {np.percentile(a, 90):5.2f}"


def main():
    root, contacts_csv = sys.argv[1], sys.argv[2]
    model = sys.argv[3] if len(sys.argv) > 3 else "planar"
    baseline = {}
    with open(contacts_csv, newline="", encoding="utf-8") as handle:
        for r in csv.DictReader(handle):
            baseline[(r["session"], r["shot"], int(r["contact"]))] = {
                "current": float(r["signed_error_spin_deg"]),
                "plain": np.array([float(r["plain_x"]), float(r["plain_y"])]),
            }
    shots = build_contacts(root, baseline)
    sessions = sorted({s["session"] for s in shots})
    print(f"{len(shots)} shots, {sum(len(s['contacts']) for s in shots)} contacts, {len(sessions)} sessions")
    names = NAMES_2D if model == "planar" else NAMES

    full = fit(shots, model, use_speed=False)
    print("fit on all sessions:", ", ".join(f"{n}={v:.4f}" for n, v in zip(names, full)))

    # Leave one session out: fit on the others, score the held-out one. The
    # built-in response was fitted on all of these sessions, so it is scored
    # in-sample; the comparison favors it.
    held = {"current": [], model: []}
    better = worse = 0
    for session in sessions:
        train = [s for s in shots if s["session"] != session]
        test = [s for s in shots if s["session"] == session]
        params = fit(train, model, full, use_speed=False)
        means = {}
        for name in held:
            rows = errors(test, params, name)
            held[name].extend((s["source"], i, s["power"], err) for s, i, err in rows)
            means[name] = np.mean(np.abs([r[2] for r in rows]))
        better += means[model] < means["current"] - 0.01
        worse += means[model] > means["current"] + 0.01
        print(f"{session[:16]}  n={len(test):3d}  current {means['current']:.2f}  {model} {means[model]:.2f}", flush=True)
    print(f"held-out sessions: {model} better on {better}, worse on {worse}, of {len(sessions)}")

    for source in ("legacy", "dial"):
        for order in (0, 1, 2):
            print(f"\n{source} contact {order + 1}")
            for name, rows in held.items():
                print("  " + summarize(name, [err for src, i, _, err in rows if src == source and min(i, 2) == order]))
    print("\nall known-tip contacts")
    for name, rows in held.items():
        print("  " + summarize(name, [err for *_, err in rows]))


if __name__ == "__main__":
    main()
