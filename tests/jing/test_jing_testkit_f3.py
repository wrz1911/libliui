#!/usr/bin/env python3
"""F3 end-to-end acceptance for testkit, desktop isolation, logs and repro packs.

Verifies all four F3 acceptance criteria on real libliui_jing:
1. With ambient WAYLAND_DISPLAY=wayland-1, smoke runs on its own virtual KWin
   socket and formal jing.sqlite3 mtime stays unchanged;
2. A repro pack containing both act and model turns replays in a fresh sandbox
   with 0 ledger error and matching key World state (non-zero tokens recorded);
3. In a forced 503 -> stream-abort scenario, model request, retry and stream_broken
   logs share one non-empty (session_id, turn_id, request_id) chain;
4. Millisecond timeout settings (JING_MODEL_FIRST_BYTE_TIMEOUT_MS) trigger
   timeout+retry fast without any time.control dependency.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import time
import traceback
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit import FakeModelServer, LapWorld, VirtualKWinSandbox
from testkit.repro_pack import record_repro, replay_repro


def check_desktop_isolation(jing_bin: str) -> None:
    formal_db = Path.home() / ".local" / "state" / "libliui" / "jing" / "jing.sqlite3"
    before_mtime = formal_db.stat().st_mtime_ns if formal_db.exists() else None

    env = dict(os.environ)
    env["WAYLAND_DISPLAY"] = "wayland-1"
    env.pop("JING_STATE_DIR", None)
    env.pop("JING_TEST_USE_CURRENT_DISPLAY", None)
    env.pop("JING_TEST_IN_KWIN_SANDBOX", None)
    p = subprocess.run(
        [sys.executable, str(Path(__file__).with_name("test_jing_smoke.py")), jing_bin],
        env=env, capture_output=True, text=True, timeout=45,
    )
    assert p.returncode == 0, f"smoke under ambient wayland-1 failed: {p.stdout}\n{p.stderr}"
    after_mtime = formal_db.stat().st_mtime_ns if formal_db.exists() else None
    assert after_mtime == before_mtime, (
        f"formal jing.sqlite3 mtime changed ({before_mtime} -> {after_mtime})"
    )
    print("[PASS] F3-1 ambient WAYLAND_DISPLAY=wayland-1 ignored; smoke on sandbox socket; formal DB mtime unchanged")


def check_millisecond_timeouts(jing_bin: str) -> None:
    calls = {"n": 0}

    def slow_handler(req, index, ctx):
        calls["n"] += 1
        if calls["n"] <= 2:
            # Sleep past first-byte timeout (80ms) before responding.
            time.sleep(0.35)
            return {"content": "这次应该已经超时了", "format": "json"}
        return {"content": "毫秒超时后恢复成功", "format": "json"}

    with FakeModelServer(handler=slow_handler) as model, tempfile.TemporaryDirectory(prefix="jing-f3-ms-") as tmp:
        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env.pop("WAYLAND_SOCKET", None)
        env.update({
            "JING_STATE_DIR": os.path.join(tmp, "state"),
            "JING_WORKSPACE": os.path.join(tmp, "ws"),
            "JING_ENDPOINT": model.endpoint,
            "JING_API_KEY": "fake-ms",
            "JING_MODEL": "deepseek-flash",
            "JING_MODEL_FIRST_BYTE_TIMEOUT_MS": "80",
            "JING_MODEL_RETRY_LIMIT": "3",
            "JING_MODEL_RETRY_BACKOFF_MS": "20",
            "JING_MODEL_RETRY_MAX_BACKOFF_MS": "40",
            "JING_DESKTOP_NOTIFY": "0",
        })
        proc = subprocess.Popen(
            [jing_bin, "--mode", "rpc"], env=env,
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
        )
        stderr_lines: list[str] = []
        import threading

        def drain_err() -> None:
            for line in proc.stderr:
                stderr_lines.append(line)

        threading.Thread(target=drain_err, daemon=True).start()
        t0 = time.monotonic()
        try:
            proc.stdin.write(json.dumps({"type": "prompt", "text": "触发毫秒首字节超时重试"}) + "\n")
            proc.stdin.flush()
            got_turn_end = False
            final_text = ""
            deadline = time.monotonic() + 15.0
            while time.monotonic() < deadline:
                line = proc.stdout.readline()
                if not line:
                    break
                try:
                    msg = json.loads(line)
                except json.JSONDecodeError:
                    continue
                if msg.get("event") == "assistant_message":
                    final_text = str(msg.get("text", ""))
                if msg.get("event") == "turn_finished":
                    got_turn_end = True
                    break
            elapsed = time.monotonic() - t0
            assert got_turn_end, f"turn did not finish in time: final={final_text} err={''.join(stderr_lines)[-600:]}"
            assert elapsed < 12.0, f"timeout retry took unexpectedly long: {elapsed:.2f}s"
            assert calls["n"] >= 3, (
                f"first-byte timeout did not trigger expected retries (requests={calls['n']})"
            )
            assert "毫秒超时后恢复成功" in final_text, f"expected recovered reply, got: {final_text!r}"
        finally:
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=4)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=3)
    print(f"[PASS] F3-4 millisecond first-byte timeout (80ms) drove {calls['n']} model attempts and recovered in {elapsed:.2f}s")


def check_stream_broken_log_chain(jing_bin: str) -> None:
    def abort_handler(req, index, ctx):
        if index == 1:
            return {"status": 503, "body": {"error": {"message": "fake 503 overload"}}}
        if index == 2:
            # HTTP 200 SSE stream that aborts mid-stream (no [DONE]).
            return {"content": "前半段断流内容未写完", "abort": True}
        return {"content": "断流后续完整回答"}

    with VirtualKWinSandbox() as sb, FakeModelServer(handler=abort_handler) as model:
        with tempfile.TemporaryDirectory(prefix="jing-f3-logchain-") as tmp:
            state = os.path.join(tmp, "state")
            stderr_path = os.path.join(tmp, "stderr.log")
            sock = os.path.join(tmp, "agency.sock")
            env = sb.wrapped_env()
            env.update({
                "JING_STATE_DIR": state,
                "JING_WORKSPACE": os.path.join(tmp, "ws"),
                "JING_ENDPOINT": model.endpoint,
                "JING_API_KEY": "fake-abort",
                "JING_MODEL": "deepseek-flash",
                "JING_MODEL_RETRY_LIMIT": "3",
                "JING_MODEL_RETRY_BACKOFF_MS": "20",
                "JING_MODEL_RETRY_MAX_BACKOFF_MS": "40",
                "JING_DESKTOP_NOTIFY": "0",
            })
            err_f = open(stderr_path, "wb")
            proc = subprocess.Popen(
                [jing_bin, "--agency", sock],
                env=env, stdin=subprocess.DEVNULL, stdout=err_f, stderr=subprocess.STDOUT,
            )
            w = None
            try:
                sb.assert_process_on_sandbox(proc.pid)
                w = LapWorld(sock, timeout=15.0, connect_timeout=15.0)
                time.sleep(0.6)
                w.command("wish.submit", {"text": "断流日志链测试请求"})

                deadline = time.monotonic() + 15.0
                text = ""
                while time.monotonic() < deadline:
                    time.sleep(0.2)
                    text = Path(stderr_path).read_text(encoding="utf-8", errors="replace")
                    if "turn.end" in text and ("model.stream_broken" in text):
                        break
                time.sleep(0.6)  # allow async logger tail to flush
                text = Path(stderr_path).read_text(encoding="utf-8", errors="replace")

                def fields(line: str) -> tuple[str, str, str]:
                    sid = turn = req = ""
                    for tok in line.split():
                        if tok.startswith("sid="):
                            sid = tok[4:]
                        elif tok.startswith("turn="):
                            turn = tok[5:]
                        elif tok.startswith("req="):
                            req = tok[4:]
                    return sid, turn, req

                lines = [l for l in text.splitlines() if "turn=" in l]
                by_turn: dict[str, list[str]] = {}
                for l in lines:
                    _, t, _ = fields(l)
                    if t.startswith("t-"):
                        by_turn.setdefault(t, []).append(l)

                found_chain = None
                for t_id, t_lines in by_turn.items():
                    starts = [l for l in t_lines if "model.request.start" in l]
                    retries = [l for l in t_lines if "model.retry" in l]
                    brokens = [l for l in t_lines if "model.stream_broken" in l]
                    if starts and retries and brokens:
                        sids = {fields(l)[0] for l in starts + retries + brokens}
                        reqs = {fields(l)[2] for l in starts + retries + brokens}
                        if len(sids) == 1 and "" not in sids and len(reqs) == 1 and "" not in reqs:
                            found_chain = (t_id, next(iter(sids)), next(iter(reqs)), len(starts), len(retries), len(brokens))
                            break

                assert found_chain is not None, (
                    "No single (sid, turn, req) chain linked request + retry + stream_broken!\n"
                    + "\n".join(l for l in lines if "model." in l)[:3000]
                )
                print(
                    f"[PASS] F3-3 stream-broken log chain unified: turn={found_chain[0]} sid={found_chain[1]} req={found_chain[2]} "
                    f"(start={found_chain[3]}, retry={found_chain[4]}, broken={found_chain[5]})"
                )
                # Fake model ledger honesty: aborted stream never recorded as completed.
                assert all(c["index"] != 2 for c in model.completed_requests), (
                    f"aborted stream wrongly counted in completed_requests: {model.completed_requests}"
                )
            finally:
                if w is not None:
                    w.close()
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=4)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait(timeout=3)
                err_f.close()


def check_repro_pack_roundtrip(jing_bin: str) -> None:
    with tempfile.TemporaryDirectory(prefix="jing-f3-repro-pack-") as tmp:
        pack_dir = os.path.join(tmp, "pack")
        steps = [
            {"method": "act", "params": {"node": "jing.wish", "action": "set_text", "args": {"text": "复现包草稿保留"}}, "delay_ms": 150},
            {"method": "command", "params": {"name": "permission.set", "args": {"mode": "workspace_write"}}, "delay_ms": 150},
            {"method": "command", "params": {"name": "wish.submit", "args": {"text": "复现包模型回合输入"}}, "delay_ms": 200},
        ]
        rec = record_repro(
            jing_bin, steps, pack_dir,
            default_reply="复现包模型固定回答内容",
            settle_ms=4500,
        )
        required_files = [
            "meta.json", "steps.jsonl", "events.jsonl", "model_trace.jsonl",
            "stderr.log", "usage_ledger.json", "final_world_summary.json",
        ]
        for fn in required_files:
            fp = Path(pack_dir) / fn
            assert fp.exists(), f"repro pack missing required file: {fn}"
        assert (Path(pack_dir) / "model_trace.jsonl").stat().st_size > 0, "model trace is empty"
        assert rec["ledger"]["row_count"] >= 1 and rec["ledger"]["prompt_tokens"] > 0, (
            f"recorded ledger has no positive token rows (premise failed): {rec['ledger']}"
        )

        rep = replay_repro(pack_dir, jing_bin)
        assert rep["ok"], f"repro replay mismatch: {json.dumps(rep, ensure_ascii=False, indent=2)[:2500]}"
        assert rep["model_calls_replayed"] == rep["traces_recorded"] >= 1, rep
        assert all(v == 0 for v in rep["ledger_error"].values()), rep["ledger_error"]
        assert rep["ledger_replay"]["prompt_tokens"] == rec["ledger"]["prompt_tokens"] > 0
        print(
            f"[PASS] F3-2 repro pack roundtrip exact: ledger={rep['ledger_replay']} error={rep['ledger_error']} "
            f"world_match={rep['world_match']} model_calls={rep['model_calls_replayed']}"
        )


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_testkit_f3.py <jing>", file=sys.stderr)
        return 2
    if os.environ.get("LIBLIUI_EXPECT_PNG") == "1":
        pass
    import shutil
    if shutil.which("kwin_wayland") is None:
        print("SKIP: kwin_wayland not installed for F3 sandbox acceptance")
        return 0
    jing_bin = sys.argv[1]
    try:
        check_desktop_isolation(jing_bin)
        check_millisecond_timeouts(jing_bin)
        check_stream_broken_log_chain(jing_bin)
        check_repro_pack_roundtrip(jing_bin)
    except Exception as error:
        traceback.print_exc()
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    print("F3 testkit & logging & repro-pack acceptance all passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
