"""One folder per match (MatchLogs/قيم-NNNN), and analysis of the new ones.

    python -I tools/match_logs.py archive [--data live-calibration-data] [--out MatchLogs]
                                          [--recordings recordings] [--engine x64/Release/PlatoVision.exe]
    python -I tools/match_logs.py analyse [--out MatchLogs]

archive reads every session that has matches.csv (written by PlatoVision since
2026-12-04) and is not yet in a match folder. A live session is split at its N
boundaries; the replay of the same recording (sessions, unused-replays or
superseded) is split at the same capture times, since both runs share the
recording's clock. Each match gets a folder with the live and replay logs in
their own formats, the object-ball tracks of the recording when
live-calibration-data/tracks/<recording>.csv exists, the calibration report,
a hard link to the video, an Arabic summary and a ZIP of everything but the
video. Nothing in live-calibration-data is changed.
"""
import argparse
import hashlib
import json
import math
import os
import re
import shutil
import subprocess
import sys
import zipfile
from dataclasses import dataclass, field
from datetime import datetime, timedelta
from pathlib import Path

FORMAT = "matchlogs-v1"
PREFIX = "قيم-"
SUMMARY = "ملخص-القيم.txt"
LIVE = "مباشر"
REPLAY = "إعادة"
TRACKS = "مسارات"
CALIBRATION = "معايرة"
VIDEO = "الفيديو"
UNKNOWN = "غير معروف"
FULL, PARTIAL, FAILED, PENDING = "مقاسة بالكامل", "مقاسة جزئيًا", "تعذّر قياسها", "قيد الاكتمال"
STATUSES = (FULL, PARTIAL, FAILED, PENDING)
WALL_NAMES = {0: "يسار", 1: "يمين", 2: "أعلى", 3: "أسفل"}
# Where sessions live, in the order a replay is preferred.
LOCATIONS = ("sessions", "unused-replays", "superseded")
# Live and replay launch times of the same shot: identical on 164 shots of
# 8 games (largest difference 9 ms, 2026-12-04).
LINK_TOLERANCE = 0.10
COMPLETE_ENDS = {"user", "replay-finished"}
END_REASONS = {
    None: "أُغلق البرنامج قبل حفظ نهاية المباراة",
    "stream-lost": "انقطع البث من الجوال",
    "stream-ended": "توقف البث قبل إغلاق البرنامج",
    "analysis-failed": "توقف التحليل بخطأ",
    "replay-failed": "فشلت الإعادة قبل نهاية التسجيل",
    "unknown": "لم يُسجَّل سبب الإغلاق",
}
GLOSSES = [
    ("not recorded; the cue moved without a guide line confirmed at rest",
     "تحركت البيضاء بلا خط تصويب مؤكد وهي ساكنة (متوقع في دور الخصم)"),
    ("not recorded; the aim was confirmed more than 0.38 s before the motion",
     "أُكّد خط التصويب قبل الحركة بأكثر من 0.38 ث ولم يُقرأ شريط القوة ولا مؤشر السبين (متوقع في دور الخصم)"),
    ("not recorded; the launch path passes near", "مسار الانطلاق يمر قرب {rest}"),
    ("not recorded; no aim was confirmed at rest before the motion", "لم يُؤكَّد خط تصويب والبيضاء ساكنة قبل الحركة"),
    ("not saved; fewer than three track samples", "أقل من ثلاث عينات تتبع{rest}"),
    ("not saved; the shot file could not be written", "تعذّرت كتابة ملف الضربة"),
    ("not saved;", "لم تُحفظ: {rest}"),
    ("recorded; outcome not found", "سُجّلت الحركة ولم يُعثر على نتيجة الضربة"),
]
STAGE_REASONS = {
    "incomplete C++ validation replay": "لم تكتمل إعادة التحقق في البرنامج لكل الضربات",
    "previously matched wall lost": "ضربة كان جدارها مطابقًا فقدت المطابقة",
    "accumulated endpoint error increased":
        "الشرط: ألا يزيد متوسط خطأ نقطة النهاية أكثر من 0.03 نصف قطر، وألا يزيد المئين 90 لخطأ التصويب "
        "المكتشف أكثر من 0.03 (عند 10 تماسات أو أكثر)",
    "independent bounce observations missing": "الشرط: 10 ارتدادات مستقلة على الأقل لهذا الجدار",
    "rebound angle did not improve on holdout": "الشرط: أن تتحسن زاوية الارتداد على جلسات الاختبار المنفصلة",
    "power range not confirmed on holdout": "الشرط: جلستان على الأقل وتحسّن في كل نصف من مدى القوة",
    "independent wall observations missing": "الشرط: 10 ملاحظات مستقلة على الأقل لهذا الجدار",
    "wall geometry did not improve on holdout": "الشرط: أن تتحسن هندسة الجدار على جلسات الاختبار المنفصلة",
    "geometry correction did not improve replay endpoints": "الشرط: أن يحسّن تصحيح الهندسة نقاط النهاية في الإعادة",
}


# The fixed phrases of the reasons LivePhysicsCalibrator.cpp writes, so the
# summary reads in Arabic; numbers are kept.
ROWS = {"top": "العلوي", "middle": "الأوسط", "bottom": "السفلي"}
SIDES = {"left": "الأيسر", "right": "الأيمن"}
PHRASES = [
    (r"the (top|middle|bottom)-(left|right) pocket \(([\d.]+) ball radii from the path; limit ([\d.]+)\)",
     lambda m: f"الجيب {ROWS[m[1]]} {SIDES[m[2]]} ({m[3]} نصف قطر من المسار؛ الحد {m[4]})"),
    (r"contact (\d+): ", lambda m: f"التماس {m[1]}: "),
    (r"no cushion contact", "لا تماس مع حافة"),
    (r"the track is shorter than four ball radii", "المسار أقصر من أربعة أنصاف أقطار"),
    (r"the leg is shorter than four ball radii", "الضلع أقصر من أربعة أنصاف أقطار"),
    (r"the track passes near ", "المسار يمر قرب "),
    (r"the leg passes near ", "الضلع يمر قرب "),
    (r"the track is not straight", "المسار ليس مستقيمًا"),
    (r"the incoming direction differs from the leg by ([\d.]+) degrees \(limit 3\)",
     lambda m: f"اتجاه الدخول يختلف عن الضلع بـ {m[1]}° (الحد 3)"),
    (r"the track bends ([\d.]+) ball radii off the straight leg \(limit 0.35\)",
     lambda m: f"المسار ينحني {m[1]} نصف قطر عن الضلع المستقيم (الحد 0.35)"),
    (r"only (\d+) samples on the leg \(at least 3\)", lambda m: f"{m[1]} عينات فقط على الضلع (الحد الأدنى 3)"),
    (r"the cue reached ", "وصلت البيضاء إلى "),
    (r"the table layout changed", "تغيّر موضع الطاولة"),
    (r"an object ball", "كرة مستهدفة"),
    (r"an obstacle", "عائق"),
    (r"; ", "؛ "),
]


def arabic_phrases(text):
    for pattern, replacement in PHRASES:
        text = re.sub(pattern, replacement, text)
    return text


def gloss(text):
    for prefix, arabic in GLOSSES:
        if text.startswith(prefix):
            return arabic.replace("{rest}", arabic_phrases(text[len(prefix):].strip()))
    return text


def number(value):
    value = value.strip()
    return float(value) if value else None


@dataclass
class Mark:
    time: float
    local: str
    event: str
    detail: str


