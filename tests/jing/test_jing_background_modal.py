#!/usr/bin/env python3
"""Verify per-request approval state across parallel sessions:

1. Switching away from a session whose turn is waiting for approval
   auto-denies that request (the detached worker must not hang) and clears
   the modal.
2. A background turn that needs approval is denied without touching the
   foreground session's (visible) approval modal.
3. Allowing the foreground request still executes its command.
"""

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


def tool_call(call_id: str, command: str) -> dict:
    return {
        "role": "assistant",
        "content": "",
        "tool_calls": [
            {
                "id": call_id,
                "type": "function",
                "function": {
                    "name": "shell",
                    "arguments": json.dumps({"command": command}),
                },
            }
        ],
    }


class Handler(BaseHTTPRequestHandler):
    workspace = ""
    lock = None

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length).decode("utf-8"))
        messages = request.get("messages", [])
        text = json.dumps(messages, ensure_ascii=False)
        tools = [m for m in messages if m.get("role") == "tool"]
        if "甲愿望" in text:
            if len(tools) == 0:
                # First command waits for approval; it is denied when the
                # user switches to a new session.
                message = tool_call(
                    "bg-a1",
                    "touch " + os.path.join(type(self).workspace, "a1.txt"),
                )
            elif len(tools) == 1:
                # Delayed so it lands while B's approval modal is visible:
                # this turn is in the background and must be denied without
                # disturbing the foreground modal.
                time.sleep(1.5)
                message = tool_call(
                    "bg-a2",
                    "touch " + os.path.join(type(self).workspace, "a2.txt"),
                )
            else:
                message = {"role": "assistant", "content": "甲的回答。"}
        else:
            if len(tools) == 0:
                message = tool_call(
                    "bg-b1",
                    "touch " + os.path.join(type(self).workspace, "b1.txt"),
                )
            else:
                message = {"role": "assistant", "content": "乙的回答。"}
        body = json.dumps(
            {"choices": [{"message": message}]}, ensure_ascii=False
        ).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def session_events(db_path: str, session_id: str) -> list[tuple]:
    connection = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        return connection.execute(
            "SELECT kind, title, text FROM events WHERE session_id = ? "
            "ORDER BY seq",
            (session_id,),
        ).fetchall()
    finally:
        connection.close()


def wait_until(predicate, deadline: float, description: str) -> None:
    while time.monotonic() < deadline:
        try:
            if predicate():
                return
        except sqlite3.OperationalError:
            pass
        time.sleep(0.05)
    raise TimeoutError(f"expected state did not appear: {description}")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_background_modal.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(
        prefix="libliui-jing-bg-modal-"
    )
    workspace = os.path.join(state.name, "workspace")
    os.makedirs(workspace, exist_ok=True)
    Handler.workspace = workspace
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    socket_path = os.path.join(state.name, "jing.sock")
    db_path = os.path.join(state.name, "jing.sqlite3")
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
            "JING_WORKSPACE": workspace,
        }
    )
    process = subprocess.Popen(
        [sys.argv[1], "--agency", socket_path, "--wish", "甲愿望"],
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    agent = None
    try:
        sock = helpers.connect_with_retry(socket_path, time.monotonic() + 8)
        agent = helpers.Agent(sock)
        agent.call(
            "session.hello",
            {"protocol": "libliui-agency/0.2", "profile": "agent"},
        )
        # A: first shell command needs approval -> modal is visible.
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.approval"
                and "a1.txt" in str(node.get("value", ""))
                for node in value
            )
            and any(node.get("id") == "jing.session" for node in value),
            time.monotonic() + 10,
            "session A approval modal",
        )
        session_a = next(
            node["description"]
            for node in nodes
            if node.get("id") == "jing.session"
        )
        if not session_a:
            print("missing session A id", file=sys.stderr)
            return 1
        # Switch to a new session while A is waiting for approval: the
        # pending request is denied and the modal disappears.
        agent.call("act", {"node": "jing.new_chat", "action": "invoke"})
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.session"
                and node.get("description") != session_a
                for node in value
            )
            and not any(
                node.get("id") == "jing.approval"
                and str(node.get("value", ""))
                for node in value
            ),
            time.monotonic() + 8,
            "new session B without approval modal",
        )
        session_b = next(
            node["description"]
            for node in nodes
            if node.get("id") == "jing.session"
        )
        if not session_b or session_b == session_a:
            print(f"unexpected session B id: {session_b!r}", file=sys.stderr)
            return 1
        # B: shell command needs approval -> its modal shows.
        response = agent.call(
            "command", {"name": "wish.submit", "args": {"text": "乙愿望"}}
        )
        if not response.get("result", {}).get("result", {}).get(
            "submitted"
        ):
            print(f"wish.submit failed: {response}", file=sys.stderr)
            return 1
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.approval"
                and "b1.txt" in str(node.get("value", ""))
                for node in value
            ),
            time.monotonic() + 8,
            "session B approval modal",
        )
        # A's background turn retries with a second command (delayed 1.5 s
        # in the handler). It must be denied in the background and must not
        # touch B's modal, and A's turn must still finish.
        wait_until(
            lambda: any(
                kind == "assistant" and text == "甲的回答。"
                for kind, _title, text in session_events(db_path, session_a)
            ),
            time.monotonic() + 12,
            "session A completes in the background",
        )
        wait_until(
            lambda: any(
                title == "后台 · 完成"
                for _kind, title, _text in session_events(db_path, session_a)
            ),
            time.monotonic() + 8,
            "session A background completion notice",
        )
        events_a = session_events(db_path, session_a)
        denials = [
            text
            for _kind, _title, text in events_a
            if "用户拒绝执行此命令" in text
        ]
        if len(denials) < 2:
            print(
                "expected both background commands denied, events: "
                f"{events_a!r}",
                file=sys.stderr,
            )
            return 1
        # B's approval modal is still up and still shows B's command.
        nodes = agent.snapshot()
        approval = [
            node for node in nodes if node.get("id") == "jing.approval"
        ]
        if not approval or "b1.txt" not in str(approval[0].get("value", "")):
            print(
                "foreground approval modal was disturbed by background "
                f"request: {approval!r}",
                file=sys.stderr,
            )
            return 1
        # Allowing B's command must execute it.
        agent.call("act", {"node": "jing.approval.allow", "action": "invoke"})
        wait_until(
            lambda: any(
                kind == "assistant" and text == "乙的回答。"
                for kind, _title, text in session_events(db_path, session_b)
            ),
            time.monotonic() + 8,
            "session B answered after allow",
        )
        if not os.path.exists(os.path.join(workspace, "b1.txt")):
            print("allowed foreground command did not run", file=sys.stderr)
            return 1
        for name in ("a1.txt", "a2.txt"):
            if os.path.exists(os.path.join(workspace, name)):
                print(f"denied background command ran: {name}",
                      file=sys.stderr)
                return 1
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
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
