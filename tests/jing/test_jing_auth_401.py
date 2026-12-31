#!/usr/bin/env python3
"""Verify Jing RPC handles HTTP 401 by invalidating matching account token.

Uses a temporary JING_STATE_DIR and a local fake HTTP server returning 401.
Never touches the user's real state directory or sends any external request.
Run: python3 tests/jing/test_jing_auth_401.py ./build-jing-release/libliui_jing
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
        print("usage: test_jing_auth_401.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    if not os.path.isfile(binary):
        print(f"binary not found: {binary}", file=sys.stderr)
        return 2

    state_dir = tempfile.mkdtemp(prefix="jing-auth-401-test-")
    proc: subprocess.Popen | None = None
    stale_token = "local-stale-test-token-xyz-98765"
    token_sent = threading.Event()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):  # silence test server logs
            pass

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            self.rfile.read(length)
            auth = self.headers.get("x-dsh-auth-token", "")
            if auth == stale_token:
                token_sent.set()
            body = json.dumps({"error": {"message": "Unauthorized: token rejected"}}).encode()
            self.send_response(401)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    server_thread = threading.Thread(target=srv.serve_forever, daemon=True)
    server_thread.start()

    try:
        account_file = os.path.join(state_dir, "deepseek-account.json")
        account_data = {
            "token": stale_token,
            "name": "Local Test",
            "contact": "test@example.invalid",
            "issuer": "https://platform.deepseek.com",
        }
        with open(account_file, "w", encoding="utf-8") as f:
            json.dump(account_data, f)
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

        lines: list[str] = []
        lock = threading.Lock()
        stop_reader = threading.Event()

        def reader():
            assert proc is not None and proc.stdout is not None
            for line in proc.stdout:
                with lock:
                    lines.append(line)
                if stop_reader.is_set():
                    break

        rt = threading.Thread(target=reader, daemon=True)
        rt.start()

        assert proc.stdin is not None
        proc.stdin.write(json.dumps({"id": 1, "type": "prompt", "text": "触发 401 鉴权测试"}) + "\n")
        proc.stdin.flush()

        deadline = time.monotonic() + 15.0
        got_turn_end = False
        while time.monotonic() < deadline:
            with lock:
                joined = "".join(lines)
            if "turn_finished" in joined or "turn_cancelled" in joined:
                got_turn_end = True
                break
            if proc.poll() is not None:
                break
            time.sleep(0.1)

        try:
            proc.stdin.write(json.dumps({"id": 2, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)
        stop_reader.set()
        time.sleep(0.1)

        stderr_text = proc.stderr.read() if proc.stderr else ""
        srv.shutdown()
        srv.server_close()

        with open(account_file, encoding="utf-8") as f:
            after = json.load(f)

        with lock:
            output = "".join(lines)

        failures = []
        if not token_sent.is_set():
            failures.append("fake server never received x-dsh-auth-token (account token path not exercised)")
        if after.get("token", "") != "":
            failures.append("expired account token was not cleared from deepseek-account.json after 401")
        reason = after.get("auth_invalid_reason", "")
        if "401" not in reason:
            failures.append("persisted auth_invalid_reason missing or lacks 401 hint")
        if "鉴权失败" not in output:
            failures.append("RPC output lacks localized 鉴权失败 message")
        if not got_turn_end:
            failures.append("RPC turn did not reach turn_finished")

        if failures:
            print("FAIL:", file=sys.stderr)
            for item in failures:
                print(" -", item, file=sys.stderr)
            print("stderr tail:", stderr_text[-1500:], file=sys.stderr)
            return 1

        print("PASS: 401 cleared matching account token safely, persisted reason and localized error emitted")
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
