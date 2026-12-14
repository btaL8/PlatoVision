"""Ask GPT-6.3 Astra (through the local Codex CLI) for a read-only analysis of PlatoVision.

Claude is the only writer of project files; Astra reads and analyses. Every call:
  * runs `codex exec` with the ChatGPT sign-in already on this machine (no API key),
    model gpt-6.3-astra, sandbox read-only, prompt on stdin;
  * checks Codex's own session file that the turn really ran on gpt-6.3-astra, at the
    requested effort, in a read-only sandbox, and fails if not;
  * keeps a record in docs/collab/astra-runs/<time>-<task>/ (prompt.md, answer.md,
    meta.json with tokens and the Plus allowance used; raw events.jsonl and stderr.txt
    stay out of Git).

    python tools/ask_astra.py --task rail-law-review --brief brief.md --effort max
    python tools/ask_astra.py --task follow-up --brief more.md --resume <thread_id>

Exit codes: 0 answer verified, 1 failure, 2 sign-in needed (run `codex login` yourself),
3 verification failed, 4 timeout, 5 held-out data attached without --allow-holdout.
"""
import argparse
import datetime as _dt
import json
import os
import re
import shutil
import subprocess
import sys
import time
from pathlib import Path

MODEL = "gpt-6.3-astra"
# "ultra" adds automatic task delegation and "persistent" keeps working for long; both spend
# much more of the ChatGPT Plus allowance, so they are left out on purpose.
EFFORTS = ("low", "medium", "high", "xhigh", "max")
DEFAULT_EFFORT = "high"
MAX_ATTACH_CHARS = 150_000
HOLDOUT_MARKERS = ("0039",)
REPO = Path(__file__).resolve().parents[1]
DEFAULT_OUT = REPO / "docs" / "collab" / "astra-runs"
AUTH_HINTS = ("could not be refreshed", "sign in again", "log in again", "401 unauthorized", "not logged in")

PREAMBLE = """\
[PlatoVision — طلب تحليل من Claude إلى GPT-6.3 Astra]
أنت المحلل للقراءة فقط. اتبع AGENTS.md في جذر المستودع، واقرأ docs/collab/SHARED-MEMORY.md قبل الإجابة.
لا تعدّل ولا تنشئ ولا تحذف أي ملف، ولا تشغّل بناءً أو إعادة فيديو أو مهمة طويلة.
لا تفتح بيانات المباراة قيم-0039 (اختبار مستقل محجوز) إلا إذا نصّ الطلب على «اختبار 0039».
اقتصد في القراءة: كل أمر يعيد إرسال السياق كله ويستهلك حصة صاحب المشروع. ابدأ بالمرفقات والملفات المذكورة في الطلب، ولا تستكشف المستودع إلا عند الحاجة.
"""


class AstraError(Exception):
    exit_code = 1


class AuthError(AstraError):
    exit_code = 2


class VerificationError(AstraError):
    exit_code = 3


class AstraTimeout(AstraError):
    exit_code = 4


class HoldoutError(AstraError):
    exit_code = 5


def find_codex(env=os.environ):
    """Command prefix for the Codex CLI: CODEX_EXE, the Store app's bundled codex.exe, or PATH."""
    override = env.get("CODEX_EXE")
    if override:
        if Path(override).is_file():
            return [override]
        raise AstraError(f"CODEX_EXE points to a missing file: {override}")
    if os.name == "nt":
        try:
            loc = subprocess.run(
                ["powershell.exe", "-NoProfile", "-Command", "(Get-AppxPackage -Name OpenAI.Codex).InstallLocation"],
                capture_output=True, text=True, timeout=60).stdout.strip()
            loc = loc.splitlines()[-1].strip() if loc else ""  # several installed versions: take the last
        except (OSError, subprocess.SubprocessError):
            loc = ""
        exe = Path(loc) / "app" / "resources" / "codex.exe" if loc else None
        if exe and exe.is_file():
            return [str(exe)]
    found = shutil.which("codex")
    if found:
        return [found]
    raise AstraError("Codex CLI not found: install the Codex app or set CODEX_EXE")