@dataclass
class Motion:
    id: int
    start: float
    end: float
    radius: float
    aim: float
    aim_age: float
    power: float
    spin_x: float
    spin_y: float
    spin_source: str
    dial_age: float
    predicted_age: float
    outcome: str
    predicted: list = field(default_factory=list)
    # Every row of the drawn line: `predicted`, and where the line bends and
    # the cue ball's way on after the ball ("after").
    drawn: list = field(default_factory=list)
    walls: list = field(default_factory=list)
    points: list = field(default_factory=list)
    # Whose turn the "دورك" badge settled in the second before the motion:
    # "mine", "other", "unsettled", or None in a log written before the turn
    # was read.
    turn: str | None = None

    @property
    def saved(self):
        parts = self.outcome.split()
        return int(parts[1]) if len(parts) == 2 and parts[0] == "saved" and parts[1].isdigit() else None


@dataclass
class Session:
    id: str
    dir: Path
    location: str
    kind: str
    recording: str
    marks: list
    shots: dict
    contacts: dict
    motions: list
    events: list


@dataclass
class MatchRange:
    start_s: float
    end_s: float
    start_local: str
    end_local: str
    complete: bool
    reason: str
    # Rows at or after slice_from and before slice_to belong to the match.
    slice_from: float = -math.inf
    slice_to: float = math.inf

    def holds(self, t):
        return self.slice_from <= t < self.slice_to


def read_motions(path):
    return parse_motions(path.read_text(encoding="utf-8")) if path.exists() else []


def read_session(path, location="sessions"):
    """The session at `path`, or None when it has no matches.csv (older sessions)."""
    marks_file = path / "matches.csv"
    if not marks_file.exists():
        return None
    marks = []
    for line in marks_file.read_text(encoding="utf-8").splitlines()[1:]:
        f = line.split(",", 3)
        if len(f) == 4:
            marks.append(Mark(float(f[0]), f[1], f[2], f[3]))
    start = next((m for m in marks if m.event == "start"), None)
    if start is None:
        return None
    kind, _, recording = start.detail.partition(" recording=")
    shots, contacts = {}, {}
    for shot_file in path.glob("*.csv"):
        if not shot_file.stem.isdigit():
            continue
        lines = shot_file.read_text(encoding="utf-8").splitlines()
        if len(lines) > 1 and lines[1].startswith("shot,"):
            shots[int(shot_file.stem)] = float(lines[1].split(",")[13])
            contacts[int(shot_file.stem)] = sum(line.startswith("contact,") for line in lines)
    events = []
    events_file = path / "events.csv"
    if events_file.exists():
        for line in events_file.read_text(encoding="utf-8").splitlines()[1:]:
            t, _, text = line.partition(",")
            events.append((float(t), text))
    return Session(path.name, path, location, kind, recording or None, marks, shots, contacts,
                   read_motions(path / "motions.csv"), events)


def find_sessions(data):
    found = []
    for location in LOCATIONS:
        folder = data / location
        if not folder.is_dir():
            continue
        for path in sorted(folder.iterdir()):
            if path.is_dir():
                session = read_session(path, location)
                if session:
                    found.append(session)
    return found


def shifted_local(local, seconds):
    try:
        return (datetime.fromisoformat(local) + timedelta(seconds=seconds)).isoformat(timespec="seconds")
    except ValueError:
        return local


def last_time(session):
    times = [m.time for m in session.marks] + [m.end for m in session.motions] + [t for t, _ in session.events]
    times += list(session.shots.values())
    return max(times)


def split_matches(session):
    """The matches of one session: cut at each N boundary, the last one ends at the end mark."""
    start = next(m for m in session.marks if m.event == "start")
    cuts = [start] + [m for m in session.marks if m.event == "boundary"]
    end = next((m for m in session.marks if m.event == "end"), None)
    ranges = []
    for i, cut in enumerate(cuts):
        slice_from = -math.inf if i == 0 else cut.time
        if i + 1 < len(cuts):
            following = cuts[i + 1]
            ranges.append(MatchRange(cut.time, following.time, cut.local, following.local, True, "",
                                     slice_from, following.time))
        elif end:
            complete = end.detail in COMPLETE_ENDS
            ranges.append(MatchRange(cut.time, end.time, cut.local, end.local, complete,
                                     "" if complete else END_REASONS.get(end.detail, end.detail), slice_from))
        else:
            finish = last_time(session)
            ranges.append(MatchRange(cut.time, finish, cut.local,
                                     shifted_local(cut.local, finish - cut.time) + " تقريبًا", False,
                                     END_REASONS[None], slice_from))
    return ranges


def link_shots(live, replay, tolerance=LINK_TOLERANCE):
    """Pairs (live number, replay number, launch time) by launch time; None where one run lacks the shot."""
    pairs, used = [], set()
    for n, t in sorted(live.items(), key=lambda item: item[1]):
        candidates = [(abs(t - rt), rn) for rn, rt in replay.items() if rn not in used and abs(t - rt) <= tolerance]
        if candidates:
            rn = min(candidates)[1]
            used.add(rn)
            pairs.append((n, rn, t))
        else:
            pairs.append((n, None, t))
    pairs += [(None, rn, rt) for rn, rt in replay.items() if rn not in used]
    return sorted(pairs, key=lambda p: p[2])


def content_hash(files):
    """SHA-256 over relative paths and bytes, without match.json and the video."""
    digest = hashlib.sha256()
    for rel in sorted(files):
        name = rel.rsplit("/", 1)[-1]
        if name == "match.json" or name.startswith(VIDEO + "."):
            continue
        data = files[rel]
        digest.update(rel.encode("utf-8") + b"\0" + str(len(data)).encode() + b"\0" + data)
    return digest.hexdigest()


def folder_files(folder):
    """The logs of a match folder by relative path; the video is never read."""
    return {p.relative_to(folder).as_posix(): p.read_bytes() for p in sorted(folder.rglob("*"))
            if p.is_file() and not p.name.startswith(VIDEO + ".")}


def match_number(name):
    stem = name.split(".")[0]
    if stem.startswith(PREFIX) and stem[len(PREFIX):].isdigit():
        return int(stem[len(PREFIX):])
    return None


def next_number(out):
    numbers = [match_number(p.name.lstrip(".")) for p in out.iterdir()] if out.is_dir() else []
    return max([n for n in numbers if n] + [0]) + 1


def existing_matches(out):
    """match.json of every match, from its folder or, without one, from its ZIP."""
    found = {}
    if not out.is_dir():
        return found
    for path in sorted(out.iterdir()):
        n = match_number(path.name)
        if n is None or path.name.startswith("."):
            continue
        if path.is_dir() and (path / "match.json").exists():
            found[n] = json.loads((path / "match.json").read_text(encoding="utf-8"))
        elif path.suffix == ".zip" and n not in found:
            with zipfile.ZipFile(path) as archive:
                name = f"{PREFIX}{n:04d}/match.json"
                if name in archive.namelist():
                    found[n] = json.loads(archive.read(name).decode("utf-8"))
    return found


def write_slice(source, target, keep, header_lines=1):
    if not source.exists():
        return
    lines = source.read_text(encoding="utf-8").splitlines()
    target.parent.mkdir(parents=True, exist_ok=True)
    kept = lines[:header_lines] + [line for line in lines[header_lines:] if keep(line)]
    target.write_text("\n".join(kept) + "\n", encoding="utf-8")


