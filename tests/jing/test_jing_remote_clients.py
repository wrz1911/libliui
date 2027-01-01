#!/usr/bin/env python3
"""One remote-session server, two client windows: the second client is
locked out while the first client's turn runs, and its prompt is queued.

Both windows run `--remote-session box`; JING_REMOTE_SSH is a wrapper that
runs `libliui_jing --mode rpc --serve` against the same server state dir.
The first window's wrapper starts the server (rpc-server lock); the second
window's wrapper cannot take the lock, so that process relays its
stdin/stdout to the first server's Unix socket as client B.

Checks:
  - A's prompt starts a slow model call; while it runs, B's prompt is
    refused with the "客户端 A 正在工作中（会话已锁定）… 已排队" text
    shown in window B;
  - after A's turn finishes, B's queued prompt runs on the server and both
    windows show B's answer and A's answer;
  - the server state DB holds both user messages and both answers, and the
    client mirrors do not duplicate the user entries whose own window had
    already appended them (inflight dedupe);
  - both windows follow a session created from B (streamed `session`);
  - killing the server makes both windows report the lost link
    ("远端会话连接已断开");
  - after the link is gone, submitting a wish is refused (status
    "远端会话连接已断开，无法发送") and the prompt never lands in the
    mirror.
"""

from __future__ import annotations

import json
import os
import signal
import sqlite3
import stat
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from testkit import Agent, connect_with_retry, wait_for


class ModelHandler(BaseHTTPRequestHandler):
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        last_user = ""
        for item in reversed(request.get("messages", [])):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break
        if "slow-a" in last_user:
            time.sleep(4.0)
            message = {"role": "assistant", "content": "A慢回合完成"}
        elif "from-b" in last_user:
            message = {"role": "assistant", "content": "B排队完成"}
        else:
            message = {"role": "assistant", "content": "OK"}
        body = json.dumps(
            {"choices": [{"message": message}]}
        ).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def query(db_path: str, sql: str) -> list[tuple]:
    db = sqlite3.connect("file:" + db_path + "?mode=ro", uri=True)
    try:
        return db.execute(sql).fetchall()
    finally:
        db.close()


def enable_remote(binary: str, state: str, environment: dict[str, str]) -> None:
    subprocess.run(
        [binary, "--mode", "rpc"],
        input='{"id":1,"type":"shutdown"}\n',
        env={**environment, "JING_STATE_DIR": state},
        capture_output=True, text=True, timeout=30)
    database = sqlite3.connect(
        os.path.join(state, "jing.sqlite3"), timeout=5)
    try:
        database.execute(
            "INSERT INTO app_settings(key, value, updated_at) "
            "VALUES('remote_connections_enabled', '1', ?) "
            "ON CONFLICT(key) DO UPDATE SET "
            "value = excluded.value, updated_at = excluded.updated_at",
            (int(time.time() * 1000),))
        database.commit()
    finally:
        database.close()