def build_command(codex, repo, effort, last_message, resume_thread=None):
    if effort not in EFFORTS:
        raise ValueError(f"effort must be one of {EFFORTS}, got {effort!r}")
    common = ["-m", MODEL, "-c", 'sandbox_mode="read-only"', "-c", f'model_reasoning_effort="{effort}"',
              "--skip-git-repo-check", "--json", "-o", str(last_message)]
    if resume_thread:
        return [*codex, "exec", "resume", resume_thread, *common, "-"]
    return [*codex, "exec", "-s", "read-only", "-C", str(repo), *common, "-"]


def is_holdout(path):
    return any(m in str(path) for m in HOLDOUT_MARKERS)


def build_prompt(brief, attachments, repo, allow_holdout=False):
    parts = [PREAMBLE, "## الطلب\n", brief.strip(), ""]
    total = len(brief)
    if total > MAX_ATTACH_CHARS:
        raise AstraError(f"the brief exceeds {MAX_ATTACH_CHARS} characters; shorten it")
    for path in map(Path, attachments):
        if not allow_holdout and (is_holdout(path) or is_holdout(path.resolve())):
            raise HoldoutError(f"{path} belongs to the held-out match; pass --allow-holdout only for the 0039 test")
        text = path.read_text(encoding="utf-8", errors="replace")
        total += len(text)
        if total > MAX_ATTACH_CHARS:
            raise AstraError(f"brief and attachments exceed {MAX_ATTACH_CHARS} characters; attach less")
        try:
            shown = path.resolve().relative_to(Path(repo).resolve()).as_posix()
        except ValueError:
            shown = str(path)
        parts += [f"## مرفق: {shown}\n", "```", text.rstrip(), "```", ""]
    return "\n".join(parts) + "\n"


def parse_events(lines):
    ev = {"thread_id": None, "answer": None, "usage": {}, "commands": [], "error": None, "auth_error": False,
          "completed": False}
    for line in lines:
        try:
            d = json.loads(line)
        except (ValueError, TypeError):
            continue
        kind = d.get("type")
        if kind == "thread.started":
            ev["thread_id"] = d.get("thread_id")
        elif kind == "turn.started":
            ev["completed"] = False  # only the last turn counts
        elif kind == "item.completed":
            item = d.get("item") or {}
            if item.get("type") == "agent_message":
                ev["answer"] = item.get("text")
            elif item.get("type") == "command_execution" and item.get("command"):
                ev["commands"].append(item["command"])
        elif kind == "turn.completed":
            ev["usage"] = d.get("usage") or {}
            ev["completed"] = True
        elif kind in ("error", "turn.failed"):
            msg = d.get("message") or (d.get("error") or {}).get("message") or str(d)
            ev["error"] = msg
            if any(h in msg.lower() for h in AUTH_HINTS):
                ev["auth_error"] = True
    return ev


def default_codex_home(env=os.environ):
    return Path(env.get("CODEX_HOME") or Path.home() / ".codex")


def find_rollout(home, thread_id):
    hits = sorted(Path(home, "sessions").rglob(f"rollout-*{thread_id}.jsonl"))
    return hits[-1] if hits else None


def _line_count(path):
    return len(Path(path).read_text(encoding="utf-8").splitlines()) if path else 0


def verify_rollout(path, effort, start_line=0):
    """Check the turns recorded from start_line on (a resumed thread keeps its earlier turns above)."""
    models, efforts, sandboxes = set(), set(), set()
    for line in Path(path).read_text(encoding="utf-8").splitlines()[start_line:]:
        try:
            d = json.loads(line)
        except ValueError:
            continue
        p = d.get("payload") or {}
        if d.get("type") in ("session_meta", "turn_context", "token_usage_record") and p.get("model"):
            models.add(p["model"])
        if d.get("type") == "turn_context":
            # every new turn must name its own model, effort and sandbox
            models.add(p.get("model"))
            efforts.add(p.get("effort"))
            sandboxes.add((p.get("sandbox_policy") or {}).get("type"))
    got = {"models": sorted(map(str, models)), "effort": sorted(map(str, efforts)),
           "sandbox": sorted(map(str, sandboxes))}
    if not sandboxes:
        raise VerificationError("no new turn recorded in the Codex session file")
    if models != {MODEL}:
        raise VerificationError(f"turn ran on {got['models']}, not {MODEL}")
    if efforts != {effort}:
        raise VerificationError(f"turn effort {got['effort']}, asked {effort}")
    if sandboxes != {"read-only"}:
        raise VerificationError(f"sandbox {got['sandbox']}, not read-only")
    return got


