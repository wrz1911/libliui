#!/usr/bin/env python3
"""Verify Jing goal creation, automatic rounds and completion."""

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
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(
            self.rfile.read(length).decode("utf-8")
        )
        with self.lock:
            type(self).requests.append(request)
            index = len(type(self).requests)

        def tool_call(name: str, arguments: dict) -> dict:
            return {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "",
                            "tool_calls": [
                                {
                                    "id": f"call-{index}",
                                    "type": "function",
                                    "function": {
                                        "name": name,
                                        "arguments": json.dumps(arguments),
                                    },
                                }
                            ],
                        }
                    }
                ]
            }

        def answer(text: str) -> dict:
            return {
                "choices": [
                    {"message": {"role": "assistant", "content": text}}
                ]
            }

        if index == 1:
            response = tool_call(
                "create_goal",
                {"objective": "完成三件检查", "max_goal_rounds": 2},
            )
        elif index == 2:
            response = answer("目标已建立。")
        elif index == 3:
            response = answer("第一轮进展。")
        elif index == 4:
            response = tool_call("update_goal", {"action": "complete"})
        else:
            response = answer("目标已完成。")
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
        print("usage: test_jing_goal.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-goal-")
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
            [sys.argv[1], "--wish", "开始目标", "--quit-after-ms", "5000"],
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
    try:
        database = sqlite3.connect(os.path.join(state.name, "jing.sqlite3"))
        goal_row = database.execute(
            "SELECT goal FROM session_settings LIMIT 1"
        ).fetchone()
        continuation = database.execute(
            "SELECT COUNT(*) FROM events WHERE title = '目标 · 继续'"
        ).fetchone()
        database.close()
    finally:
        state.cleanup()
    if goal_row is None:
        print("Jing did not persist a goal", file=sys.stderr)
        return 1
    goal = json.loads(goal_row[0])
    if goal.get("status") != "completed" or goal.get("round") != 2:
        print(f"unexpected goal state: {goal!r}", file=sys.stderr)
        return 1
    if continuation is None or continuation[0] != 2:
        print(f"unexpected goal continuation count: {continuation!r}",
              file=sys.stderr)
        return 1
    if len(Handler.requests) != 5:
        print(f"unexpected model request count: {len(Handler.requests)}",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
