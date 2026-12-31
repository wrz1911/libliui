#!/usr/bin/env python3
"""End-to-end RPC test for DS-B1 (GET /models dynamic catalog + cache + window metadata).

Runs a local loopback server serving both GET /models and POST /chat/completions
under an isolated temporary JING_STATE_DIR. No external network calls.
Run: python3 tests/jing/test_jing_model_catalog.py ./build-jing-release/libliui_jing
"""

from __future__ import annotations

import json
import os
import shutil
import stat
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

FAKE_ACCOUNT_TOKEN = "local-catalog-account-token-999"
SPECIAL_WINDOW = 77777


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_model_catalog.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    if not os.path.isfile(binary):
        print(f"binary not found: {binary}", file=sys.stderr)
        return 2

    state_dir = tempfile.mkdtemp(prefix="jing-catalog-test-")
    proc: subprocess.Popen | None = None
    lock = threading.Lock()
    state = {"models_gets": 0, "chat_models": [], "last_usage": {}}

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            if self.path.endswith("/models"):
                auth_ok = (
                    self.headers.get("x-dsh-auth-token") == FAKE_ACCOUNT_TOKEN
                    or self.headers.get("Authorization", "").startswith("Bearer ")
                )
                with lock:
                    state["models_gets"] += 1
                payload = {
                    "object": "list",
                    "data": [
                        {
                            "id": "deepseek-flash",
                            "object": "model",
                            "name": "DeepSeek Flash",
                            "context_window": 1048576,
                            "max_output_tokens": 393216,
                            "input_modalities": ["text", "image"],
                        },
                        {
                            "id": "ds-gray-alpha",
                            "object": "model",
                            "name": "Flash 灰度 Alpha",
                            "context_window": SPECIAL_WINDOW,
                            "max_output_tokens": 8192,
                            "input_modalities": ["text"],
                            "effort": {"supported_levels": ["low", "high"], "default_level": "high"},
                        },
                        {
                            "id": "ds-vision-beta",
                            "object": "model",
                            "name": "Vision Beta",
                            "context_window": 131072,
                            "max_output_tokens": 16384,
                            "input_modalities": ["text", "image"],
                        },
                    ],
                }
                body = json.dumps(payload, ensure_ascii=False).encode("utf-8")
                self.send_response(200 if auth_ok else 401)
                self.send_header("Content-Type", "application/json")
            else:
                body = b"{}"
                self.send_response(404)
                self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
            self.wfile.flush()

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            req_body = json.loads(self.rfile.read(length).decode("utf-8"))
            with lock:
                state["chat_models"].append(req_body.get("model"))
            chunk = {
                "choices": [
                    {"index": 0, "delta": {"content": "目录模型回复"}, "finish_reason": "stop"}
                ],
                "usage": {
                    "prompt_tokens": 12,
                    "completion_tokens": 4,
                    "total_tokens": 16,
                    "prompt_cache_hit_tokens": 0,
                    "prompt_cache_miss_tokens": 12,
                },
            }
            out = ("data: " + json.dumps(chunk, ensure_ascii=False) + "\n\ndata: [DONE]\n\n").encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Content-Length", str(len(out)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(out)
            self.wfile.flush()

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    try:
        account_file = os.path.join(state_dir, "deepseek-account.json")
        with open(account_file, "w", encoding="utf-8") as f:
            json.dump({
                "token": FAKE_ACCOUNT_TOKEN,
                "name": "Catalog Test",
                "issuer": "https://platform.deepseek.com",
            }, f)
        os.chmod(account_file, 0o600)

        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env["JING_STATE_DIR"] = state_dir
        env["JING_ENDPOINT"] = f"http://127.0.0.1:{port}/chat/completions"
        env.pop("JING_MODELS_ENDPOINT", None)
        env.pop("JING_API_KEY", None)
        env.pop("DEEPSEEK_API_KEY", None)
        env["JING_MODEL"] = "deepseek-flash"

        proc = subprocess.Popen(
            [binary, "--mode", "rpc"],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            env=env,
            text=True,
            bufsize=1,
        )

        messages: list[dict] = []
        mlock = threading.Lock()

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
                if isinstance(obj, dict):
                    with mlock:
                        messages.append(obj)

        threading.Thread(target=reader, daemon=True).start()
        assert proc.stdin is not None

        def wait_for(pred, timeout_s: float = 15.0) -> bool:
            deadline = time.monotonic() + timeout_s
            while time.monotonic() < deadline:
                with mlock:
                    if pred(list(messages)):
                        return True
                if proc.poll() is not None:
                    return False
                time.sleep(0.05)
            return False

        failures: list[str] = []
        cache_path = os.path.join(state_dir, "model_catalog_cache.json")

        # 1. 后台启动自动拉取 /models 并落盘缓存
        deadline = time.monotonic() + 8.0
        while time.monotonic() < deadline:
            with lock:
                got_get = state["models_gets"] >= 1
            if got_get and os.path.isfile(cache_path):
                break
            time.sleep(0.1)

        if not os.path.isfile(cache_path):
            failures.append("model_catalog_cache.json was not created after startup /models fetch")
        else:
            mode_bits = stat.S_IMODE(os.stat(cache_path).st_mode)
            raw_cache = open(cache_path, encoding="utf-8").read()
            if FAKE_ACCOUNT_TOKEN in raw_cache:
                failures.append("disk catalog cache contains plaintext account token")
            if "ds-gray-alpha" not in raw_cache:
                failures.append("disk catalog cache does not contain discovered model ds-gray-alpha")
            if mode_bits != 0o600:
                failures.append(f"catalog cache file permission expected 0600 got {oct(mode_bits)}")

        # 2. settings.set 切换到 /models 发现的非内置模型 ds-gray-alpha
        proc.stdin.write(json.dumps({"id": 11, "type": "settings.set", "model": "ds-gray-alpha", "reasoning_effort": "high"}) + "\n")
        proc.stdin.flush()
        ok_r11 = wait_for(lambda ms: any(m.get("type") == "response" and m.get("id") == 11 for m in ms))
        with mlock:
            r11 = next((m for m in messages if m.get("type") == "response" and m.get("id") == 11), None)
        if not ok_r11 or not r11 or not r11.get("ok"):
            failures.append(f"settings.set to discovered ds-gray-alpha failed: {r11}")

        # 3. 发送一轮 prompt，验证模型切换生效且 usage.context_window 来自目录 SPECIAL_WINDOW
        proc.stdin.write(json.dumps({"id": 12, "type": "prompt", "text": "用灰度模型回复"}) + "\n")
        proc.stdin.flush()
        ok_turn = wait_for(lambda ms: any(m.get("type") == "event" and m.get("event") == "turn_finished" for m in ms))
        with mlock:
            usage_events = [m for m in messages if m.get("type") == "event" and m.get("event") == "usage"]
        with lock:
            chat_models = list(state["chat_models"])
        if not ok_turn or not chat_models or chat_models[-1] != "ds-gray-alpha":
            failures.append(f"prompt after model switch did not hit ds-gray-alpha: {chat_models}")
        if not usage_events:
            failures.append("no usage event from dynamic catalog turn")
        else:
            u = json.loads(usage_events[-1]["text"])
            if u.get("context_window") != SPECIAL_WINDOW:
                failures.append(f"usage context_window expected {SPECIAL_WINDOW} from /models metadata, got {u.get('context_window')}")

        # 4. settings.set 显式手填目录外合法模型 id（不硬卡目录）
        proc.stdin.write(json.dumps({"id": 13, "type": "settings.set", "model": "custom/manual-exp:2", "reasoning_effort": "high"}) + "\n")
        proc.stdin.flush()
        wait_for(lambda ms: any(m.get("type") == "response" and m.get("id") == 13 for m in ms))
        with mlock:
            r13 = next((m for m in messages if m.get("type") == "response" and m.get("id") == 13), None)
        if not r13 or not r13.get("ok"):
            failures.append(f"settings.set manual model id outside catalog rejected: {r13}")

        # 5. 非法模型 id（含换行/空格）被拒绝
        proc.stdin.write(json.dumps({"id": 14, "type": "settings.set", "model": "bad\nid", "reasoning_effort": "high"}) + "\n")
        proc.stdin.flush()
        wait_for(lambda ms: any(m.get("type") == "response" and m.get("id") == 14 for m in ms))
        with mlock:
            r14 = next((m for m in messages if m.get("type") == "response" and m.get("id") == 14), None)
        if r14 is None or r14.get("ok") is not False:
            failures.append(f"invalid model id containing newline was not rejected: {r14}")

        try:
            proc.stdin.write(json.dumps({"id": 99, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)

        if failures:
            for f in failures:
                print("FAIL:", f, file=sys.stderr)
            stderr_tail = proc.stderr.read()[-800:] if proc.stderr else ""
            if stderr_tail:
                print("stderr tail:", stderr_tail, file=sys.stderr)
            return 1
        print("PASS: RPC /models startup fetch, disk cache safety, catalog model window & manual model IDs verified")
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