def read_quota(path, start_line=0):
    """Plus allowance used, first and last reading of this call (percent of the 5-hour and weekly windows)."""
    seen = []
    for line in Path(path).read_text(encoding="utf-8").splitlines()[start_line:]:
        try:
            d = json.loads(line)
        except ValueError:
            continue
        p = d.get("payload") or {}
        if d.get("type") == "event_msg" and p.get("type") == "token_count" and p.get("rate_limits"):
            seen.append(p["rate_limits"])
    if not seen:
        return None
    pick = lambda rl, k: (rl.get(k) or {}).get("used_percent")
    return {"plan": seen[-1].get("plan_type"),
            "five_hour_percent": [pick(seen[0], "primary"), pick(seen[-1], "primary")],
            "weekly_percent": [pick(seen[0], "secondary"), pick(seen[-1], "secondary")]}


def _git(repo, *args):
    try:
        r = subprocess.run(["git", "-C", str(repo), *args], capture_output=True, text=True, timeout=30)
        return r.stdout.strip() if r.returncode == 0 else None
    except (OSError, subprocess.SubprocessError):
        return None


def _slug(task):
    s = re.sub(r"[^a-z0-9]+", "-", task.lower()).strip("-")
    return s[:60] or "task"


def run(brief, task, attachments=(), effort=DEFAULT_EFFORT, repo=REPO, out_root=DEFAULT_OUT, codex=None,
        codex_home=None, env=None, resume=None, timeout_s=3600, allow_holdout=False):
    env = dict(os.environ if env is None else env)
    home = Path(codex_home or default_codex_home(env))
    prompt = build_prompt(brief, attachments, repo, allow_holdout)
    codex = codex or find_codex(env)
    status = _git(repo, "status", "--porcelain")  # before the record folder exists inside the repo
    meta = {"task": task, "model": MODEL, "effort": effort, "resume": resume,
            "git_head": _git(repo, "rev-parse", "--short", "HEAD"),
            "git_dirty": None if status is None else bool(status), "ok": False}
    stamp = _dt.datetime.now().strftime("%Y-%m-%d_%H%M%S")
    meta["started"] = stamp
    Path(out_root).mkdir(parents=True, exist_ok=True)
    for n in range(1, 100):
        run_dir = Path(out_root) / (f"{stamp}-{_slug(task)}" + (f"-{n}" if n > 1 else ""))
        try:
            run_dir.mkdir()
            break
        except FileExistsError:
            continue
    else:
        raise AstraError(f"could not create a record folder under {out_root}")
    (run_dir / "prompt.md").write_text(prompt, encoding="utf-8")
    answer_file = run_dir / "answer.md"
    cmd = build_command(codex, repo, effort, answer_file, resume)
    before = find_rollout(home, resume) if resume else None
    before_lines = _line_count(before)
    flags = getattr(subprocess, "BELOW_NORMAL_PRIORITY_CLASS", 0)
    t0 = time.monotonic()
    try:
        with open(run_dir / "events.jsonl", "wb") as out, open(run_dir / "stderr.txt", "wb") as err:
            proc = subprocess.run(cmd, input=prompt.encode("utf-8"), stdout=out, stderr=err, env=env,
                                  timeout=timeout_s, creationflags=flags)
        meta["exit_code"] = proc.returncode
    except subprocess.TimeoutExpired:
        proc = None
    ev = parse_events((run_dir / "events.jsonl").read_text(encoding="utf-8", errors="replace").splitlines())
    meta.update(thread_id=ev["thread_id"], usage=ev["usage"], commands=ev["commands"], error=ev["error"])
    try:
        if proc is None:
            raise AstraTimeout(f"timed out after {timeout_s} s")
        if ev["auth_error"]:
            raise AuthError("Codex sign-in expired: run `codex login` yourself, then repeat. " + ev["error"])
        if proc.returncode != 0 or ev["error"]:
            raise AstraError(f"codex exited {proc.returncode}: {ev['error'] or 'see stderr.txt'}")
        if resume and ev["thread_id"] != resume:
            raise VerificationError(f"asked to resume {resume} but Codex answered on {ev['thread_id']}")
        if not ev["completed"]:
            raise AstraError("the turn did not complete (no turn.completed event)")
        if not answer_file.exists() and ev["answer"]:
            answer_file.write_text(ev["answer"], encoding="utf-8")
        if not answer_file.exists() or not answer_file.read_text(encoding="utf-8").strip():
            raise AstraError("no answer came back")
        rollout = find_rollout(home, ev["thread_id"]) if ev["thread_id"] else None
        if rollout is None:
            raise VerificationError("Codex session file not found; cannot confirm the model")
        meta["rollout"] = str(rollout)
        start = before_lines if rollout == before else 0
        meta["quota"] = read_quota(rollout, start)
        meta["verified"] = verify_rollout(rollout, effort, start)
        meta["ok"] = True
    except AstraError as e:
        meta["error"] = str(e)
        raise
    finally:
        _write_meta(run_dir, meta, t0)
    return run_dir


