"""Read the recorded shot CSVs (plato-live-v1) for offline physics fitting.

Mirrors tools/tests/ShotFile.h: walls 0..3 are left, right, top, bottom with
normals pointing into the table; a dial reading still under the fresh window
counts as the shot's tip.
"""

import os

import numpy as np

DIAL_FRESH_SECONDS = 0.40
WALL_NORMALS = {0: (1.0, 0.0), 1: (-1.0, 0.0), 2: (0.0, 1.0), 3: (0.0, -1.0)}
WALL_NAMES = {0: "left", 1: "right", 2: "top", 3: "bottom"}


def _numbers(fields):
    values = []
    for field in fields:
        try:
            values.append(float(field))
        except ValueError:
            values.append(float("nan"))
    return values


def read_shot(path):
    with open(path, encoding="utf-8") as handle:
        lines = handle.read().splitlines()
    if not lines or not lines[0].startswith("plato-live-v1"):
        return None
    shot = {"path": path, "power": None, "tip": None, "key": None, "source": "legacy",
            "dial_age": None, "stale_tip": None, "contacts": [], "points": [], "pockets": 0}
    for line in lines[1:]:
        fields = line.split(",")
        kind, v = fields[0], _numbers(fields[1:])
        if kind == "shot" and len(v) >= 13:
            shot["rect"] = v[0:4]
            shot["radius"] = v[4]
            shot["power"] = v[11] if v[11] >= 0 else None
            shot["launch"] = v[12]
        elif kind == "pocket":
            shot["pockets"] += 1
        elif kind == "contact" and len(v) >= 8:
            shot["contacts"].append({"t": v[0], "wall": int(v[1]), "impact": np.array(v[2:4]),
                                     "incoming": np.array(v[4:6]), "outgoing": np.array(v[6:8])})
        elif kind in ("point", "tail_point") and len(v) >= 3:
            shot["points"].append((v[0], v[1], v[2]))
        elif kind == "spin" and v:
            shot["key"] = int(v[0])
            shot["source"] = "unknown"
        elif kind == "spin_tip" and len(v) >= 2:
            shot["tip"] = np.array(v[0:2])
        elif kind == "spin_age" and v:
            shot["dial_age"] = v[0]
            if len(v) >= 3:
                shot["stale_tip"] = np.array(v[1:3])
    if shot["tip"] is None and shot["stale_tip"] is not None and shot["dial_age"] is not None \
            and 0.0 <= shot["dial_age"] <= DIAL_FRESH_SECONDS:
        shot["tip"] = shot["stale_tip"]
    if shot["tip"] is not None:
        shot["source"] = "dial"
    elif shot["key"]:
        shot["source"] = "keypad"
    shot["points"] = sorted(set(shot["points"]))
    if shot.get("radius", 0) <= 0 or len(shot["points"]) < 3 or shot["pockets"] != 6:
        return None
    return shot


def sessions(root):
    for session in sorted(os.listdir(root)):
        directory = os.path.join(root, session)
        if not os.path.isdir(directory):
            continue
        shots = []
        for name in sorted(os.listdir(directory), key=lambda n: (len(n), n)):
            stem, ext = os.path.splitext(name)
            if ext == ".csv" and stem.isdigit():
                shot = read_shot(os.path.join(directory, name))
                if shot:
                    shot["session"], shot["shot"] = session, stem
                    shots.append(shot)
        yield session, shots
