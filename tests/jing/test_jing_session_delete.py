#!/usr/bin/env python3
"""Verify deleting an archived session from the sidebar context menu:
archived sessions get a 删除 item, one confirmation dialog, the session
tree disappears from the main database while backup/archive rows stay."""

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
    path = Path(__file__).with_name("test_jing_agency.py")
    spec = importlib.util.spec_from_file_location("jing_agency_test", path)
    module = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(module)
    return module


class Handler(BaseHTTPRequestHandler):
    counter = 0
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        _ = self.rfile.read(length)
        with self.lock:
            type(self).counter += 1
            index = type(self).counter
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        emit({"choices": [{"delta": {"content": f"回答{index}。"}}]})
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


def inject_pointer(agent, phase: str, x: float, y: float, button: str) -> None:
    agent.call(
        "input.inject",
        {
            "event": {
                "type": "pointer",
                "phase": phase,
                "x": x,
                "y": y,
                "button": button,
            }
        },
    )


def right_click(agent, bounds: list[float]) -> None:
    x = bounds[0] + bounds[2] * 0.5
    y = bounds[1] + bounds[3] * 0.5
    inject_pointer(agent, "move", x, y, "right")
    inject_pointer(agent, "press", x, y, "right")
    inject_pointer(agent, "release", x, y, "right")


def node(nodes: list[dict], node_id: str) -> dict | None:
    for item in nodes:
        if item.get("id") == node_id:
            return item
    return None


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_session_delete.py <jing>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-sdel-")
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
        [sys.argv[1], "--agency", socket_path],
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
            {"protocol": "libliui-agency/0.1", "profile": "agent"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(n.get("id") == "jing.window" for n in value),
            time.monotonic() + 8,
            "window",
        )

        # Session A: one short turn.
        agent.call("command", {"name": "wish.submit", "args": {"text": "甲愿望"}})
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                n.get("id") == "jing.status" and n.get("value") == "待命"
                for n in value
            )
            and any(
                n.get("id", "").startswith("jing.session.") for n in value
            ),
            time.monotonic() + 8,
            "session A answers",
        )
        nodes = agent.snapshot()
        session_a = next(
            n["description"] for n in nodes if n.get("id") == "jing.session"
        )

        # Session B (current), leave A non-current.
        agent.call("command", {"name": "session.new", "args": {}})
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                n.get("id") == "jing.session"
                and n.get("description") != session_a
                for n in value
            ),
            time.monotonic() + 8,
            "new session B",
        )

        # Put a fake backup row and cold-archive row for A; deletion must
        # leave them alone.
        connection = sqlite3.connect(db_path)
        connection.execute(
            "INSERT INTO backups(kind, target, ref, session_id, created_at) "
            "VALUES('git', 't', 'r', ?, 1)",
            (session_a,),
        )
        connection.execute(
            "INSERT OR REPLACE INTO archived_sessions(session_id, archived_at) "
            "VALUES(?, 1)",
            (session_a,),
        )
        connection.commit()
        connection.close()

        # Right-click A in the sidebar: unarchived sessions get one item.
        nodes = agent.snapshot()
        a_node = node(nodes, f"jing.session.{session_a}")
        if a_node is None:
            print(f"session node missing: {session_a}", file=sys.stderr)
            return 1
        right_click(agent, a_node["bounds"])
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_menu") is not None,
            time.monotonic() + 8,
            "session context menu opens",
        )
        if node(nodes, "jing.session_menu.delete") is not None:
            print("unarchived session offered a delete item", file=sys.stderr)
            return 1
        agent.call(
            "act", {"node": "jing.session_menu.toggle", "action": "invoke"}
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_menu") is None
            and any(
                n.get("id") == f"jing.session.{session_a}"
                and "已归档" in str(n.get("description", ""))
                for n in value
            ),
            time.monotonic() + 8,
            "session A archived",
        )

        # Archived sessions get a delete item.
        nodes = agent.snapshot()
        a_node = node(nodes, f"jing.session.{session_a}")
        if a_node is None:
            print("archived session node missing", file=sys.stderr)
            return 1
        right_click(agent, a_node["bounds"])
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_menu.delete") is not None,
            time.monotonic() + 8,
            "archived session menu has delete",
        )
        agent.call("act", {"node": "jing.session_menu.delete", "action": "invoke"})
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_delete_confirm") is not None
            and node(value, "jing.session_delete_confirm.ok") is not None
            and node(value, "jing.session_delete_confirm.cancel") is not None,
            time.monotonic() + 8,
            "delete confirmation dialog",
        )
        # Cancel: dialog closes, session stays.
        agent.call(
            "act", {"node": "jing.session_delete_confirm.cancel", "action": "invoke"}
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_delete_confirm") is None
            and node(value, f"jing.session.{session_a}") is not None,
            time.monotonic() + 8,
            "cancel keeps the session",
        )

        # Confirm: the archive row is untouched and the session tree is gone.
        nodes = agent.snapshot()
        a_node = node(nodes, f"jing.session.{session_a}")
        right_click(agent, a_node["bounds"])
        helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_menu.delete") is not None,
            time.monotonic() + 8,
            "session menu reopens",
        )
        agent.call("act", {"node": "jing.session_menu.delete", "action": "invoke"})
        helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, "jing.session_delete_confirm.ok") is not None,
            time.monotonic() + 8,
            "confirmation dialog reopens",
        )
        agent.call(
            "act", {"node": "jing.session_delete_confirm.ok", "action": "invoke"}
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: node(value, f"jing.session.{session_a}") is None
            and node(value, "jing.session_delete_confirm") is None
            and any(
                n.get("id") == "jing.status"
                and "已删除" in str(n.get("value", ""))
                for n in value
            ),
            time.monotonic() + 8,
            "session deleted",
        )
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
        connection = sqlite3.connect(db_path)
        sessions_left = connection.execute(
            "SELECT COUNT(*) FROM sessions WHERE id = ?", (session_a,)
        ).fetchone()[0]
        events_left = connection.execute(
            "SELECT COUNT(*) FROM events WHERE session_id = ?", (session_a,)
        ).fetchone()[0]
        state_left = connection.execute(
            "SELECT COUNT(*) FROM session_state WHERE session_id = ?", (session_a,)
        ).fetchone()[0]
        settings_left = connection.execute(
            "SELECT COUNT(*) FROM session_settings WHERE session_id = ?",
            (session_a,),
        ).fetchone()[0]
        backup_left = connection.execute(
            "SELECT COUNT(*) FROM backups WHERE session_id = ?", (session_a,)
        ).fetchone()[0]
        archive_left = connection.execute(
            "SELECT COUNT(*) FROM archived_sessions WHERE session_id = ?",
            (session_a,),
        ).fetchone()[0]
        connection.close()
    finally:
        state.cleanup()
    if sessions_left != 0 or events_left != 0 or state_left != 0 or settings_left != 0:
        print(
            f"session tree not fully removed: sessions={sessions_left} "
            f"events={events_left} state={state_left} settings={settings_left}",
            file=sys.stderr,
        )
        return 1
    if backup_left != 1 or archive_left != 1:
        print(
            f"backup/archive rows must stay: backup={backup_left} "
            f"archive={archive_left}",
            file=sys.stderr,
        )
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
