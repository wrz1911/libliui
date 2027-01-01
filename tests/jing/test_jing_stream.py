#!/usr/bin/env python3
"""Verify Jing's streaming Chat Completions path with a local SSE server."""

from __future__ import annotations

import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        with self.lock:
            type(self).requests.append(request)
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        long_reasoning = "先分析一下请求。" + "细节" * 7000 + "推理结束。"
        emit({"choices": [{"delta": {"reasoning_content": long_reasoning}}]})
        time.sleep(0.05)
        emit({"choices": [{"delta": {"content": "流式"}}]})
        time.sleep(0.05)
        emit({"choices": [{"delta": {"content": "回答。"}}]})
        time.sleep(0.05)
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_stream.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-stream-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
    environment = os.environ.copy()
    environment.update(
        {
            "JING_ENDPOINT": f"http://127.0.0.1:{server.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    try:
        completed = subprocess.run(
            [sys.argv[1], "--wish", "测试流式回答", "--quit-after-ms", "4000"],
            env=environment,
            timeout=20,
            check=False,
            stdout=subprocess.PIPE,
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
    with Handler.lock:
        requests = list(Handler.requests)
    if not requests or requests[0].get("stream") is not True:
        print("Jing did not request a streaming completion", file=sys.stderr)
        state.cleanup()
        return 1
    try:
        database = sqlite3.connect(os.path.join(state.name, "jing.sqlite3"))
        row = database.execute(
            "SELECT text FROM events WHERE kind = 'assistant' "
            "ORDER BY seq DESC LIMIT 1"
        ).fetchone()
        process = database.execute(
            "SELECT title, text FROM events WHERE kind = 'process' "
            "ORDER BY seq ASC LIMIT 1"
        ).fetchone()
        database.close()
    finally:
        state.cleanup()
    if row is None or row[0] != "流式回答。":
        print(f"unexpected streamed assistant content: {row!r}", file=sys.stderr)
        return 1
    if (
        process is None
        or process[0] != "思考过程"
        or "先分析一下请求。" not in process[1]
        or "推理结束。" not in process[1]
    ):
        print(f"unexpected persisted process entry: {process!r}", file=sys.stderr)
        return 1
    process_bytes = len(process[1].encode("utf-8"))
    if (
        process_bytes <= 16384
        or "已截断" in process[1]
        or "[artifact" in process[1]
    ):
        print(
            f"process entry was truncated ({process_bytes} bytes)",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