class Window:
    def __init__(self, binary: str, root: str, name: str,
                 environment: dict[str, str]):
        self.name = name
        self.state = os.path.join(root, f"client-{name}-state")
        self.workspace = os.path.join(root, f"client-{name}-workspace")
        os.makedirs(self.workspace)
        self.socket = os.path.join(root, f"agency-{name}.sock")
        self.environment = {**environment, "JING_STATE_DIR": self.state,
                            "JING_WORKSPACE": self.workspace}
        enable_remote(binary, self.state, self.environment)
        self.process = subprocess.Popen(
            [binary, "--remote-session", "box", "--agency", self.socket,
             "--quit-after-ms", "90000"],
            env=self.environment, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        self.agent = None

    def attach(self) -> "Window":
        sock = connect_with_retry(self.socket, time.monotonic() + 15)
        self.agent = Agent(sock)
        self.agent.call("session.hello",
                        {"protocol": "libliui-agency/0.2",
                         "profile": "agent"})
        wait_for(self.agent.snapshot,
                 lambda v: any(n.get("id") == "jing.window" for n in v),
                 time.monotonic() + 15, f"window {self.name}")
        return self

    def submit(self, text: str) -> None:
        assert self.agent is not None
        response = self.agent.call(
            "command",
            {"name": "wish.submit", "args": {"text": text}},
        )
        if not response.get("result", {}).get("result", {}).get(
                "submitted"):
            raise RuntimeError(f"{self.name} wish.submit failed: "
                               f"{response}")

    def wait_text(self, text: str, timeout: float = 30.0) -> None:
        assert self.agent is not None
        wait_for(
            self.agent.snapshot,
            lambda v: any(
                str(n.get("id", "")).startswith("jing.message.")
                and text in str(n.get("value", ""))
                for n in v),
            time.monotonic() + timeout, f"{self.name} text {text}")

    def wait_status(self, text: str, timeout: float = 20.0) -> None:
        assert self.agent is not None
        wait_for(
            self.agent.snapshot,
            lambda v: any(
                n.get("id") == "jing.status"
                and text in str(n.get("value", ""))
                for n in v),
            time.monotonic() + timeout, f"{self.name} status {text}")

    def close(self) -> None:
        if self.agent is not None:
            try:
                self.agent.close()
            except Exception:
                pass
        self.process.terminate()
        try:
            self.process.wait(timeout=3)
        except subprocess.TimeoutExpired:
            self.process.kill()


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_remote_clients.py <jing>",
              file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    binary = os.path.abspath(sys.argv[1])
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    with tempfile.TemporaryDirectory(prefix="jing-remote-clients-") as root:
        server_state = os.path.join(root, "server-state")
        server_ws = os.path.join(root, "server-workspace")
        os.makedirs(server_ws)
        wrapper = os.path.join(root, "fake-ssh.sh")
        Path(wrapper).write_text(
            "#!/bin/sh\n"
            f"export JING_STATE_DIR='{server_state}'\n"
            f"export JING_WORKSPACE='{server_ws}'\n"
            f"exec '{binary}' --mode rpc --serve\n",
            encoding="utf-8",
        )
        os.chmod(wrapper, stat.S_IRWXU)
        environment = os.environ.copy()
        environment.update({
            "JING_DESKTOP_NOTIFY": "0",
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{model.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_REMOTE_SSH": wrapper,
        })
        window_a = Window(binary, root, "a", environment)
        window_b = None
        try:
            window_a.attach()
            window_b = Window(binary, root, "b", environment).attach()
            window_a.submit("slow-a")
            time.sleep(1.2)
            window_b.submit("from-b")
            window_b.wait_text("客户端 A 正在工作中", timeout=20.0)
            window_b.wait_status("会话已锁定", timeout=20.0)
            window_a.wait_text("A慢回合完成", timeout=30.0)
            window_b.wait_text("B排队完成", timeout=30.0)
            window_a.wait_text("B排队完成", timeout=10.0)

            # Idle now: B creates a new session; the session snapshot
            # streams to A as well and A follows the switch.
            created = window_b.agent.call(
                "command", {"name": "session.new", "args": {}})
            new_session = (created.get("result", {})
                           .get("result", {}).get("id", ""))
            if not new_session:
                raise RuntimeError(f"session.new failed: {created}")
            wait_for(
                window_a.agent.snapshot,
                lambda v: any(
                    n.get("id") == "jing.session"
                    and "新对话" in str(n.get("value", ""))
                    for n in v),
                time.monotonic() + 20.0, "window A session switch")
            window_b.submit("after-new")
            window_b.wait_text("OK", timeout=20.0)
            window_a.wait_text("OK", timeout=20.0)

            server_db = os.path.join(server_state, "jing.sqlite3")
            rows = query(
                server_db,
                "SELECT text FROM events WHERE text IN "
                "('slow-a', 'from-b', 'A慢回合完成', 'B排队完成', "
                "'after-new')")
            texts = {row[0] for row in rows}
            expected = {"slow-a", "from-b", "A慢回合完成", "B排队完成",
                        "after-new"}
            if texts != expected:
                raise RuntimeError(f"server events missing: {texts}")
            users = query(
                server_db,
                "SELECT COUNT(*) FROM events WHERE kind = 'user' AND "
                "text IN ('slow-a', 'from-b')")
            if users != [(2,)]:
                raise RuntimeError(f"unexpected user event count: {users}")
            sessions = query(
                server_db, "SELECT COUNT(*) FROM sessions WHERE archived = 0")
            if sessions[0][0] < 2:
                raise RuntimeError(f"new session not persisted: {sessions}")

            def mirror_count(window, text: str) -> int:
                db = os.path.join(window.state, "remote", "box",
                                  "jing.sqlite3")
                return query(
                    db, "SELECT COUNT(*) FROM events WHERE text = '" +
                    text + "'")[0][0]

            if mirror_count(window_a, "slow-a") != 1:
                raise RuntimeError(
                    "A mirror duplicated slow-a: "
                    f"{mirror_count(window_a, 'slow-a')}")
            if mirror_count(window_b, "from-b") != 1:
                raise RuntimeError(
                    "B mirror duplicated from-b: "
                    f"{mirror_count(window_b, 'from-b')}")
            if mirror_count(window_a, "from-b") != 1:
                raise RuntimeError(
                    "A mirror did not show B's message: "
                    f"{mirror_count(window_a, 'from-b')}")

            # 杀死远端 server：两个窗口都应感知 link 断开。
            try:
                with open(
                    f"/proc/{window_a.process.pid}/task/"
                    f"{window_a.process.pid}/children",
                    encoding="utf-8",
                ) as handle:
                    server_children = [
                        int(token) for token in handle.read().split()]
            except OSError:
                server_children = []
            if not server_children:
                raise RuntimeError("server child pid not found")
            for pid in server_children:
                try:
                    os.kill(pid, signal.SIGKILL)
                except ProcessLookupError:
                    pass
            window_b.wait_status("远端会话连接已断开", timeout=15.0)
            window_a.wait_status("远端会话连接已断开", timeout=15.0)
            # 断线之后窗口拒绝发送：wish.submit 不会本地追加用户条目，
            # 状态保持“远端会话连接已断开，无法发送”。
            window_b.submit("after-dead")
            window_b.wait_status("远端会话连接已断开，无法发送",
                                 timeout=10.0)
            mirror_db = os.path.join(window_b.state, "remote", "box",
                                     "jing.sqlite3")
            if query(mirror_db,
                     "SELECT COUNT(*) FROM events "
                     "WHERE text = 'after-dead'") != [(0,)]:
                raise RuntimeError(
                    "wish was appended locally after link closed")
        except Exception as error:
            print(f"remote clients test failed: {error}", file=sys.stderr)
            for window in (window_a, window_b):
                if window is None:
                    continue
                try:
                    stderr = window.process.stderr.read() \
                        if window.process.stderr else ""
                except Exception:
                    stderr = ""
                if stderr:
                    print(f"--- window {window.name} stderr ---\n{stderr}",
                          file=sys.stderr)
            return 1
        finally:
            for window in (window_a, window_b):
                if window is not None:
                    window.close()
        model.shutdown()
        model.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
