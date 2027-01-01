#!/usr/bin/env python3
"""M2 GUI acceptance: background approval queues with badge instead of instant deny.

Verifies:
1. Switching away from session A while its shell command awaits approval keeps the
   request queued (NOT auto-denied, command NOT executed), shows 待审批 badge on A's
   sidebar node, and does NOT pop A's card over session B.
2. Session B can have its own approval card visible at the same time; approving B
   executes ONLY B's command, leaving A's still queued.
3. Switching back to A reveals A's own approval card; approving it executes A's
   command(s), and both sessions finish with their own replies and zero cross-talk.
"""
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

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length).decode("utf-8"))
        messages = request.get("messages", [])
        text = json.dumps(messages, ensure_ascii=False)
        tools = [m for m in messages if m.get("role") == "tool"]
        if "甲愿望" in text:
            if len(tools) == 0:
                message = tool_call(
                    "bg-a1", "touch " + os.path.join(type(self).workspace, "a1.txt")
                )
            elif len(tools) == 1:
                time.sleep(1.0)
                message = tool_call(
                    "bg-a2", "touch " + os.path.join(type(self).workspace, "a2.txt")
                )
            else:
                message = {"role": "assistant", "content": "甲的回答。"}
        else:
            if len(tools) == 0:
                message = tool_call(
                    "bg-b1", "touch " + os.path.join(type(self).workspace, "b1.txt")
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
        pass


def session_events(db_path: str, session_id: str) -> list[tuple]:
    connection = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        return connection.execute(
            "SELECT kind, title, text FROM events WHERE session_id = ? ORDER BY seq",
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
    import testkit

    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0

    state = tempfile.TemporaryDirectory(prefix="libliui-jing-bg-modal-")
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
            "JING_ENDPOINT": f"http://127.0.0.1:{server.server_port}/chat/completions",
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
        sock = testkit.connect_with_retry(socket_path, time.monotonic() + 8)
        agent = testkit.Agent(sock)
        agent.call("session.hello", {"protocol": "libliui-agency/0.3", "profile": "agent"})

        def approval_val(nodes):
            vals = [str(n.get("value", "")) for n in nodes if n.get("id") == "jing.approval"]
            return vals[0] if vals else ""

        # 1. A's first approval card visible.
        nodes = testkit.wait_for(
            agent.snapshot,
            lambda value: "a1.txt" in approval_val(value)
            and any(n.get("id") == "jing.session" for n in value),
            time.monotonic() + 10,
            "session A approval modal a1",
        )
        session_a = next(n["description"] for n in nodes if n.get("id") == "jing.session")

        # 2. Switch to new session B: A must stay queued (not denied), badge on sidebar.
        agent.call("act", {"node": "jing.new_chat", "action": "invoke"})
        nodes = testkit.wait_for(
            agent.snapshot,
            lambda value: any(
                n.get("id") == "jing.session" and n.get("description") != session_a
                for n in value
            ) and approval_val(value) == "",
            time.monotonic() + 8,
            "new session B with no background A modal popup",
        )
        session_b = next(n["description"] for n in nodes if n.get("id") == "jing.session")
        assert session_b and session_b != session_a, (session_a, session_b)

        # Left sidebar session A node shows 待审批 badge and A is still unfinished.
        def has_badge(value):
            for n in value:
                if n.get("id") == "jing.session." + session_a and "待审批(" in str(n.get("description", "")):
                    return True
            return False

        testkit.wait_for(
            agent.snapshot, has_badge, time.monotonic() + 5,
            "sidebar node for session A shows 待审批 badge",
        )
        assert not os.path.exists(os.path.join(workspace, "a1.txt")), "A ran before approval!"
        assert not any(t == "甲的回答。" for _k, _ti, t in session_events(db_path, session_a)), "A should still be pending approval, not auto-finished!"

        # 3. B's command triggers its own approval while A remains queued.
        response = agent.call("command", {"name": "wish.submit", "args": {"text": "乙愿望"}})
        assert response.get("result", {}).get("result", {}).get("submitted"), response
        testkit.wait_for(
            agent.snapshot,
            lambda value: "b1.txt" in approval_val(value),
            time.monotonic() + 8,
            "session B approval card b1",
        )
        # Let 1.5s pass: A must still be pending (old code auto-denied instantly).
        time.sleep(1.5)
        assert not any(t == "甲的回答。" for _k, _ti, t in session_events(db_path, session_a)), "A auto-completed while B modal visible!"
        nodes_mid = agent.snapshot()
        assert "b1.txt" in approval_val(nodes_mid), f"B modal disturbed: {approval_val(nodes_mid)}"

        # Approve B only -> B runs b1, A's a1 still NOT run.
        agent.call("act", {"node": "jing.approval.allow", "action": "invoke"})
        wait_until(
            lambda: os.path.exists(os.path.join(workspace, "b1.txt")),
            time.monotonic() + 8,
            "b1.txt created after approving B",
        )
        wait_until(
            lambda: any(k == "assistant" and t == "乙的回答。" for k, _ti, t in session_events(db_path, session_b)),
            time.monotonic() + 8,
            "B answered after allow",
        )
        assert not os.path.exists(os.path.join(workspace, "a1.txt")), "Approving B wrongly executed A's command!"

        # 4. Switch back to A: A's queued approval card reappears and can be approved.
        agent.call("act", {"node": "jing.session." + session_a, "action": "invoke"})
        testkit.wait_for(
            agent.snapshot,
            lambda value: "a1.txt" in approval_val(value),
            time.monotonic() + 8,
            "switching back to A shows A's own queued approval card a1",
        )
        agent.call("act", {"node": "jing.approval.allow", "action": "invoke"})
        wait_until(
            lambda: os.path.exists(os.path.join(workspace, "a1.txt")),
            time.monotonic() + 8,
            "a1.txt created after approving A",
        )
        # Second tool call from A (bg-a2, a2.txt) pops while A foreground; approve it too.
        testkit.wait_for(
            agent.snapshot,
            lambda value: "a2.txt" in approval_val(value),
            time.monotonic() + 10,
            "A second command a2 approval card",
        )
        agent.call("act", {"node": "jing.approval.allow", "action": "invoke"})
        wait_until(
            lambda: any(k == "assistant" and t == "甲的回答。" for k, _ti, t in session_events(db_path, session_a)),
            time.monotonic() + 10,
            "A completed after approving its queued commands",
        )
        assert os.path.exists(os.path.join(workspace, "a2.txt")), "a2.txt not created after allow"

        events_a = session_events(db_path, session_a)
        events_b = session_events(db_path, session_b)
        assert not any(t == "乙的回答。" for _k, _ti, t in events_a), "B reply leaked into A"
        assert not any(t == "甲的回答。" for _k, _ti, t in events_b), "A reply leaked into B"

        print(
            f"PASS M2 GUI background approval: A(a1+a2) and B(b1) queued & resolved independently, badge shown, no cross-talk",
            flush=True,
        )
        return 0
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


if __name__ == "__main__":
    raise SystemExit(main())