def copy_session(session, target, rng):
    target.mkdir(parents=True, exist_ok=True)
    for n, launch in session.shots.items():
        if rng.holds(launch):
            shutil.copy2(session.dir / f"{n}.csv", target / f"{n}.csv")
    first = lambda line: float(line.split(",", 1)[0])  # noqa: E731
    write_slice(session.dir / "events.csv", target / "events.csv", lambda line: rng.holds(first(line)))
    write_slice(session.dir / "matches.csv", target / "matches.csv",
                lambda line: rng.slice_from <= first(line) <= rng.slice_to)
    ids = {str(m.id) for m in session.motions if rng.holds(m.start)}
    write_slice(session.dir / "motions.csv", target / "motions.csv", lambda line: line.split(",")[1] in ids)
    write_slice(session.dir / "timing" / "frames.csv", target / "timing" / "frames.csv",
                lambda line: rng.holds(int(line.split(",")[1]) / 1e6))


def slice_tracks(source, target, rng):
    """track_export rows of the shots launched inside the match."""
    lines = source.read_text(encoding="utf-8").splitlines()
    shots = set()
    for line in lines:
        f = line.split(",")
        if f[0] == "shot" and len(f) > 2:
            try:
                if rng.holds(float(f[2])):
                    shots.add(f[1])
            except ValueError:
                pass
    kept = [line for line in lines if line.split(",")[0] not in ("shot", "ball", "pos", "end") or
            (len(line.split(",")) > 1 and line.split(",")[1] in shots)]
    target.parent.mkdir(parents=True, exist_ok=True)
    target.write_text("\n".join(kept) + "\n", encoding="utf-8")
    return len(shots)


def clock(seconds):
    seconds = max(0, int(round(seconds)))
    return f"{seconds // 60:02d}:{seconds % 60:02d}"


def value(x, digits=2):
    return UNKNOWN if x is None else f"{x:.{digits}f}"


def walls_text(walls):
    return " ← ".join(WALL_NAMES.get(w, str(w)) for w in walls) if walls else "لا جدار"


EVENT_NAMES = {"ball": "كرة", "pocket": "جيب", "rest": "توقف", "end": "نهاية الخط"}


def predicted_text(cue_events):
    """The drawn cue path in order: rails by name, then the ball, pocket or stop."""
    chain = sorted((p for p in cue_events if p[1] >= 1), key=lambda p: p[1])
    names = [WALL_NAMES.get(p[3], str(p[3])) if p[2] == "wall" else EVENT_NAMES.get(p[2], p[2]) for p in chain]
    return " ← ".join(names) if names else "لا حدث"


def near_motion(motions, t):
    candidates = [m for m in motions if m.start - 0.5 <= t <= m.end + 0.5]
    return min(candidates, key=lambda m: abs(m.start - t)) if candidates else None


def calibration_lines(data, coverage_text):
    lines = []
    report_file = data / "report.json"
    if coverage_text:
        last = [line for line in coverage_text.splitlines() if line.strip()]
        lines.append("الخانات: " + (last[-1].strip() if last else UNKNOWN) + " (التفاصيل في معايرة/coverage.txt)")
    else:
        lines.append("الخانات: غير متاح: لم يُعطَ مسار البرنامج")
    if not report_file.exists():
        lines.append("تقرير المعايرة: غير موجود")
        return lines
    report = json.loads(report_file.read_text(encoding="utf-8"))
    lines.append(f"حالة المعايرة: {report.get('status', UNKNOWN)} "
                 f"({report.get('shots', UNKNOWN)} ضربة في كل البيانات؛ التقرير يغطي كل البيانات حتى هذا القيم، "
                 "لا هذا القيم وحده)")
    if report.get("status") != "no_profile_passed":
        return lines
    for stage in report.get("stages", []):
        if stage.get("passed"):
            continue
        reason = stage.get("reason", "")
        lines.append(f"المرحلة {stage.get('stage')}: لم تُقبل — {STAGE_REASONS.get(reason, reason)}")
        for c in stage.get("contacts", []):
            old, new = c.get("old_endpoint_ball_radii"), c.get("new_endpoint_ball_radii")
            p90 = c.get("detected_aim_endpoint_p90_ball_radii") or [None, None]
            lines.append(f"  التماس {c.get('ordinal')} ({c.get('n')} تماس): متوسط خطأ نقطة النهاية من {old:.3f} "
                         f"إلى {new:.3f} نصف قطر" + (" — زاد أكثر من 0.03" if new > old + 0.03 else " — ضمن الحد"))
            if None not in p90:
                lines.append(f"  التماس {c.get('ordinal')}: المئين 90 لخطأ التصويب المكتشف من {p90[0]:.3f} إلى "
                             f"{p90[1]:.3f}" + (" — زاد أكثر من 0.03 (هذا الشرط غير المحقق)"
                                                if p90[1] > p90[0] + 0.03 else " — ضمن الحد"))
        for key in ("wall", "shot", "ordinal", "old_angle_deg", "new_angle_deg"):
            if key in stage:
                lines.append(f"  {key}: {stage[key]}")
    return lines


