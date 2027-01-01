#!/usr/bin/env python3
"""Verify Jing's ask_user_question modal and World choice path."""

from __future__ import annotations

import importlib.util
import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


def load_agency_helpers():
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
    import testkit
    return testkit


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
        if index == 1:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "",
                            "tool_calls": [
                                {
                                    "id": "ask-1",
                                    "type": "function",
                                    "function": {
                                        "name": "ask_user_question",
                                        "arguments": json.dumps(
                                            {
                                                "header": "选择分支",
                                                "question": "接下来先走哪条路？",
                                                "options": [
                                                    {
                                                        "label": "先检查现状",
                                                        "description": "只读检查",
                                                    },
                                                    {"label": "直接修改"},
                                                ],
                                            },
                                            ensure_ascii=False,
                                        ),
                                    },
                                }
                            ],
                        }
                    }
                ]
            }
        elif index == 3:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "",
                            "tool_calls": [
                                {
                                    "id": "ask-free",
                                    "type": "function",
                                    "function": {
                                        "name": "ask_user_question",
                                        "arguments": json.dumps(
                                            {
                                                "header": "自由回答",
                                                "question": "还有什么补充？",
                                                "allow_free_text": True,
                                                "options": [
                                                    {"label": "无需补充"},
                                                ],
                                            },
                                            ensure_ascii=False,
                                        ),
                                    },
                                }
                            ],
                        }
                    }
                ]
            }
        else:
            tool_text = ""
            for message in reversed(request.get("messages", [])):
                if message.get("role") == "tool":
                    tool_text = str(message.get("content", ""))
                    break
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "收到选择。" + tool_text,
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
        print("usage: test_jing_ask.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-ask-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    socket_path = os.path.join(state.name, "jing.sock")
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
    process = subprocess.Popen(
        [sys.argv[1], "--agency", socket_path],
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    agent = None
    try:
        sock = helpers.connect_with_retry(
            socket_path, time.monotonic() + 8
        )
        agent = helpers.Agent(sock)
        agent.call(
            "session.hello",
            {"protocol": "libliui-agency/0.3", "profile": "agent"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.window" for node in value
            ),
            time.monotonic() + 8,
            "window",
        )
        response = agent.call(
            "command",
            {"name": "wish.submit", "args": {"text": "请给我选择"}},
        )
        if not response.get("result", {}).get("result", {}).get(
            "submitted"
        ):
            print(f"wish.submit failed: {response}", file=sys.stderr)
            return 1
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.question" for node in value
            ),
            time.monotonic() + 8,
            "question dialog",
        )
        ids = {str(node.get("id", "")) for node in nodes}
        if not {
            "jing.question",
            "jing.question.option.0",
            "jing.question.option.1",
            "jing.question.skip",
        } <= ids:
            print(f"question nodes are incomplete: {sorted(ids)}",
                  file=sys.stderr)
            return 1
        agent.call(
            "act",
            {"node": "jing.question.option.0", "action": "invoke"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: not any(
                node.get("id") == "jing.question" for node in value
            )
            and any(
                node.get("id") == "jing.status"
                and node.get("value") == "待命"
                for node in value
            ),
            time.monotonic() + 8,
            "question answered",
        )
        response = agent.call(
            "command",
            {"name": "wish.submit", "args": {"text": "请自由回答"}},
        )
        if not response.get("result", {}).get("result", {}).get(
            "submitted"
        ):
            print(f"free wish.submit failed: {response}", file=sys.stderr)
            return 1
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.question.text" for node in value
            )
            and any(
                node.get("id") == "jing.question.submit"
                for node in value
            ),
            time.monotonic() + 8,
            "free-text question dialog",
        )
        ids = {str(node.get("id", "")) for node in nodes}
        if not {
            "jing.question.text",
            "jing.question.submit",
        } <= ids:
            print(f"free question nodes are incomplete: {sorted(ids)}",
                  file=sys.stderr)
            return 1
        agent.call(
            "act",
            {
                "node": "jing.question.text",
                "action": "set_text",
                "args": {"text": "自定义回答"},
            },
        )
        agent.call(
            "act",
            {"node": "jing.question.submit", "action": "invoke"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: not any(
                node.get("id") == "jing.question" for node in value
            )
            and any(
                node.get("id") == "jing.status"
                and node.get("value") == "待命"
                for node in value
            ),
            time.monotonic() + 8,
            "free question answered",
        )
    finally:
        if agent is not None:
            agent.close()
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
        server.shutdown()
        server.server_close()
        state.cleanup()
    if len(Handler.requests) != 4:
        print(f"unexpected model request count: {len(Handler.requests)}",
              file=sys.stderr)
        return 1
    if not any(
        "先检查现状" in str(message.get("content", ""))
        for request in Handler.requests
        for message in request.get("messages", [])
        if message.get("role") == "tool"
    ):
        print("selected question answer did not reach the model",
              file=sys.stderr)
        return 1
    if not any(
        "自定义回答" in str(message.get("content", ""))
        for request in Handler.requests
        for message in request.get("messages", [])
        if message.get("role") == "tool"
    ):
        print("free-text question answer did not reach the model",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
