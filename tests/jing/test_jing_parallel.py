#!/usr/bin/env python3
"""Verify parallel sessions: switching to a new session while a turn runs
keeps the old turn going in the background, and a second wish runs
concurrently in the new session."""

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
    requests: list[str] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length).decode("utf-8"))
        text = json.dumps(request.get("messages", []), ensure_ascii=False)
        with self.lock:
            type(self).requests.append(text)
        if "甲追问" in text:
            answer = "甲后续。"
        elif "甲愿望" in text:
            # Slow first turn: keeps session A busy while the user moves on.
            time.sleep(4.0)
            answer = "甲的回答。"
        else:
            answer = "乙的回答。"
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        emit({"choices": [{"delta": {"content": answer}}]})
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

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
        if predicate():
            return
        time.sleep(0.05)
    raise TimeoutError(f"expected state did not appear: {description}")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_parallel.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-parallel-")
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
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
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
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(node.get("id") == "jing.session" for node in value)
            and any(node.get("id") == "jing.stop" for node in value),
            time.monotonic() + 8,
            "first turn running",
        )
        session_a = next(
            node["description"] for node in nodes if node.get("id") == "jing.session"
        )

        # Switch to a new session while A is still streaming.
        response = agent.call(
            "act", {"node": "jing.new_chat", "action": "invoke"}
        )
        if response.get("result", {}).get("result") is None and response.get(
            "error"
        ):
            print(f"new_chat failed: {response}", file=sys.stderr)
            return 1
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.session"
                and node.get("description") != session_a
                for node in value
            ),
            time.monotonic() + 8,
            "new session is current",
        )
        session_b = next(
            node["description"] for node in nodes if node.get("id") == "jing.session"
        )
        if not session_b or session_b == session_a:
            print(f"unexpected session B id: {session_b!r}", file=sys.stderr)
            return 1
        # A is still running in the background and the sidebar says so.
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.session." + session_a
                and "后台运行" in str(node.get("description", ""))
                for node in value
            ),
            time.monotonic() + 8,
            "session A marked as running in background",
        )

        # Submit a wish in B; it must complete while A is still running.
        started_b = time.monotonic()
        response = agent.call(
            "command",
            {"name": "wish.submit", "args": {"text": "乙愿望"}},
        )
        if not response.get("result", {}).get("result", {}).get("submitted"):
            print(f"wish.submit failed: {response}", file=sys.stderr)
            return 1
        wait_until(
            lambda: any(
                kind == "assistant" and text == "乙的回答。"
                for kind, _title, text in session_events(db_path, session_b)
            ),
            time.monotonic() + 8,
            "session B answered",
        )
        elapsed_b = time.monotonic() - started_b
        if elapsed_b > 2.5:
            print(
                f"session B took {elapsed_b:.2f}s; A's slow turn was not "
                "bypassed",
                file=sys.stderr,
            )
            return 1
        # A has not answered yet (its model call sleeps 3 s) but is still
        # listed as running in the background.
        if any(
            kind == "assistant" for kind, _title, _text in session_events(db_path, session_a)
        ):
            print("session A finished too early for the concurrency check",
                  file=sys.stderr)
            return 1
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.session." + session_a
                and "后台运行" in str(node.get("description", ""))
                for node in value
            ),
            time.monotonic() + 2,
            "session A still running after B answered",
        )
        # The chat pane shows a background-task strip with one row per
        # background session; clicking the row (act invoke) switches back.
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.background" for node in value
            )
            and any(
                node.get("id") == "jing.background." + session_a
                and "后台运行" in str(node.get("description", ""))
                for node in value
            ),
            time.monotonic() + 4,
            "background task strip lists session A",
        )

        # Switch back to A while its turn is still running: the
        # background agent is reattached to the foreground (busy stop
        # button visible, no second agent for the same session).
        agent.call(
            "act",
            {"node": "jing.background." + session_a, "action": "invoke"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.session"
                and node.get("description") == session_a
                for node in value
            )
            and any(node.get("id") == "jing.stop" for node in value),
            time.monotonic() + 8,
            "session A reattached as the running foreground turn",
        )

        # A's turn finishes in the foreground: answer recorded, stop
        # button gone, and no "后台 · 完成" notice (it was not a
        # background completion).
        wait_until(
            lambda: any(
                kind == "assistant" and text == "甲的回答。"
                for kind, _title, text in session_events(db_path, session_a)
            ),
            time.monotonic() + 10,
            "session A answers after reattach",
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: not any(
                node.get("id") == "jing.stop" for node in value
            ),
            time.monotonic() + 8,
            "session A turn finished",
        )
        events_a = session_events(db_path, session_a)
        if any(
            title == "后台 · 完成" for _kind, title, _text in events_a
        ):
            print(
                "reattached turn must not log a background completion: "
                f"{events_a!r}",
                file=sys.stderr,
            )
            return 1
        # The sidebar no longer marks A as running in the background (the
        # reattached turn must have been removed from background_turns_).
        nodes = agent.snapshot()
        if any(
            node.get("id") == "jing.session." + session_a
            and "后台运行" in str(node.get("description", ""))
            for node in nodes
        ):
            print("session A still marked as running in the background",
                  file=sys.stderr)
            return 1
        # A follow-up wish in A carries the reattached agent's history
        # (the previous answer must reach the model).
        response = agent.call(
            "command", {"name": "wish.submit", "args": {"text": "甲追问"}}
        )
        if not response.get("result", {}).get("result", {}).get(
            "submitted"
        ):
            print(f"follow-up wish.submit failed: {response}",
                  file=sys.stderr)
            return 1
        wait_until(
            lambda: any(
                kind == "assistant" and text == "甲后续。"
                for kind, _title, text in session_events(db_path, session_a)
            ),
            time.monotonic() + 8,
            "session A follow-up answered",
        )
        with Handler.lock:
            follow_up = [
                text
                for text in Handler.requests
                if "甲追问" in text
            ]
        if not follow_up or not any(
            "甲的回答。" in text for text in follow_up
        ):
            print(
                "follow-up request lost the previous answer from history: "
                f"{follow_up!r}",
                file=sys.stderr,
            )
            return 1
    finally:
        if agent is not None:
            agent.close()
        process.terminate()
        try:
            process.wait(timeout=6)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=4)
        server.shutdown()
        server.server_close()
    try:
        with Handler.lock:
            requests = list(Handler.requests)
        connection = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
        from history_replay import read_session_history
        sids = [r[0] for r in connection.execute("SELECT DISTINCT session_id FROM session_messages").fetchall()]
        state_rows = [(sid, len(json.dumps(read_session_history(connection, sid) or []))) for sid in sids]
        connection.close()
    finally:
        state.cleanup()
    if len(requests) < 2:
        print(f"expected two model requests, got {len(requests)}", file=sys.stderr)
        return 1
    history_by_session = {session: length for session, length in state_rows}
    if not history_by_session:
        print("no session_state history rows were saved", file=sys.stderr)
        return 1
    if not any(length and length > 20 for length in history_by_session.values()):
        print(f"session histories look empty: {history_by_session!r}",
              file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