def build_match(n, out, data, recordings, live, replay, rng, coverage_text):
    name = f"{PREFIX}{n:04d}"
    work = out / f".{name}.partial"
    shutil.rmtree(work, ignore_errors=True)
    work.mkdir(parents=True)
    primary = live or replay
    recording = primary.recording
    if live:
        copy_session(live, work / LIVE / live.id, rng)
    if replay:
        copy_session(replay, work / REPLAY / replay.id, rng)

    tracks_note = "غير متاحة: لا يوجد تسجيل" if not recording else "غير متاحة: لم يكتمل استخراج المسارات"
    tracks_file = data / "tracks" / f"{Path(recording).stem}.csv" if recording else None
    if tracks_file and tracks_file.exists():
        count = slice_tracks(tracks_file, work / TRACKS / "tracks.csv", rng)
        tracks_note = f"متاحة ({count} ضربة من track_export)"

    (work / CALIBRATION).mkdir()
    if (data / "report.json").exists():
        shutil.copy2(data / "report.json", work / CALIBRATION / "report.json")
    if coverage_text:
        (work / CALIBRATION / "coverage.txt").write_text(coverage_text, encoding="utf-8")

    video = recordings / recording if recording else None
    has_video = bool(video and video.exists())
    if has_video:
        try:
            os.link(video, work / f"{VIDEO}{video.suffix}")
        except OSError:
            (work / f"{VIDEO}.txt").write_text(str(video.resolve()) + "\n", encoding="utf-8")

    in_range = lambda shots: {k: t for k, t in shots.items() if rng.holds(t)}  # noqa: E731
    live_shots = in_range(live.shots) if live else {}
    replay_shots = in_range(replay.shots) if replay else {}
    links = link_shots(live_shots, replay_shots)
    motions = [m for m in primary.motions if rng.holds(m.start)]
    replay_motions = [m for m in replay.motions if rng.holds(m.start)] if replay else []
    live_motions = [m for m in live.motions if rng.holds(m.start)] if live else []

    statuses = {s: 0 for s in STATUSES}
    shot_lines = []
    for i, m in enumerate(motions, 1):
        live_no = m.saved if live else None
        replay_no = next((rn for rn, t in sorted(replay_shots.items()) if m.start - 1.0 <= t <= m.end + 0.05), None)
        if not live:
            replay_no = m.saved
        values = m
        if live and live_no is None and replay_no is not None:
            twin = near_motion(replay_motions, m.start)
            values = twin or m
        if live_no is not None or replay_no is not None:
            missing = [label for label, x in (("القوة", values.power), ("السبين", values.spin_x)) if x is None]
            status = PARTIAL if missing else FULL
            reason = ("غير معروف: " + "، ".join(missing)) if missing else ""
        elif has_video and not replay:
            status, reason = PENDING, "الإعادة من التسجيل لم تُنفَّذ بعد"
        else:
            status = FAILED
            reason = gloss(m.outcome)
            twin = near_motion(replay_motions, m.start) if live and replay else None
            if twin and twin.outcome != m.outcome:
                reason += f" | الإعادة: {gloss(twin.outcome)}"
        statuses[status] += 1
        saved_text = []
        if live_no is not None:
            saved_text.append(f"المباشر رقم {live_no}")
        if replay_no is not None:
            saved_text.append(f"الإعادة رقم {replay_no}")
        aim = UNKNOWN if values.aim is None else f"{values.aim:.1f}° (قبل الحركة بـ {values.aim_age:.2f} ث)"
        spin = UNKNOWN if values.spin_x is None else (
            f"أفقي {values.spin_x:.2f}، عمودي {value(values.spin_y)} ({'المؤشر' if values.spin_source == 'dial' else 'المفتاح'})")
        predicted = [p for p in values.predicted if p[0] == "cue"]
        shot_lines += [
            f"الحركة {i} — {clock(m.start - rng.start_s)} من بداية القيم (t={m.start:.2f} ث) — {status}"
            + (f": {reason}" if reason else ""),
            f"  الدور: {TURN_TEXT[turn_key(m if m.turn or values is m else values)]}",
            "  النتيجة: " + ("محفوظة في " + " و".join(saved_text) if saved_text else gloss(m.outcome)),
            f"  التصويب: {aim} | القوة: {value(values.power)} | السبين: {spin}",
            f"  الجدران المرصودة: {walls_text([w[1] for w in values.walls][:3])}",
            "  التوقع المرسوم: " + (predicted_text(predicted)
                                     + (f" (قبل الحركة بـ {values.predicted_age:.2f} ث)"
                                        if values.predicted_age is not None else "")
                                     if predicted else "لا يوجد خط تصويب مؤكد قبل الحركة"),
        ]

    diff_lines = []
    if live and replay:
        diff_lines.append(f"المباشر حفظ {len(live_shots)} ضربة، والإعادة حفظت {len(replay_shots)}.")
        for ln, rn, t in links:
            if ln is not None and rn is None:
                twin = near_motion(replay_motions, t)
                why = gloss(twin.outcome) if twin else "لا توجد حركة مطابقة في الإعادة"
                diff_lines.append(f"الضربة المباشرة {ln} (t={t:.2f} ث) لم تحفظها الإعادة: {why}")
            elif ln is None:
                twin = near_motion(live_motions, t)
                why = gloss(twin.outcome) if twin else "لا توجد حركة مطابقة في المباشر"
                diff_lines.append(f"ضربة الإعادة {rn} (t={t:.2f} ث) لم يحفظها المباشر: {why}")
            elif live.contacts.get(ln) != replay.contacts.get(rn):
                diff_lines.append(f"الضربة المباشرة {ln} = ضربة الإعادة {rn}: المباشر رصد {live.contacts.get(ln)} "
                                  f"ارتداد والإعادة {replay.contacts.get(rn)}")
        if len(diff_lines) == 1:
            diff_lines.append("لا فرق في الضربات المحفوظة.")

    saved = statuses[FULL] + statuses[PARTIAL]
    if live:
        source = f"المباشر: {live.id} ({live.location})"
        if replay:
            source += f" | الإعادة: {replay.id} ({replay.location})"
        elif not recording:
            source += " | الإعادة: لا يوجد تسجيل لهذا التشغيل"
        elif not has_video:
            source += f" | الإعادة: التسجيل {recording} غير موجود"
        else:
            source += " | الإعادة: لم تُنفَّذ بعد"
    else:
        source = f"الإعادة فقط: {replay.id} ({replay.location}) من التسجيل {recording}"
    header = [
        name,
        "الحالة: " + ("مكتمل" if rng.complete else f"غير مكتمل — {rng.reason}"),
        f"البداية: {rng.start_local.replace('T', ' ')} | النهاية: {rng.end_local.replace('T', ' ')}",
        source,
        f"الفيديو: {'موجود في المجلد (رابط للتسجيل الأصلي، خارج ZIP)' if has_video else 'غير موجود'}",
        f"الحركات المكتشفة: {len(motions)} | محفوظة: {saved} | مستبعدة: {len(motions) - saved}",
        "الحالات: " + "، ".join(f"{s} {statuses[s]}" for s in STATUSES) + f" (المجموع {sum(statuses.values())})",
        f"مسارات الكرات المستهدفة: {tracks_note}",
    ]
    text = "\n".join(header + ["", "ما ينقص المعايرة:"] + calibration_lines(data, coverage_text)
                     + ([""] + ["المباشر والإعادة:"] + diff_lines if diff_lines else [])
                     + ["", "الحركات:"] + shot_lines) + "\n"
    (work / SUMMARY).write_text(text, encoding="utf-8-sig")

    info = {
        "format": FORMAT, "match": n, "name": name,
        "status": "complete" if rng.complete else "incomplete", "reason": rng.reason,
        "start_local": rng.start_local, "end_local": rng.end_local, "start_s": rng.start_s, "end_s": rng.end_s,
        "slice_from": None if rng.slice_from == -math.inf else rng.slice_from,
        "slice_to": None if rng.slice_to == math.inf else rng.slice_to,
        "recording": recording,
        "live": {"session": live.id, "location": live.location} if live else None,
        "replay": {"session": replay.id, "location": replay.location} if replay else None,
        "links": [{"live": ln, "replay": rn, "launch_s": round(t, 3)} for ln, rn, t in links],
        "motions": len(motions), "statuses": statuses,
    }
    info["hash"] = content_hash(folder_files(work))
    (work / "match.json").write_text(json.dumps(info, ensure_ascii=False, indent=1), encoding="utf-8")

    final = out / name
    if final.exists():
        shutil.rmtree(final)
    work.rename(final)
    write_zip(final, out / f"{name}.zip")
    return final


def write_zip(folder, target):
    partial = target.with_name("." + target.name + ".partial")
    with zipfile.ZipFile(partial, "w", zipfile.ZIP_DEFLATED) as archive:
        for path in sorted(folder.rglob("*")):
            if path.is_file() and not path.name.startswith(VIDEO + "."):
                archive.write(path, f"{folder.name}/{path.relative_to(folder).as_posix()}")
    os.replace(partial, target)


def coverage(engine, data):
    if not engine:
        return ""
    try:
        # Windows looks up a relative name such as x64/Release/PlatoVision.exe
        # on PATH, not in the working folder.
        result = subprocess.run([str(Path(engine).resolve()), "--coverage", str(data)], capture_output=True,
                                text=True, timeout=300)
        return result.stdout
    except (OSError, subprocess.SubprocessError) as error:
        return f"PlatoVision --coverage failed: {error}\n"


def pick_replay(sessions, recording):
    candidates = [s for s in sessions if s.kind == "replay" and recording and s.recording == recording]
    if not candidates:
        return None
    return min(candidates, key=lambda s: (LOCATIONS.index(s.location), -int(s.id.split("-")[0])))


def late_tracks(n, out, data, info):
    """The balls' paths were exported after the match was archived without them."""
    folder = out / f"{PREFIX}{n:04d}"
    return (folder.is_dir() and not (folder / TRACKS / "tracks.csv").exists() and
            (data / "tracks" / f"{Path(info['recording']).stem}.csv").exists())


