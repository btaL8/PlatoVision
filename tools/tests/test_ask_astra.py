"""Tests for tools/ask_astra.py with a fake Codex CLI (no network, no account).

    python -I -m unittest discover -s tools/tests -p test_ask_astra.py
"""
import json
import os
import sys
import tempfile
import textwrap
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import ask_astra  # noqa: E402

_real_find_codex = ask_astra.find_codex


def setUpModule():
    # No test may reach the real Codex: every call would spend the owner's ChatGPT allowance.
    def refuse(env=None):
        raise AssertionError("a test tried to run the real Codex CLI")
    ask_astra.find_codex = refuse


def tearDownModule():
    ask_astra.find_codex = _real_find_codex

FAKE_CODEX = textwrap.dedent(r'''
    import json, os, sys
    args = sys.argv[1:]
    prompt = sys.stdin.buffer.read().decode("utf-8")
    open(os.environ["FAKE_PROMPT_OUT"], "w", encoding="utf-8").write(prompt)
    open(os.environ["FAKE_ARGS_OUT"], "w", encoding="utf-8").write(json.dumps(args))
    mode = os.environ.get("FAKE_MODE", "ok")
    thread = "11111111-2222-3333-4444-555555555555"
    out = args[args.index("-o") + 1]
    effort = [a for a in args if a.startswith("model_reasoning_effort=")][0].split("=", 1)[1].strip('"')
    def emit(d):
        sys.stdout.write(json.dumps(d) + "\n")
    emit({"type": "thread.started", "thread_id": thread})
    emit({"type": "turn.started"})
    if mode == "hang":
        sys.stdout.flush()
        import time
        time.sleep(30)
    if mode == "auth":
        msg = "Your access token could not be refreshed. Please log out and sign in again."
        emit({"type": "error", "message": msg})
        emit({"type": "turn.failed", "error": {"message": msg}})
        sys.exit(1)
    emit({"type": "item.completed", "item": {"id": "item_0", "type": "command_execution",
                                             "command": "rg -n rebound docs", "status": "completed"}})
    answer = "  \n" if mode == "empty" else "جواب تجريبي: 32.68"
    emit({"type": "item.completed", "item": {"id": "item_1", "type": "agent_message", "text": answer}})
    if mode != "incomplete":
        emit({"type": "turn.completed", "usage": {"input_tokens": 100, "cached_input_tokens": 40,
                                                  "output_tokens": 7, "reasoning_output_tokens": 3}})
    open(out, "w", encoding="utf-8").write(answer)
    model = "gpt-other" if mode == "wrong_model" else "gpt-6.3-astra"
    sandbox = "workspace-write" if mode == "writable" else "read-only"
    day = os.path.join(os.environ["CODEX_HOME"], "sessions", "2026", "12", "14")
    os.makedirs(day, exist_ok=True)
    with open(os.path.join(day, "rollout-2026-12-14T10-00-00-" + thread + ".jsonl"), "a", encoding="utf-8") as f:
        if "resume" not in args:
            f.write(json.dumps({"type": "session_meta", "payload": {"id": thread, "model_provider": "openai"}}) + "\n")
        f.write(json.dumps({"type": "turn_context", "payload": {"model": model, "effort": effort,
                                                                "sandbox_policy": {"type": sandbox}}}) + "\n")
        f.write(json.dumps({"type": "token_usage_record", "payload": {"model": model}}) + "\n")
        for used in ((9.0, 2.0), (39.0, 7.0)):
            f.write(json.dumps({"type": "event_msg", "payload": {"type": "token_count", "rate_limits": {
                "plan_type": "plus", "primary": {"used_percent": used[0], "window_minutes": 300},
                "secondary": {"used_percent": used[1], "window_minutes": 10080}}}}) + "\n")
''')


