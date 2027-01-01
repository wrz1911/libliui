#!/usr/bin/env python3
"""Verify JING_FALLBACK_MODELS: the primary model fails (HTTP 503) and the
fallback model answers the same turn."""

from __future__ import annotations

import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    models: list[str] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        model = request.get("model", "")
        with self.lock:
            type(self).models.append(model)
        if model != "backup-model":
            body = b'{"error":{"message":"primary down"}}'
            self.send_response(503)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        emit({"choices": [{"delta": {"content": "备用回答。"}}]})
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_fallback.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-fallback-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    environment = os.environ.copy()
    environment.update(
        {
            "JING_ENDPOINT": f"http://127.0.0.1:{server.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "primary-model",
            "JING_FALLBACK_MODELS": "backup-model",
            "JING_MODEL_RETRY_LIMIT": "0",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    try:
        completed = subprocess.run(
            [sys.argv[1], "--wish", "测试备用模型", "--quit-after-ms", "3000"],
            env=environment,
            timeout=20,
            check=False,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
        )
    finally:
        server.shutdown()
        server.server_close()
    if completed.returncode != 0:
        print(completed.stderr, file=sys.stderr)
        print(f"Jing exited with {completed.returncode}", file=sys.stderr)
        state.cleanup()
        return 1
    try:
        with Handler.lock:
            models = list(Handler.models)
        database = sqlite3.connect(os.path.join(state.name, "jing.sqlite3"))
        assistant = database.execute(
            "SELECT text FROM events WHERE kind = 'assistant' "
            "ORDER BY seq DESC LIMIT 1"
        ).fetchone()
        process = database.execute(
            "SELECT text FROM events WHERE kind = 'process' "
            "AND text LIKE '%切换到备用模型%' ORDER BY seq ASC LIMIT 1"
        ).fetchone()
        database.close()
    finally:
        state.cleanup()
    if models[:2] != ["primary-model", "backup-model"]:
        print(f"unexpected model sequence: {models!r}", file=sys.stderr)
        return 1
    if assistant is None or assistant[0] != "备用回答。":
        print(f"unexpected assistant content: {assistant!r}", file=sys.stderr)
        return 1
    if process is None:
        print("fallback switch event was not recorded in SYS log",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