def archive(data, out, recordings=None, engine=None):
    """Build the folders of every match not archived yet; returns their paths."""
    data, out = Path(data), Path(out)
    recordings = Path(recordings) if recordings else data.parent / "recordings"
    out.mkdir(parents=True, exist_ok=True)
    sessions = find_sessions(data)
    known = existing_matches(out)
    covered = {(m.get("live") or {}).get("session") for m in known.values()}
    covered |= {(m.get("replay") or {}).get("session") for m in known.values()}
    live_recordings = {s.recording for s in sessions if s.kind == "live" and s.recording}
    coverage_text = None
    made = []

    def coverage_once():
        nonlocal coverage_text
        if coverage_text is None:
            coverage_text = coverage(engine, data)
        return coverage_text

    # A match archived while its recording waited for a replay, or for the
    # balls' paths, is rebuilt in place once they exist.
    for n, info in sorted(known.items()):
        live_info = info.get("live")
        if not live_info or not info.get("recording"):
            continue
        if info.get("replay") and not late_tracks(n, out, data, info):
            continue
        live = next((s for s in sessions if s.id == live_info["session"]), None)
        replay = pick_replay(sessions, info["recording"])
        if not live or not replay:
            continue
        for rng in split_matches(live):
            if (rng.slice_from if rng.slice_from != -math.inf else None) == info.get("slice_from"):
                made.append(build_match(n, out, data, recordings, live, replay, rng, coverage_once()))

    for live in sorted((s for s in sessions if s.kind == "live"), key=lambda s: s.id):
        if live.id in covered:
            continue
        replay = pick_replay(sessions, live.recording)
        for rng in split_matches(live):
            made.append(build_match(next_number(out), out, data, recordings, live, replay, rng, coverage_once()))
    for replay in sorted((s for s in sessions if s.kind == "replay"), key=lambda s: s.id):
        if replay.id in covered or replay.recording in live_recordings:
            continue
        if pick_replay(sessions, replay.recording) is not replay:
            continue
        for rng in split_matches(replay):
            made.append(build_match(next_number(out), out, data, recordings, None, replay, rng, coverage_once()))
    return made


def main(argv=None):
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    parser.add_argument("command", choices=["archive", "analyse"])
    parser.add_argument("--data", default="live-calibration-data")
    parser.add_argument("--out", default="MatchLogs")
    parser.add_argument("--recordings")
    parser.add_argument("--engine")
    args = parser.parse_args(argv)
    if hasattr(sys.stdout, "reconfigure"):
        sys.stdout.reconfigure(encoding="utf-8")
    if args.command == "archive":
        made = archive(args.data, args.out, args.recordings, args.engine)
        for folder in made:
            print(f"Match folder: {folder.resolve()}")
            print(f"Match ZIP:    {folder.resolve().with_suffix('.zip')}")
        if not made:
            print("No new matches to archive.")
        return 0
    result = analyse(args.out)
    print(json.dumps(result, ensure_ascii=False))
    return 0


INDEX = "فهرس-التحليل.csv"
# The analysis version in the index: v2 compares only the owner's shots; v3
# measures each rail from the cue ball's own path, up to the fourth.
ANALYSIS_FORMAT = "matchlogs-analysis-v3"
# A motion is analysed only when the "دورك" badge settled it as the owner's.
TURN_KEYS = ("mine", "other", "unsettled", "untagged")
TURN_TEXT = {"mine": "ضربتك (شارة «دورك» مؤكدة)", "other": "لاعب آخر — مستبعدة من التحليل",
             "unsettled": "غير محسوم — مستبعدة من التحليل",
             "untagged": "لا توجد قراءة للدور — مستبعدة من التحليل"}
ANALYSIS = "تحليل"
COMPARED, WRONG, AFTER = "مقارن", "فشل صريح", "تعذّرت المقارنة بعد الحدث السابق"
AFTER_BALL = "لم يُقس: اصطدمت البيضاء بكرة قبله"
# The guide draws four rebounds (PhysicsEngine MAX_CUSHION_CONTACTS).
MAX_RAILS = 4
NOT_MEASURED = "غير مقاس"
SEGMENTS = ("يسار-أعلى", "يسار-أسفل", "يمين-أعلى", "يمين-أسفل", "أعلى", "أسفل")
# Distance in ball radii over which an object ball's first direction is read.
OBJECT_DIRECTION_RADII = 6.0


def signed_angle_difference(predicted_deg, observed_deg):
    """observed - predicted by the shortest rotation, in (-180, 180]: 359 -> 1 is +2."""
    d = (observed_deg - predicted_deg + 180.0) % 360.0 - 180.0
    return 180.0 if d == -180.0 else d


def direction_deg(a, b):
    return math.degrees(math.atan2(b[1] - a[1], b[0] - a[0])) % 360.0


def discover(out, skip=()):
    """Every match in `out`, from its folder, its ZIP or both (same content counts once); those to `skip` stay closed."""
    out = Path(out)
    found = {}
    if not out.is_dir():
        return found
    for path in sorted(out.iterdir()):
        n = match_number(path.name)
        if n is None or n in skip or path.name.startswith("."):
            continue
        if path.is_dir() and (path / "match.json").exists():
            files, source = folder_files(path), "folder"
        elif path.is_file() and path.suffix == ".zip":
            prefix = f"{PREFIX}{n:04d}/"
            with zipfile.ZipFile(path) as archive:
                files = {name[len(prefix):]: archive.read(name) for name in archive.namelist()
                         if name.startswith(prefix) and not name.endswith("/")}
            source = "zip"
            if "match.json" not in files:
                continue
        else:
            continue
        entry = {"source": source, "files": files, "hash": content_hash(files),
                 "info": json.loads(files["match.json"].decode("utf-8"))}
        if n in found:
            if found[n]["hash"] == entry["hash"]:
                found[n]["source"] = "folder+zip"
            else:
                found[n]["mismatch"] = True
        else:
            found[n] = entry
    return found


def motions_from(files, folder):
    for rel, data in files.items():
        if rel.startswith(folder + "/") and rel.endswith("/motions.csv"):
            return parse_motions(data.decode("utf-8"))
    return []


def parse_motions(text):
    """motions.csv (plato-motions-v1, PlatoVision/MotionLog.h) as Motion objects."""
    motions = {}
    points = {}
    for line in text.splitlines()[1:]:
        kind, _, rest = line.partition(",")
        f = rest.split(",", 12)
        if kind == "motion" and len(f) == 13:
            motions[int(f[0])] = Motion(int(f[0]), float(f[1]), float(f[2]), number(f[3]), number(f[4]),
                                        number(f[5]), number(f[6]), number(f[7]), number(f[8]), f[9],
                                        number(f[10]), number(f[11]), f[12])
        elif kind == "predicted" and int(f[0]) in motions:
            row = (f[1], int(f[2]), f[3], int(f[4]), float(f[5]), float(f[6]))
            motions[int(f[0])].drawn.append(row)
            if f[1] != "after" and f[3] != "bend":
                motions[int(f[0])].predicted.append(row)
        elif kind == "wall" and int(f[0]) in motions:
            motions[int(f[0])].walls.append((int(f[1]), int(f[2]), float(f[3]), float(f[4]), float(f[5])))
        elif kind == "point":
            points.setdefault(int(f[0]), []).append((float(f[1]), float(f[2]), float(f[3])))
        elif kind == "turn" and int(f[0]) in motions:
            motions[int(f[0])].turn = f[1]
    for mid, motion in motions.items():
        motion.points = points.get(mid, [])
    return list(motions.values())


