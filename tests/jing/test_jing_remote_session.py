#!/usr/bin/env python3
"""Remote host mode is server/client: a Jing window attaches to a
`libliui_jing --mode rpc` server on the target host and uses that host's
sessions.

The test starts the "server" through a wrapper script set as
JING_REMOTE_SSH (it ignores the ssh arguments and runs
`libliui_jing --mode rpc` with its own state dir / workspace, so the server
has its own sessions and executes tools itself). The client window runs
with `--remote-session box`; a fake model asks for one shell command and
then answers. Checks:
  - the client window says it is a remote session of box;
  - the user message, approval, tool execution and final answer all happen
    on the server (server state dir has the session rows and the file the
    shell command wrote; the client's own state dir has no such session);
  - the client mirror under <client state>/remote/box holds the same
    session and entries for display.
"""

from __future__ import annotations

import json
import os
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

COMMAND = "printf remote-session-ok > remote-session.txt; printf remote-session-ok"


class ModelHandler(BaseHTTPRequestHandler):
    count = 0
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        messages = request.get("messages", [])
        tool_text = "\n".join(
            str(item.get("content", ""))
            for item in messages
            if item.get("role") == "tool"
        )
        last_user = ""
        for item in reversed(messages):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break
        with self.lock:
            type(self).count += 1
        if "远程询问测试" in last_user:
            last = {}
            for item in reversed(messages):
                if item.get("role") != "system":
                    last = item
                    break
            if last.get("role") == "tool":
                message = {
                    "role": "assistant",
                    "content": "远端询问完成："
                    + str(last.get("content", "")),
                }
            else:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "call-remote-question",
                            "type": "function",
                            "function": {
                                "name": "ask_user_question",
                                "arguments": json.dumps(
                                    {
                                        "header": "远端选择",
                                        "question": "选哪个？",
                                        "options": [
                                            {"label": "甲方案"},
                                            {"label": "乙方案"},
                                        ],
                                    },
                                    ensure_ascii=False,
                                ),
                            },
                        }
                    ],
                }
        elif "remote-session-ok" in tool_text:
            message = {"role": "assistant", "content": "远端会话完成"}
        else:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "call-remote-session",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps({"command": COMMAND}),
                        },
                    }
                ],
            }
        body = json.dumps({"choices": [{"message": message}]}).encode()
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


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_remote_session.py <jing>", file=sys.stderr)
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

    with tempfile.TemporaryDirectory(prefix="jing-remote-session-") as root:
        server_state = os.path.join(root, "server-state")
        server_ws = os.path.join(root, "server-workspace")
        client_state = os.path.join(root, "client-state")
        client_ws = os.path.join(root, "client-workspace")
        os.makedirs(server_ws)
        os.makedirs(client_ws)
        wrapper = os.path.join(root, "fake-ssh.sh")
        Path(wrapper).write_text(
            "#!/bin/sh\n"
            f"export JING_STATE_DIR='{server_state}'\n"
            f"export JING_WORKSPACE='{server_ws}'\n"
            f"exec '{binary}' --mode rpc\n",
            encoding="utf-8",
        )
        os.chmod(wrapper, stat.S_IRWXU)
        socket_path = os.path.join(root, "agency.sock")
        environment = os.environ.copy()
        environment.update({
            "JING_STATE_DIR": client_state,
            "JING_WORKSPACE": client_ws,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{model.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_REMOTE_SSH": wrapper,
        })
        # The remote-session client window needs the "允许远程连接" switch.
        subprocess.run(
            [binary, "--mode", "rpc"],
            input='{"id":1,"type":"shutdown"}\n',
            env=environment, capture_output=True, text=True, timeout=30)
        database = sqlite3.connect(
            os.path.join(client_state, "jing.sqlite3"), timeout=5)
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
        process = subprocess.Popen(
            [binary, "--remote-session", "box", "--agency", socket_path,
             "--quit-after-ms", "60000"],
            env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        agent = None
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 15)
            agent = Agent(sock)
            agent.call("session.hello",
                       {"protocol": "libliui-agency/0.3",
                        "profile": "agent"})
            nodes = wait_for(
                agent.snapshot,
                lambda v: any(n.get("id") == "jing.window" for n in v),
                time.monotonic() + 15, "remote client window")
            window = next(n for n in nodes if n.get("id") == "jing.window")
            if "远程会话 box" not in str(window.get("description", "")):
                print(f"window description lacks remote session: {window}",
                      file=sys.stderr)
                return 1
            response = agent.call(
                "command",
                {"name": "wish.submit", "args": {"text": "远程会话测试"}},
            )
            if not response.get("result", {}).get("result", {}).get(
                    "submitted"):
                print(f"wish.submit failed: {response}", file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda v: any(n.get("id") == "jing.approval"
                              and COMMAND in str(n.get("value", ""))
                              for n in v),
                time.monotonic() + 15, "remote approval request")
            allow = agent.call(
                "command", {"name": "approval.allow", "args": {}})
            if not allow.get("result", {}).get("result", {}).get(
                    "allowed", True):
                pass
            wait_for(
                agent.snapshot,
                lambda v: any(
                    str(n.get("id", "")).startswith("jing.message.")
                    and "远端会话完成" in str(n.get("value", ""))
                    for n in v),
                time.monotonic() + 20, "remote answer shown in client")

            server_db = os.path.join(server_state, "jing.sqlite3")
            server_events = query(
                server_db,
                "SELECT kind, text FROM events WHERE text LIKE "
                "'%远端会话完成%' OR text LIKE '%远程会话测试%'")
            server_sessions = query(server_db, "SELECT id FROM sessions")
            if not server_events or not server_sessions:
                print(f"server session missing: {server_events} "
                      f"{server_sessions}", file=sys.stderr)
                return 1
            if not Path(server_ws, "remote-session.txt").is_file():
                print("remote shell command did not run on the server",
                      file=sys.stderr)
                return 1
            # The client's own (local) state dir must not hold that session.
            client_db = os.path.join(client_state, "jing.sqlite3")
            if os.path.exists(client_db):
                local_rows = query(
                    client_db,
                    "SELECT id FROM sessions WHERE id = '" +
                    server_sessions[0][0] + "'")
                if local_rows:
                    print("remote session leaked into local sessions",
                          file=sys.stderr)
                    return 1
            mirror_db = os.path.join(
                client_state, "remote", "box", "jing.sqlite3")
            mirror_sessions = query(mirror_db, "SELECT id FROM sessions")
            mirror_events = query(
                mirror_db,
                "SELECT text FROM events WHERE text = '远端会话完成'")
            if not mirror_sessions or not mirror_events:
                print(f"client mirror incomplete: {mirror_sessions} "
                      f"{mirror_events}", file=sys.stderr)
                return 1

            # ask_user_question over the remote session: the server-side
            # agent asks, the client window shows the modal, the selected
            # option travels back as a question response.
            response = agent.call(
                "command",
                {"name": "wish.submit", "args": {"text": "远程询问测试"}},
            )
            if not response.get("result", {}).get("result", {}).get(
                    "submitted"):
                print(f"question wish.submit failed: {response}",
                      file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda v: any(n.get("id") == "jing.question"
                              for n in v)
                and any(n.get("id") == "jing.question.option.1"
                        for n in v),
                time.monotonic() + 15, "remote question dialog")
            agent.call(
                "act",
                {"node": "jing.question.option.1", "action": "invoke"},
            )
            wait_for(
                agent.snapshot,
                lambda v: any(
                    str(n.get("id", "")).startswith("jing.message.")
                    and "远端询问完成" in str(n.get("value", ""))
                    for n in v),
                time.monotonic() + 20, "remote question answer shown")
            mirror_answer = query(
                mirror_db,
                "SELECT text FROM events WHERE text LIKE "
                "'%远端询问完成%'")
            if not mirror_answer or "乙方案" not in mirror_answer[-1][0]:
                print(f"remote question selection missing from mirror: "
                      f"{mirror_answer}", file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
            err = process.stderr.read() if process.stderr else ""
            if process.returncode not in (0, -15, None) and err:
                print("client stderr tail:", err[-1200:], file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
