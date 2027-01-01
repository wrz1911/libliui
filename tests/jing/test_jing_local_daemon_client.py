#!/usr/bin/env python3
"""Local RPC daemon + a plain Jing window on the same state dir.

When the headless RPC server holds the rpc-server lock, a local window
(no --remote-session) attaches to it as a client over the local
rpc-server.sock (relay child) instead of writing the session store
itself. The daemon is then the only writer.

Checks:
  - the window's `jing.window` description says 本机服务端 (client mode)
    and its mirror store `<state>/remote/local-daemon/jing.sqlite3` exists;
  - a wish submitted from the window goes through the daemon: the user
    message, the approval, the shell command and the final answer all land
    in the daemon's state DB, and the shell command really ran (file in
    the workspace);
  - closing the window does not stop the daemon (socket still there).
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

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from testkit import Agent, connect_with_retry, wait_for

COMMAND = "printf local-daemon-ok > local-daemon.txt; printf local-daemon-ok"


class ModelHandler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        tool_text = "\n".join(
            str(item.get("content", ""))
            for item in request.get("messages", [])
            if item.get("role") == "tool"
        )
        if "local-daemon-ok" in tool_text:
            message = {"role": "assistant", "content": "本机守护完成"}
        else:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "call-local-daemon",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps({"command": COMMAND}),
                        },
                    }
                ],
            }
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


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_local_daemon_client.py <jing>",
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
    with tempfile.TemporaryDirectory(prefix="jing-local-daemon-") as root:
        state = os.path.join(root, "state")
        workspace = os.path.join(root, "workspace")
        os.makedirs(workspace)
        environment = os.environ.copy()
        environment.update({
            "JING_DESKTOP_NOTIFY": "0",
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{model.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state,
            "JING_WORKSPACE": workspace,
        })
        daemon = subprocess.Popen(
            [binary, "--mode", "rpc", "--serve", "--headless"],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=environment,
        )
        socket_path = os.path.join(state, "rpc-server.sock")
        window = None
        agent = None
        try:
            deadline = time.time() + 15.0
            while time.time() < deadline and not os.path.exists(socket_path):
                time.sleep(0.05)
            if not os.path.exists(socket_path):
                raise RuntimeError("daemon socket did not appear")

            agency = os.path.join(root, "agency.sock")
            window = subprocess.Popen(
                [binary, "--agency", agency,
                 "--quit-after-ms", "90000"],
                env=environment, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, text=True)
            sock = connect_with_retry(agency, time.monotonic() + 15)
            agent = Agent(sock)
            agent.call("session.hello",
                       {"protocol": "libliui-agency/0.2",
                        "profile": "agent"})
            nodes = wait_for(
                agent.snapshot,
                lambda v: any(n.get("id") == "jing.window" for n in v),
                time.monotonic() + 20, "local daemon client window")
            window_node = next(
                n for n in nodes if n.get("id") == "jing.window")
            description = str(window_node.get("description", ""))
            if "本机服务端" not in description:
                raise RuntimeError(
                    f"window did not attach to the daemon: {description!r}")
            mirror = os.path.join(state, "remote", "local-daemon",
                                  "jing.sqlite3")
            if not os.path.exists(mirror):
                raise RuntimeError("mirror store missing")

            response = agent.call(
                "command",
                {"name": "wish.submit", "args": {"text": "本机守护测试"}},
            )
            if not response.get("result", {}).get("result", {}).get(
                    "submitted"):
                raise RuntimeError(f"wish.submit failed: {response}")
            wait_for(
                agent.snapshot,
                lambda v: any(
                    n.get("id") == "jing.approval"
                    and COMMAND in str(n.get("value", ""))
                    for n in v),
                time.monotonic() + 20, "approval request in window")
            agent.call("command", {"name": "approval.allow", "args": {}})
            wait_for(
                agent.snapshot,
                lambda v: any(
                    str(n.get("id", "")).startswith("jing.message.")
                    and "本机守护完成" in str(n.get("value", ""))
                    for n in v),
                time.monotonic() + 30, "answer shown in window")

            server_db = os.path.join(state, "jing.sqlite3")
            rows = query(
                server_db,
                "SELECT text FROM events WHERE text LIKE "
                "'%本机守护完成%' OR text LIKE '%本机守护测试%'")
            if len(rows) < 2:
                raise RuntimeError(f"daemon DB missing entries: {rows!r}")
            if not os.path.isfile(os.path.join(workspace,
                                               "local-daemon.txt")):
                raise RuntimeError(
                    "shell command did not run on the daemon")
            mirror_rows = query(
                mirror,
                "SELECT text FROM events WHERE text = '本机守护完成'")
            if not mirror_rows:
                raise RuntimeError("mirror missing the answer")

            # Closing the window leaves the daemon serving.
            agent.close()
            agent = None
            window.terminate()
            window.wait(timeout=5)
            window = None
            time.sleep(0.5)
            if daemon.poll() is not None:
                raise RuntimeError("daemon exited when the window closed")
            if not os.path.exists(socket_path):
                raise RuntimeError("daemon socket removed")
        except Exception as error:
            print(f"local daemon client test failed: {error}",
                  file=sys.stderr)
            for name, proc in (("daemon", daemon), ("window", window)):
                if proc is None:
                    continue
                try:
                    stderr = proc.stderr.read() if proc.stderr else ""
                except Exception:
                    stderr = ""
                if stderr:
                    print(f"--- {name} stderr ---\n{stderr}",
                          file=sys.stderr)
            return 1
        finally:
            if agent is not None:
                try:
                    agent.close()
                except Exception:
                    pass
            if window is not None:
                try:
                    window.terminate()
                    window.wait(timeout=3)
                except Exception:
                    window.kill()
            try:
                daemon.terminate()
                daemon.wait(timeout=3)
            except Exception:
                daemon.kill()
        model.shutdown()
        model.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