class Fixture(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.root = Path(self.tmp.name)
        self.repo = self.root / "repo"
        (self.repo / "docs" / "collab").mkdir(parents=True)
        (self.repo / "docs" / "collab" / "SHARED-MEMORY.md").write_text("# memory\n", encoding="utf-8")
        self.codex_home = self.root / "codex-home"
        self.codex_home.mkdir()
        self.fake = self.root / "fake_codex.py"
        self.fake.write_text(FAKE_CODEX, encoding="utf-8")
        self.prompt_out = self.root / "prompt_seen.txt"
        self.args_out = self.root / "args_seen.json"
        self.env = {"CODEX_HOME": str(self.codex_home), "FAKE_PROMPT_OUT": str(self.prompt_out),
                    "FAKE_ARGS_OUT": str(self.args_out)}

    def tearDown(self):
        self.tmp.cleanup()

    def run_fake(self, mode="ok", effort="high", attachments=(), resume=None):
        env = dict(os.environ, **self.env, FAKE_MODE=mode)
        return ask_astra.run(brief="احسب زاوية الارتداد", task="Rebound Test", attachments=list(attachments),
                             effort=effort, repo=self.repo, out_root=self.root / "runs",
                             codex=[sys.executable, "-I", str(self.fake)], codex_home=self.codex_home,
                             env=env, resume=resume)


class CommandTests(unittest.TestCase):
    def test_new_thread_is_read_only_astra_reading_prompt_from_stdin(self):
        cmd = ask_astra.build_command(["codex"], Path("C:/repo"), "max", Path("C:/out/answer.md"))
        self.assertEqual(cmd[:2], ["codex", "exec"])
        self.assertIn("gpt-6.3-astra", cmd[cmd.index("-m") + 1])
        self.assertEqual(cmd[cmd.index("-s") + 1], "read-only")
        self.assertIn('sandbox_mode="read-only"', cmd)
        self.assertIn('model_reasoning_effort="max"', cmd)
        self.assertIn("--json", cmd)
        self.assertEqual(cmd[-1], "-")
        self.assertFalse(any("dangerously" in a or a == "--add-dir" for a in cmd))

    def test_resume_keeps_read_only_through_config(self):
        cmd = ask_astra.build_command(["codex"], Path("C:/repo"), "high", Path("C:/out/a.md"), resume_thread="abc")
        self.assertEqual(cmd[:4], ["codex", "exec", "resume", "abc"])
        self.assertIn('sandbox_mode="read-only"', cmd)
        self.assertEqual(cmd[-1], "-")

    def test_effort_outside_the_allowed_list_is_refused(self):
        for effort in ("ultra", "persistent", "huge"):
            with self.assertRaises(ValueError):
                ask_astra.build_command(["codex"], Path("C:/repo"), effort, Path("C:/out/a.md"))


class FindCodexTests(unittest.TestCase):
    def test_env_override_wins(self):
        with tempfile.TemporaryDirectory() as d:
            exe = Path(d) / "codex.exe"
            exe.write_bytes(b"")
            self.assertEqual(_real_find_codex({"CODEX_EXE": str(exe)}), [str(exe)])

    def test_missing_override_is_an_error(self):
        with self.assertRaises(ask_astra.AstraError):
            _real_find_codex({"CODEX_EXE": "C:/nowhere/codex.exe"})


class PromptTests(Fixture):
    def test_prompt_points_at_shared_memory_and_carries_brief_and_attachment(self):
        data = self.repo / "strokes.csv"
        data.write_text("id,deg\n1,30\n", encoding="utf-8")
        prompt = ask_astra.build_prompt("راجع القانون", [data], self.repo)
        self.assertIn("docs/collab/SHARED-MEMORY.md", prompt)
        self.assertIn("راجع القانون", prompt)
        self.assertIn("strokes.csv", prompt)
        self.assertIn("1,30", prompt)

    def test_holdout_match_is_refused_unless_allowed(self):
        held = self.repo / "قيم-0039.csv"
        held.write_text("x\n", encoding="utf-8")
        with self.assertRaises(ask_astra.HoldoutError):
            ask_astra.build_prompt("x", [held], self.repo)
        self.assertIn("قيم-0039.csv", ask_astra.build_prompt("x", [held], self.repo, allow_holdout=True))

    def test_brief_counts_toward_the_budget(self):
        with self.assertRaises(ask_astra.AstraError):
            ask_astra.build_prompt("b" * (ask_astra.MAX_ATTACH_CHARS + 1), [], self.repo)

    def test_brief_file_from_the_holdout_match_is_refused(self):
        brief = self.repo / "قيم-0039-brief.md"
        brief.write_text("x", encoding="utf-8")
        code = ask_astra.main(["--task", "t", "--brief", str(brief), "--out", str(self.root / "runs")])
        self.assertEqual(code, ask_astra.HoldoutError.exit_code)
        self.assertFalse((self.root / "runs").exists())

    def test_attachments_over_budget_are_refused(self):
        big = self.repo / "big.txt"
        big.write_text("a" * (ask_astra.MAX_ATTACH_CHARS + 1), encoding="utf-8")
        with self.assertRaises(ask_astra.AstraError):
            ask_astra.build_prompt("x", [big], self.repo)


class EventTests(unittest.TestCase):
    def test_success_events_give_thread_answer_usage_and_commands(self):
        lines = [json.dumps(e) for e in (
            {"type": "thread.started", "thread_id": "t1"},
            {"type": "item.completed", "item": {"type": "command_execution", "command": "rg x"}},
            {"type": "item.completed", "item": {"type": "agent_message", "text": "first"}},
            {"type": "item.completed", "item": {"type": "agent_message", "text": "final"}},
            {"type": "turn.completed", "usage": {"input_tokens": 5, "output_tokens": 2}})]
        ev = ask_astra.parse_events(lines + ["not json"])
        self.assertEqual(ev["thread_id"], "t1")
        self.assertEqual(ev["answer"], "final")
        self.assertEqual(ev["usage"]["input_tokens"], 5)
        self.assertEqual(ev["commands"], ["rg x"])
        self.assertIsNone(ev["error"])

    def test_a_new_turn_after_a_completed_one_must_complete_too(self):
        lines = [json.dumps(e) for e in ({"type": "turn.started"}, {"type": "turn.completed", "usage": {}},
                                         {"type": "turn.started"})]
        self.assertFalse(ask_astra.parse_events(lines)["completed"])

    def test_refresh_failure_is_classed_as_sign_in(self):
        ev = ask_astra.parse_events([json.dumps({"type": "turn.failed", "error": {
            "message": "Your access token could not be refreshed. Please log out and sign in again."}})])
        self.assertTrue(ev["auth_error"])


class RolloutTests(Fixture):
    def write_rollout(self, model="gpt-6.3-astra", effort="high", sandbox="read-only"):
        day = self.codex_home / "sessions" / "2026" / "12" / "14"
        day.mkdir(parents=True, exist_ok=True)
        path = day / "rollout-2026-12-14T10-00-00-abc.jsonl"
        rows = [{"type": "session_meta", "payload": {"id": "abc"}},
                {"type": "turn_context", "payload": {"model": model, "effort": effort,
                                                     "sandbox_policy": {"type": sandbox}}},
                {"type": "token_usage_record", "payload": {"model": model}}]
        path.write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
        return path

    def test_rollout_is_found_and_verified(self):
        path = self.write_rollout()
        self.assertEqual(ask_astra.find_rollout(self.codex_home, "abc"), path)
        got = ask_astra.verify_rollout(path, "high")
        self.assertEqual(got["models"], ["gpt-6.3-astra"])
        self.assertEqual(got["sandbox"], ["read-only"])

    def test_turn_context_missing_its_model_fails_even_if_another_record_has_it(self):
        path = self.write_rollout()
        rows = [json.loads(l) for l in path.read_text(encoding="utf-8").splitlines()]
        del rows[1]["payload"]["model"]
        path.write_text("".join(json.dumps(r) + "\n" for r in rows), encoding="utf-8")
        with self.assertRaises(ask_astra.VerificationError):
            ask_astra.verify_rollout(path, "high")

    def test_wrong_model_effort_or_sandbox_fails_verification(self):
        for kwargs in ({"model": "gpt-6-luna"}, {"effort": "low"}, {"sandbox": "workspace-write"}):
            path = self.write_rollout(**kwargs)
            with self.subTest(**kwargs), self.assertRaises(ask_astra.VerificationError):
                ask_astra.verify_rollout(path, "high")


class RunTests(Fixture):
    def test_run_sends_prompt_on_stdin_and_keeps_a_verified_record(self):
        run_dir = self.run_fake(effort="max")
        self.assertIn("احسب زاوية الارتداد", self.prompt_out.read_text(encoding="utf-8"))
        self.assertEqual((run_dir / "answer.md").read_text(encoding="utf-8"), "جواب تجريبي: 32.68")
        meta = json.loads((run_dir / "meta.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["verified"]["models"], ["gpt-6.3-astra"])
        self.assertEqual(meta["verified"]["effort"], ["max"])
        self.assertEqual(meta["thread_id"], "11111111-2222-3333-4444-555555555555")
        self.assertEqual(meta["usage"]["output_tokens"], 7)
        self.assertEqual(meta["commands"], ["rg -n rebound docs"])
        self.assertIn("rebound-test", run_dir.name)
        self.assertTrue((run_dir / "prompt.md").exists())

    def test_sign_in_failure_raises_and_still_keeps_the_record(self):
        with self.assertRaises(ask_astra.AuthError):
            self.run_fake(mode="auth")
        runs = list((self.root / "runs").iterdir())
        self.assertEqual(len(runs), 1)
        self.assertFalse(json.loads((runs[0] / "meta.json").read_text(encoding="utf-8"))["ok"])

    def test_answer_from_another_model_or_writable_sandbox_is_rejected(self):
        for mode in ("wrong_model", "writable"):
            with self.subTest(mode=mode), self.assertRaises(ask_astra.VerificationError):
                self.run_fake(mode=mode)

    def test_turn_without_completion_is_rejected(self):
        with self.assertRaises(ask_astra.AstraError):
            self.run_fake(mode="incomplete")

    def test_empty_answer_is_rejected(self):
        with self.assertRaises(ask_astra.AstraError):
            self.run_fake(mode="empty")

    def test_resume_that_comes_back_on_another_thread_is_rejected(self):
        with self.assertRaises(ask_astra.VerificationError):
            self.run_fake(resume="99999999-0000-0000-0000-000000000000")

    def test_quota_used_by_the_call_is_recorded(self):
        meta = json.loads((self.run_fake() / "meta.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["quota"]["plan"], "plus")
        self.assertEqual(meta["quota"]["five_hour_percent"], [9.0, 39.0])
        self.assertEqual(meta["quota"]["weekly_percent"], [2.0, 7.0])

    def test_timeout_keeps_a_record_with_the_thread(self):
        env = dict(os.environ, **self.env, FAKE_MODE="hang")
        with self.assertRaises(ask_astra.AstraTimeout):
            ask_astra.run(brief="x", task="hang", repo=self.repo, out_root=self.root / "runs",
                          codex=[sys.executable, "-I", str(self.fake)], codex_home=self.codex_home, env=env,
                          timeout_s=3)
        meta = json.loads(next((self.root / "runs").iterdir()).joinpath("meta.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["thread_id"], "11111111-2222-3333-4444-555555555555")

    def test_git_state_is_read_before_the_record_is_written(self):
        import subprocess
        for cmd in (["init", "-q"], ["add", "-A"], ["-c", "user.name=t", "-c", "user.email=t@t", "commit", "-qm", "x"]):
            subprocess.run(["git", "-C", str(self.repo), *cmd], check=True)
        env = dict(os.environ, **self.env, FAKE_MODE="ok")
        run_dir = ask_astra.run(brief="x", task="git", repo=self.repo, out_root=self.repo / "runs",
                                codex=[sys.executable, "-I", str(self.fake)], codex_home=self.codex_home, env=env)
        self.assertIs(json.loads((run_dir / "meta.json").read_text(encoding="utf-8"))["git_dirty"], False)

    def test_resume_continues_the_given_thread(self):
        self.run_fake(resume="11111111-2222-3333-4444-555555555555")
        args = json.loads(self.args_out.read_text(encoding="utf-8"))
        self.assertEqual(args[:3], ["exec", "resume", "11111111-2222-3333-4444-555555555555"])

    def test_resume_at_another_effort_checks_only_the_new_turn(self):
        thread = "11111111-2222-3333-4444-555555555555"
        self.run_fake(effort="max")
        run_dir = self.run_fake(effort="high", resume=thread)
        meta = json.loads((run_dir / "meta.json").read_text(encoding="utf-8"))
        self.assertEqual(meta["verified"]["effort"], ["high"])


if __name__ == "__main__":
    unittest.main()