def _write_meta(run_dir, meta, t0):
    meta["seconds"] = round(time.monotonic() - t0, 1)
    (run_dir / "meta.json").write_text(json.dumps(meta, ensure_ascii=False, indent=2), encoding="utf-8")


def quota_text(q):
    if not q:
        return "unknown"
    f, w = q["five_hour_percent"], q["weekly_percent"]
    return f"5-hour {f[0]}%->{f[1]}%, weekly {w[0]}%->{w[1]}%"


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--task", required=True, help="short name for the record folder")
    ap.add_argument("--brief", required=True, help="markdown file with the question, or - for stdin")
    ap.add_argument("--attach", nargs="*", default=[], help="text files to paste into the prompt")
    ap.add_argument("--effort", default=DEFAULT_EFFORT, choices=EFFORTS)
    ap.add_argument("--resume", help="thread_id of an earlier call to continue in the same thread")
    ap.add_argument("--timeout-min", type=float, default=60)
    ap.add_argument("--out", default=str(DEFAULT_OUT))
    ap.add_argument("--allow-holdout", action="store_true", help="only for the agreed 0039 held-out test")
    a = ap.parse_args(argv)
    if sys.stdout.encoding and sys.stdout.encoding.lower() not in ("utf-8", "utf8"):
        sys.stdout.reconfigure(encoding="utf-8")
    if not a.allow_holdout and a.brief != "-" and (is_holdout(a.brief) or is_holdout(Path(a.brief).resolve())):
        print(f"ASTRA FAILED (HoldoutError): {a.brief} belongs to the held-out match", file=sys.stderr)
        return HoldoutError.exit_code
    brief = sys.stdin.read() if a.brief == "-" else Path(a.brief).read_text(encoding="utf-8")
    try:
        run_dir = run(brief, a.task, a.attach, a.effort, out_root=a.out, resume=a.resume,
                      timeout_s=a.timeout_min * 60, allow_holdout=a.allow_holdout)
    except AstraError as e:
        print(f"ASTRA FAILED ({type(e).__name__}): {e}", file=sys.stderr)
        return e.exit_code
    meta = json.loads((run_dir / "meta.json").read_text(encoding="utf-8"))
    print((run_dir / "answer.md").read_text(encoding="utf-8"))
    u = meta.get("usage", {})
    print(f"\n--- verified {meta['verified']['models']} effort {meta['verified']['effort']} "
          f"sandbox {meta['verified']['sandbox']} | thread {meta['thread_id']} | {meta['seconds']} s | "
          f"in {u.get('input_tokens')} (cached {u.get('cached_input_tokens')}) out {u.get('output_tokens')} | "
          f"Plus quota {quota_text(meta.get('quota'))} | record {run_dir}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    sys.exit(main())
