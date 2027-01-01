#!/usr/bin/env python3
"""Verify Jing's schedule_timer fires a new turn after the current one ends."""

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
        request = json.loads(self.rfile.read(length).decode("utf-8"))
        with self.lock:
            type(self).requests.append(request)
            index = len(type(self).requests)

        if index == 1:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "",
                            "tool_calls": [
                                {
                                    "id": "call-timer",
                                    "type": "function",
                                    "function": {
                                        "name": "schedule_timer",
                                        "arguments": json.dumps(
                                            {
                                                "delay_ms": 700,
                                                "prompt": "定时检查构建",
                                            }
                                        ),
                                    },
                                }
                            ],
                        }
                    }
                ]
            }
        elif index == 2:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "已安排定时器。",
                        }
                    }
                ]
            }
        else:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "定时触发已处理。",
                        }
                    }
                ]
            }
        body = json.dumps(response).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_timer.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-timer-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    environment = os.environ.copy()
    environment.update(
        {
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{server.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    try:
        completed = subprocess.run(
            [sys.argv[1], "--wish", "安排定时器", "--quit-after-ms", "5000"],
            env=environment,
            timeout=25,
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
            requests = list(Handler.requests)
        database = sqlite3.connect(os.path.join(state.name, "jing.sqlite3"))
        fired = database.execute(
            "SELECT COUNT(*) FROM events WHERE title = '定时 · 触发'"
        ).fetchone()
        database.close()
    finally:
        state.cleanup()
    if len(requests) < 3:
        print(
            f"expected a timer-triggered turn, got {len(requests)} requests",
            file=sys.stderr,
        )
        return 1
    second = requests[2]
    messages = second.get("messages", [])
    if not any("定时检查构建" in str(message.get("content", ""))
               for message in messages):
        print("timer prompt missing from the new turn", file=sys.stderr)
        return 1
    if not any("定时触发" in str(message.get("content", ""))
               for message in messages):
        print("timer marker missing from the new turn", file=sys.stderr)
        return 1
    offered = [
        tool.get("function", {}).get("name", "")
        for tool in requests[0].get("tools", [])
    ]
    if "schedule_timer" not in offered:
        print(f"schedule_timer not offered: {offered!r}", file=sys.stderr)
        return 1
    if fired is None or fired[0] != 1:
        print(f"timer event not recorded: {fired!r}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
