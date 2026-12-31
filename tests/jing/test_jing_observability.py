#!/usr/bin/env python3
"""End-to-end RPC test for DS-B7 (request_id/trace_id logging & cache usage fields).

Uses a temporary JING_STATE_DIR and a local loopback fake HTTP model server.
No external network calls. Run:
  python3 tests/jing/test_jing_observability.py ./build-jing-release/libliui_jing
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_observability.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    if not os.path.isfile(binary):
        print(f"binary not found: {binary}", file=sys.stderr)
        return 2

    state_dir = tempfile.mkdtemp(prefix="jing-obs-test-")
    proc: subprocess.Popen | None = None
    calls = {"n": 0}
    lock = threading.Lock()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            self.rfile.read(length)
            with lock:
                calls["n"] += 1
                n = calls["n"]

            if n == 1:
                # Retryable 500 with request/trace IDs
                body = json.dumps({"error": {"message": "temporary upstream hiccup"}}).encode("utf-8")
                self.send_response(500)
                self.send_header("Content-Type", "application/json")
                self.send_header("x-ds-request-id", "rpc-req-fail-001")
                self.send_header("x-ds-trace-id", "rpc-trace-fail-001")
            elif n == 2:
                # Success SSE with hit/miss cache usage and IDs
                chunk = {
                    "choices": [
                        {"index": 0, "delta": {"content": "观测测试回复"}, "finish_reason": "stop"}
                    ],
                    "usage": {
                        "prompt_tokens": 100,
                        "completion_tokens": 6,
                        "total_tokens": 106,
                        "prompt_cache_hit_tokens": 60,
                        "prompt_cache_miss_tokens": 40,
                    },
                }
                body = (
                    "data: " + json.dumps(chunk, ensure_ascii=False) + "\n\ndata: [DONE]\n\n"
                ).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("x-ds-request-id", "rpc-req-ok-002")
                self.send_header("x-ds-trace-id", "rpc-trace-ok-002")
            else:
                # Non-retryable 400 to verify final error carries both IDs
                body = json.dumps({"error": {"message": "bad parameter test"}}).encode("utf-8")
                self.send_response(400)
                self.send_header("Content-Type", "application/json")
                self.send_header("x-ds-request-id", "rpc-req-400-003")
                self.send_header("x-ds-trace-id", "rpc-trace-400-003")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
            self.wfile.flush()

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    try:
        account_file = os.path.join(state_dir, "deepseek-account.json")
        with open(account_file, "w", encoding="utf-8") as f:
            json.dump({
                "token": "local-obs-token-do-not-leak",
                "name": "Obs Test",
                "issuer": "https://platform.deepseek.com",
            }, f)
        os.chmod(account_file, 0o600)

        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env["JING_STATE_DIR"] = state_dir
        env["JING_ENDPOINT"] = f"http://127.0.0.1:{port}/chat/completions"
        env.pop("JING_API_KEY", None)
        env.pop("DEEPSEEK_API_KEY", None)
        env["JING_MODEL"] = "deepseek-flash"
        env["JING_MODEL_RETRY_BACKOFF_MS"] = "10"

        proc = subprocess.Popen(
            [binary, "--mode", "rpc"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
            text=True,
            bufsize=1,
        )

        events: list[dict] = []
        elock = threading.Lock()

        def reader():
            assert proc is not None and proc.stdout is not None
            for line in proc.stdout:
                line = line.strip()
                if not line.startswith("{"):
                    continue
                try:
                    obj = json.loads(line)
                except Exception:
                    continue
                if isinstance(obj, dict) and obj.get("type") == "event":
                    with elock:
                        events.append(obj)

        threading.Thread(target=reader, daemon=True).start()
        assert proc.stdin is not None

        def wait_turn_done(marker_count: int) -> bool:
            deadline = time.monotonic() + 20.0
            while time.monotonic() < deadline:
                with elock:
                    finished = sum(
                        1 for e in events if e.get("event") in ("turn_finished", "turn_cancelled")
                    )
                if finished >= marker_count:
                    return True
                if proc.poll() is not None:
                    return False
                time.sleep(0.05)
            return False

        proc.stdin.write(json.dumps({"id": 1, "type": "prompt", "text": "第一轮观测测试"}) + "\n")
        proc.stdin.flush()
        ok_turn1 = wait_turn_done(1)

        proc.stdin.write(json.dumps({"id": 2, "type": "prompt", "text": "第二轮触发 400"}) + "\n")
        proc.stdin.flush()
        ok_turn2 = wait_turn_done(2)

        try:
            proc.stdin.write(json.dumps({"id": 3, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)

        with elock:
            snapshot_events = list(events)
        with open(account_file, encoding="utf-8") as f:
            after_acct = json.load(f)

        failures: list[str] = []
        if not ok_turn1 or not ok_turn2:
            failures.append(f"turns did not finish in time (t1={ok_turn1}, t2={ok_turn2})")

        retries = [e for e in snapshot_events if e.get("event") == "model_retry"]
        if not retries or "rpc-req-fail-001" not in retries[0].get("text", "") or "rpc-trace-fail-001" not in retries[0].get("text", ""):
            failures.append(f"model_retry event missing first attempt IDs: {retries[:1]}")

        usages = [e for e in snapshot_events if e.get("event") == "usage"]
        if not usages:
            failures.append("no usage event emitted")
        else:
            u = json.loads(usages[0]["text"])
            if u.get("request_id") != "rpc-req-ok-002" or u.get("trace_id") != "rpc-trace-ok-002":
                failures.append(f"usage missing request/trace ID: {u.get('request_id')}, {u.get('trace_id')}")
            if u.get("turn_failed_attempts") != 1:
                failures.append(f"usage turn_failed_attempts expected 1 got {u.get('turn_failed_attempts')}")
            if u.get("cached_prompt_tokens") != 60:
                failures.append(f"usage cached_prompt_tokens expected 60 got {u.get('cached_prompt_tokens')}")

        errors = [e for e in snapshot_events if e.get("event") == "error"]
        if not errors:
            failures.append("expected error event for second turn HTTP 400")
        else:
            et = errors[-1].get("text", "")
            if "rpc-req-400-003" not in et or "rpc-trace-400-003" not in et:
                failures.append(f"final error text missing IDs: {et[:200]}")

        # 500 and 400 must NOT clear the account token, and token must never appear in event text
        if after_acct.get("token") != "local-obs-token-do-not-leak":
            failures.append("non-401 failures wrongly cleared account token")
        for e in snapshot_events:
            if "local-obs-token-do-not-leak" in json.dumps(e, ensure_ascii=False):
                failures.append("account token leaked into RPC event payload")
                break

        if failures:
            for f in failures:
                print("FAIL:", f, file=sys.stderr)
            return 1
        print("PASS: per-attempt request/trace IDs, usage cache fields and error IDs verified over RPC")
        return 0
    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
        try:
            srv.shutdown()
            srv.server_close()
        except Exception:
            pass
        shutil.rmtree(state_dir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