def table_rects(files):
    rects = []
    for rel, data in files.items():
        name = rel.rsplit("/", 1)[-1]
        if name[:-4].isdigit() and name.endswith(".csv"):
            lines = data.decode("utf-8").splitlines()
            if len(lines) > 1 and lines[1].startswith("shot,"):
                f = lines[1].split(",")
                rects.append(tuple(float(x) for x in f[1:6]))
    return rects


def power_band(power):
    if power is None:
        return UNKNOWN
    # The charge bar reads 0.98 at full pull.
    return ("ضعيفة <0.40" if power < 0.40 else "متوسطة 0.40-0.70" if power <= 0.70
            else "قوية 0.70-0.95" if power < 0.95 else "كاملة ≥0.95")


def spin_band(spin):
    if spin is None:
        return UNKNOWN
    return "بلا سبين جانبي" if abs(spin) < 0.08 else "يسار" if spin < 0 else "يمين"


def segment(wall, y, middle):
    if wall in (2, 3):
        return SEGMENTS[4 if wall == 2 else 5]
    if middle is None:
        return None
    return SEGMENTS[(0 if wall == 0 else 2) + (0 if y < middle else 1)]


def cushion_lines(motions):
    """The ball-centre line of each wall (0 left x, 1 right x, 2 top y, 3 bottom y): the median of the
    contacts drawn on it in these motions. A wall nothing was drawn to is missing."""
    seen = {}
    for m in motions:
        for path, order, kind, wall, x, y in m.predicted:
            if kind == "wall" and wall in WALL_NAMES:
                seen.setdefault(wall, []).append(x if wall in (0, 1) else y)
    return {w: sorted(v)[len(v) // 2] for w, v in seen.items()}


def _fit_line(points):
    """Centre and unit direction (first to last point) of the total-least-squares line."""
    n = len(points)
    cx = sum(p[0] for p in points) / n
    cy = sum(p[1] for p in points) / n
    xx = sum((p[0] - cx) ** 2 for p in points)
    yy = sum((p[1] - cy) ** 2 for p in points)
    xy = sum((p[0] - cx) * (p[1] - cy) for p in points)
    a = 0.5 * math.atan2(2 * xy, xx - yy)
    d = (math.cos(a), math.sin(a))
    if (points[-1][0] - points[0][0]) * d[0] + (points[-1][1] - points[0][1]) * d[1] < 0:
        d = (-d[0], -d[1])
    return (cx, cy), d


def _segment_distance(p, a, b):
    vx, vy = b[0] - a[0], b[1] - a[1]
    length = vx * vx + vy * vy
    t = 0.0 if length == 0 else max(0.0, min(1.0, ((p[0] - a[0]) * vx + (p[1] - a[1]) * vy) / length))
    return math.hypot(p[0] - a[0] - t * vx, p[1] - a[1] - t * vy)


def _corners(points, tolerance):
    """Douglas-Peucker: indices of the samples where a polyline turns by more than `tolerance`."""
    keep, stack = {0, len(points) - 1}, [(0, len(points) - 1)]
    while stack:
        i, j = stack.pop()
        best, index = -1.0, None
        for k in range(i + 1, j):
            d = _segment_distance(points[k], points[i], points[j])
            if d > best:
                best, index = d, k
        if index is not None and best > tolerance:
            keep.add(index)
            stack += [(i, index), (index, j)]
    return sorted(keep)


def _near_wall(point, lines, distance):
    best = None
    for wall, value in lines.items():
        d = abs((point[0] if wall in (0, 1) else point[1]) - value)
        if d <= distance and (best is None or d < best[1]):
            best = (wall, d)
    return best[0] if best else None


INWARD = {0: (1.0, 0.0), 1: (-1.0, 0.0), 2: (0.0, 1.0), 3: (0.0, -1.0)}


def cue_path_events(m, lines):
    """The cue ball's measured path as straight legs from its resting place, and the event that ends each
    leg: ("wall", wall, point) where the ball came into a rail and left it, else ("ball", None, point).

    Balls roll straight between events in the game, so the path is cut where it turns by more than half a
    radius. A leg of two samples, or shorter than three radii, is the corner itself (one frame across the
    contact, or samples sliding on the cushion) and joins the leg before it. Each leg is fitted without
    the samples at its corners, which have already turned, nor those on a cushion. A contact is where the
    two legs meet; on a bounce flatter than 10 degrees or steeper than 150 the meeting point is unstable
    and the incoming leg's crossing of the cushion line is used.
    """
    radius = m.radius or 20.0
    start = next((p for p in m.predicted if p[0] == "cue" and p[1] == 0), None)
    points = [(x, y) for _, x, y in sorted(m.points)]
    if start is not None:
        points = [(start[4], start[5])] + points
    path = []
    for p in points:
        if not path or math.hypot(p[0] - path[-1][0], p[1] - path[-1][1]) > 0.04 * radius:
            path.append(p)
    if len(path) < 2:
        return [], []
    cuts = _corners(path, 0.5 * radius)
    legs = [path[cuts[i]:cuts[i + 1] + 1] for i in range(len(cuts) - 1)]
    merged = True
    while merged and len(legs) > 2:
        merged = False
        for i in range(1, len(legs) - 1):
            leg = legs[i]
            if len(leg) == 2 or math.hypot(leg[-1][0] - leg[0][0], leg[-1][1] - leg[0][1]) < 3 * radius:
                legs[i - 1] = legs[i - 1] + leg[1:-1]
                del legs[i]
                merged = True
                break
    fits = []
    for i, leg in enumerate(legs):
        inner = leg[(1 if i > 0 else 0):(len(leg) - 1 if i < len(legs) - 1 else len(leg))]
        core = [p for p in inner if _near_wall(p, lines, 0.5 * radius) is None]
        if len(core) < 2:
            core = inner if len(inner) >= 2 else leg
        centre, direction = _fit_line(core)
        fits.append({"points": leg, "centre": centre, "dir": direction, "samples": len(core),
                     "length": math.hypot(leg[-1][0] - leg[0][0], leg[-1][1] - leg[0][1])})
    events = []
    for before, after in zip(fits, fits[1:]):
        corner = before["points"][-1]
        turn = abs(signed_angle_difference(math.degrees(math.atan2(before["dir"][1], before["dir"][0])),
                                           math.degrees(math.atan2(after["dir"][1], after["dir"][0]))))
        point = None
        if 10.0 <= turn <= 150.0:
            (x1, y1), (u1, v1) = before["centre"], before["dir"]
            (x2, y2), (u2, v2) = after["centre"], after["dir"]
            det = u1 * v2 - v1 * u2
            if abs(det) > 1e-9:
                t = ((x2 - x1) * v2 - (y2 - y1) * u2) / det
                point = (x1 + t * u1, y1 + t * v1)
        near = _near_wall(corner, lines, 2.5 * radius)
        if point is None and near is not None:
            axis = 0 if near in (0, 1) else 1
            if abs(before["dir"][axis]) > 1e-6:
                t = (lines[near] - before["centre"][axis]) / before["dir"][axis]
                point = (before["centre"][0] + t * before["dir"][0], before["centre"][1] + t * before["dir"][1])
        point = point or corner
        wall = _near_wall(point, lines, radius)
        if wall is not None:
            nx, ny = INWARD[wall]
            if before["dir"][0] * nx + before["dir"][1] * ny < 0 < after["dir"][0] * nx + after["dir"][1] * ny:
                events.append(("wall", wall, point))
                continue
        events.append(("ball", None, point))
    return fits, events


def launch_error(m, lines):
    """The cue ball's first measured leg against the drawn first leg, in degrees (observed - drawn)."""
    chain = sorted((p for p in m.predicted if p[0] == "cue"), key=lambda p: p[1])
    if len(chain) < 2 or chain[0][2] != "start":
        return None
    fits, _ = cue_path_events(m, lines)
    if not fits or fits[0]["length"] < 2 * (m.radius or 20.0):
        return None
    drawn = direction_deg((chain[0][4], chain[0][5]), (chain[1][4], chain[1][5]))
    return signed_angle_difference(drawn, math.degrees(math.atan2(fits[0]["dir"][1], fits[0]["dir"][0])) % 360.0)


def compare_cue(m, middle_radius, lines):
    """The drawn rails of one motion, up to the fourth, against the cue ball's measured path.

    Each rail is matched to the measured contact of the same order. The exit is the measured leg after the
    contact against the drawn leg to the next drawn event, so a ball the cue meets later does not bend it.
    Rails after a ball contact the drawn path did not have are not compared.
    """
    rows = []
    chain = [p for p in sorted((p for p in m.predicted if p[0] == "cue"), key=lambda p: p[1]) if p[1] >= 1]
    fits, events = cue_path_events(m, lines)
    radius = m.radius or middle_radius or 20.0
    stop = None
    for k, p in enumerate(chain[:MAX_RAILS], 1):
        observed = events[k - 1] if k - 1 < len(events) else None
        if p[2] != "wall":
            if p[2] == "rest" and stop is None and observed and observed[0] == "wall":
                rows.append({"motion": m.id, "order": k, "wall": None, "observed_wall": observed[1],
                             "status": WRONG, "reason": "ارتداد زائد"})
            break
        row = {"motion": m.id, "order": k, "wall": p[3], "observed_wall": None}
        if stop:
            row.update(status=stop, reason="")
        elif observed is None:
            row.update(status=WRONG, reason="ارتداد مفقود")
            stop = AFTER
        elif observed[0] != "wall":
            row.update(status=AFTER_BALL, reason="")
            stop = AFTER_BALL
        elif observed[1] != p[3]:
            row.update(status=WRONG, reason="الجدار مختلف", observed_wall=observed[1])
            stop = AFTER
        else:
            row.update(status=COMPARED, reason="", observed_wall=observed[1])
            distance = math.hypot(p[4] - observed[2][0], p[5] - observed[2][1])
            row.update(point_px=round(distance, 2),
                       point_radii=round(distance / middle_radius, 3) if middle_radius else None)
            nxt = chain[k] if k < len(chain) else None
            leg = fits[k] if k < len(fits) else None
            if nxt and leg and leg["length"] >= 2 * radius and leg["samples"] >= 2:
                drawn = direction_deg((p[4], p[5]), (nxt[4], nxt[5]))
                measured = math.degrees(math.atan2(leg["dir"][1], leg["dir"][0])) % 360.0
                error = signed_angle_difference(drawn, measured)
                row.update(error_deg=round(error, 3), abs_error_deg=round(abs(error), 3))
        row.update(power_band=power_band(m.power), spin_band=spin_band(m.spin_x))
        rows.append(row)
    return rows


def read_tracks(text):
    shots, balls, positions = {}, {}, {}
    for line in text.splitlines():
        f = line.split(",")
        try:
            if f[0] == "shot":
                shots[f[1]] = (float(f[2]), float(f[7]))
            elif f[0] == "ball":
                balls.setdefault(f[1], []).append((f[2], f[3] == "1", float(f[4]), float(f[5])))
            elif f[0] == "pos":
                positions.setdefault((f[1], f[2]), []).append((float(f[3]), float(f[4]), float(f[5])))
        except (IndexError, ValueError):
            continue
    return shots, balls, positions


def compare_object(m, tracks):
    events = sorted((p for p in m.predicted if p[0] == "object"), key=lambda p: p[1])
    start = next((p for p in events if p[1] == 0), None)
    first = next((p for p in events if p[1] == 1), None)
    if not start or not first:
        return None
    predicted = direction_deg((start[4], start[5]), (first[4], first[5]))
    if tracks is None:
        return {"motion": m.id, "status": "لم تُطابَق", "reason": "لا توجد مسارات للكرات المستهدفة"}
    shots, balls, positions = tracks
    # The tracked shot launched during this motion, with the window that
    # names a motion after its live shot; a nearby shot can be another
    # motion's.
    nearby = [(abs(t - m.start), sid) for sid, (t, _) in shots.items() if m.start - 0.5 <= t <= m.end + 0.05]
    if not nearby:
        return {"motion": m.id, "status": "لم تُطابَق", "reason": "لا ضربة في المسارات أُطلقت خلال هذه الحركة"}
    sid = min(nearby)[1]
    radius = shots[sid][1]
    candidates = [(math.hypot(x - start[4], y - start[5]), bid, x, y) for bid, cue, x, y in balls.get(sid, [])
                  if not cue]
    if not candidates:
        return {"motion": m.id, "status": "لم تُطابَق", "reason": "لا كرة مستهدفة في المسارات"}
    _, bid, x0, y0 = min(candidates)
    path = sorted(positions.get((sid, bid), []))
    for t, x, y in path:
        if math.hypot(x - x0, y - y0) >= OBJECT_DIRECTION_RADII * radius:
            error = signed_angle_difference(predicted, direction_deg((x0, y0), (x, y)))
            return {"motion": m.id, "status": COMPARED, "ball": bid, "error_deg": round(error, 3),
                    "abs_error_deg": round(abs(error), 3)}
    moved = max((math.hypot(x - x0, y - y0) for _, x, y in path), default=0.0) / radius
    if moved < 0.5:
        return {"motion": m.id, "status": WRONG, "ball": bid,
                "reason": "الكرة المتوقع ضربها لم تتحرك: لم يحدث التماس المتوقع"}
    return {"motion": m.id, "status": "لم تُطابَق", "ball": bid,
            "reason": f"الكرة المستهدفة تحركت {moved:.1f} نصف قطر فقط (يلزم 6 لقياس اتجاهها)"}


def turn_key(m):
    return m.turn if m.turn in TURN_KEYS else "untagged"


def analyse_match(entry):
    """Numbers of one match; the same for its folder and its ZIP."""
    files, info = entry["files"], entry["info"]
    motions = motions_from(files, LIVE if info.get("live") else REPLAY)
    rects = table_rects(files)
    middle = sorted(r[1] + r[3] / 2 for r in rects)[len(rects) // 2] if rects else None
    radius = sorted(r[4] for r in rects)[len(rects) // 2] if rects else None
    tracks_text = files.get(f"{TRACKS}/tracks.csv")
    tracks = read_tracks(tracks_text.decode("utf-8")) if tracks_text else None
    lines = cushion_lines(motions)
    contacts, objects, launches = [], [], []
    coverage_map = {s: {str(k): 0 for k in range(1, MAX_RAILS + 1)} for s in SEGMENTS}
    turns = {key: 0 for key in TURN_KEYS}
    for m in motions:
        turns[turn_key(m)] += 1
    # Only the owner's shots, as the "دورك" badge settled them, are compared.
    for m in (m for m in motions if m.turn == "mine"):
        contacts += compare_cue(m, m.radius or radius, lines)
        launch = launch_error(m, lines)
        if launch is not None:
            launches.append({"motion": m.id, "error_deg": round(launch, 3), "abs_error_deg": round(abs(launch), 3),
                             "power_band": power_band(m.power), "spin_band": spin_band(m.spin_x)})
        result = compare_object(m, tracks)
        if result:
            objects.append(result)
        # The rails the ball measurably came off, until it met a ball.
        _, events = cue_path_events(m, lines)
        for order, (kind, wall, point) in enumerate(events[:MAX_RAILS], 1):
            if kind != "wall":
                break
            name = segment(wall, point[1], middle)
            if name:
                coverage_map[name][str(order)] += 1
    # Motions are numbered within the match, as in its summary.
    number = {m.id: i for i, m in enumerate(motions, 1)}
    for row in contacts + objects + launches:
        row["motion"] = number.get(row["motion"], row["motion"])
        row["match_name"] = info["name"]
    return {"match": info["match"], "name": info["name"], "format": info.get("format"), "hash": entry["hash"],
            "status": info["status"], "reason": info.get("reason", ""), "motions": info.get("motions"),
            "statuses": info.get("statuses"), "turns": turns, "contacts": contacts, "objects": objects,
            "launches": launches, "coverage": coverage_map, "middle_known": middle is not None}


def stats_text(values, unit="°"):
    if not values:
        return NOT_MEASURED
    ordered = sorted(values)
    text = (f"العدد {len(values)}، المتوسط {sum(values) / len(values):.2f}{unit}، "
            f"الوسيط {ordered[len(ordered) // 2]:.2f}{unit}")
    if len(values) >= 20:
        text += f"، المئين 95 {ordered[min(len(ordered) - 1, int(0.95 * len(ordered)))]:.2f}{unit}"
    return text


def report_text(results, title):
    lines = [title]
    statuses = {s: sum((r.get("statuses") or {}).get(s, 0) for r in results) for s in STATUSES}
    lines.append("الحالات: " + "، ".join(f"{s} {statuses[s]}" for s in STATUSES)
                 + f" (المجموع {sum(statuses.values())} حركة)")
    turns = {key: sum((r.get("turns") or {}).get(key, 0) for r in results) for key in TURN_KEYS}
    lines.append(f"ضرباتك المؤكدة بشارة «دورك»: {turns['mine']} من {sum(turns.values())} حركة، وهي وحدها المقارنة"
                 f" أدناه. استُبعدت: لاعب آخر {turns['other']}، غير محسومة {turns['unsettled']}، "
                 f"بلا قراءة للدور {turns['untagged']}.")
    contacts = [c for r in results for c in r["contacts"]]
    lines.append("")
    lines.append("الخط المرسوم مقابل مسار البيضاء المقاس، حتى أول كرة تصدمها البيضاء:")
    launches = [x["abs_error_deg"] for r in results for x in r.get("launches", [])]
    lines.append(f"  اتجاه الانطلاق (الخطأ المطلق): {stats_text(launches)}")
    for order in range(1, MAX_RAILS + 1):
        rows = [c for c in contacts if c["order"] == order]
        angles = [c["abs_error_deg"] for c in rows if "abs_error_deg" in c]
        points = [c["point_px"] for c in rows if "point_px" in c]
        failures = sum(c["status"] == WRONG for c in rows)
        after_ball = sum(c["status"] == AFTER_BALL for c in rows)
        lines.append(f"  الارتداد {order}: نقطة اللمس {stats_text(points, ' بكسل')} | زاوية الخروج "
                     f"{stats_text(angles)} | فشل صريح {failures} | بعد اصطدام بكرة {after_ball}")
    for label, key in (("حسب القوة", "power_band"), ("حسب السبين الجانبي", "spin_band")):
        lines.append(f"  {label} (زاوية الخروج):")
        for band in sorted({c[key] for c in contacts if key in c}):
            for order in range(1, MAX_RAILS + 1):
                values = [c["abs_error_deg"] for c in contacts
                          if c.get(key) == band and c["order"] == order and "abs_error_deg" in c]
                if values:
                    lines.append(f"    {band}، الارتداد {order}: {stats_text(values)}")
    for c in contacts:
        if c["status"] == WRONG:
            lines.append(f"  فشل صريح: {c['match_name']}، الحركة {c['motion']} الارتداد {c['order']}: {c['reason']} "
                         f"(المتوقع {WALL_NAMES.get(c['wall'], '-')}، المرصود "
                         f"{WALL_NAMES.get(c['observed_wall'], 'لا جدار')})")
    objects = [o for r in results for o in r["objects"]]
    lines.append("")
    lines.append("الكرة المستهدفة (الاتجاه الأول المتوقع مقابل المرصود): "
                 + stats_text([o["abs_error_deg"] for o in objects if "abs_error_deg" in o])
                 + f" | فشل صريح {sum(o['status'] == WRONG for o in objects)}"
                 + f" | لم تُطابَق {sum(o['status'] not in (COMPARED, WRONG) for o in objects)}")
    for o in objects:
        if o["status"] == WRONG:
            lines.append(f"  فشل صريح: {o['match_name']}، الحركة {o['motion']}: {o['reason']}")
    lines.append("")
    lines.append("خريطة التغطية (عدد الارتدادات المرصودة لكل جدار وترتيب):")
    for name in SEGMENTS:
        orders = range(1, MAX_RAILS + 1)
        counts = [sum(r["coverage"][name].get(str(k), 0) for r in results) for k in orders]
        lines.append(f"  {name}: " + " | ".join(f"{k}: {c if c else NOT_MEASURED}" for k, c in zip(orders, counts)))
    if not all(r.get("middle_known") for r in results):
        lines.append("  الجداران الجانبيان بلا تقسيم أعلى/أسفل حين لا توجد ضربة محفوظة تعطي حدود الطاولة.")
    return "\n".join(lines) + "\n"


def read_index(out):
    path = out / INDEX
    rows = {}
    if path.exists():
        lines = path.read_text(encoding="utf-8").splitlines()
        for line in lines[1:]:
            f = line.split(",")
            if len(f) == 5:
                rows[int(f[0])] = {"format": f[1], "hash": f[2], "status": f[3], "analysed_at": f[4]}
    return rows


def analyse(out):
    """Analyse the matches not analysed yet, or changed since; returns their numbers."""
    out = Path(out)
    index = read_index(out)
    folder = out / ANALYSIS
    folder.mkdir(parents=True, exist_ok=True)
    result = {"new": [], "changed": [], "skipped": [], "mismatch": []}
    for n, entry in sorted(discover(out).items()):
        if entry.get("mismatch"):
            result["mismatch"].append(n)
        previous = index.get(n)
        if previous and previous["hash"] == entry["hash"] and previous["format"] == ANALYSIS_FORMAT:
            result["skipped"].append(n)
            continue
        analysis = analyse_match(entry)
        name = analysis["name"]
        (folder / f"{name}.json").write_text(json.dumps(analysis, ensure_ascii=False, indent=1), encoding="utf-8")
        (folder / f"{name}.txt").write_text(report_text([analysis], f"{name} — {analysis['status']}"),
                                            encoding="utf-8-sig")
        index[n] = {"format": ANALYSIS_FORMAT, "hash": entry["hash"], "status": analysis["status"],
                    "analysed_at": datetime.now().isoformat(timespec="seconds")}
        result["changed" if previous else "new"].append(n)
    lines = ["match,format,hash,status,analysed_at"]
    lines += [f"{n},{r['format']},{r['hash']},{r['status']},{r['analysed_at']}" for n, r in sorted(index.items())]
    (out / INDEX).write_text("\n".join(lines) + "\n", encoding="utf-8")
    analysed = [json.loads(p.read_text(encoding="utf-8")) for p in sorted(folder.glob(f"{PREFIX}*.json"))]
    (folder / "الملخص-التراكمي.txt").write_text(
        report_text(analysed, f"الملخص التراكمي لـ {len(analysed)} قيم"), encoding="utf-8-sig")
    return result


if __name__ == "__main__":
    sys.exit(main())
