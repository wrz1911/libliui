#!/usr/bin/env python3
"""Remote execution-host attribution over --unix-socket.

Runs jing --mode rpc against a libliui-unixd; the fake model asks for one
shell command. The operation ledger must record that the command ran on the
remote host: exec_host_kind='remote', the daemon's host_id/boot_id from
hello, and the remote process-group pid.
"""

from __future__ import annotations

import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
    requests = 0
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        del request
        with self.lock:
            type(self).requests += 1
            count = type(self).requests
        if count == 1:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "remote-shell",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps(
                                {"command": "printf remote-shell"}
                            ),
                        },
                    }
                ],
            }
        else:
            message = {"role": "assistant", "content": "远端完成"}
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def unix_request(sock: socket.socket, value: dict) -> dict:
    sock.sendall((json.dumps(value) + "\n").encode("utf-8"))
    buffer = b""
    while b"\n" not in buffer:
        chunk = sock.recv(4096)
        if not chunk:
            raise RuntimeError("unixd closed the connection")
        buffer += chunk
    return json.loads(buffer.split(b"\n", 1)[0].decode("utf-8"))


def connect_unix(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(5)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.03)
    raise TimeoutError(f"no unixd listener at {path}")


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_jing_remote_attribution.py <jing> <unixd>",
              file=sys.stderr)
        return 2
    jing_binary = os.path.abspath(sys.argv[1])
    unixd_binary = os.path.abspath(sys.argv[2])
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-remote-attr-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    daemon_socket = os.path.join(state.name, "unixd.sock")
    daemon = subprocess.Popen(
        [unixd_binary, "--socket", daemon_socket],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
        text=True,
        cwd=state.name,
    )
    environment = os.environ.copy()
    environment.update(
        {
            "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{model.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    process = None
    try:
        hello_sock = connect_unix(daemon_socket, time.monotonic() + 8)
        try:
            hello = unix_request(
                hello_sock, {"op": "hello", "protocol": "libliui-unix/0.1"}
            )["result"]
        finally:
            hello_sock.close()
        if not hello.get("host_id") or not hello.get("boot_id"):
            print(f"unixd hello has no host identity: {hello}",
                  file=sys.stderr)
            return 1

        process = subprocess.Popen(
            [jing_binary, "--mode", "rpc", "--unix-socket", daemon_socket],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=environment,
        )
        assert process.stdin is not None and process.stdout is not None
        process.stdin.write(
            json.dumps({"id": 1, "type": "prompt",
                        "text": "remote shell test"}) + "\n"
        )
        process.stdin.flush()
        deadline = time.monotonic() + 30
        finished = False
        while time.monotonic() < deadline:
            line = process.stdout.readline()
            if not line:
                break
            try:
                message = json.loads(line)
            except Exception:
                continue
            if message.get("type") == "approval_request":
                process.stdin.write(
                    json.dumps({"id": 2, "type": "approval",
                                "allow": True}) + "\n"
                )
                process.stdin.flush()
                continue
            if message.get("type") == "event" and \
                    message.get("event") == "turn_finished":
                finished = True
                break
        if not finished:
            print("turn did not finish", file=sys.stderr)
            return 1
        process.stdin.write(json.dumps({"id": 9, "type": "shutdown"}) + "\n")
        process.stdin.flush()
        process.wait(timeout=15)

        database = sqlite3.connect(
            "file:" + os.path.join(state.name, "jing.sqlite3") + "?mode=ro",
            uri=True,
        )
        try:
            row = database.execute(
                "SELECT tool, workspace_root, exec_host_kind, "
                "exec_host_id, exec_hostname, exec_boot_id, pid "
                "FROM operations WHERE command LIKE 'printf remote-shell%' "
                "ORDER BY id DESC LIMIT 1"
            ).fetchone()
        finally:
            database.close()
        if row is None:
            print("remote operation missing from the ledger",
                  file=sys.stderr)
            return 1
        (tool, _, kind, host_id, hostname, boot_id, pid) = row
        if tool != "shell":
            print(f"unexpected operation tool: {row!r}", file=sys.stderr)
            return 1
        if kind != "remote":
            print(f"operation not attributed to the remote host: {row!r}",
                  file=sys.stderr)
            return 1
        if host_id != hello["host_id"] or boot_id != hello["boot_id"] or \
                hostname != hello.get("hostname"):
            print(
                "operation host identity does not match unixd hello: "
                f"{row!r} vs {hello!r}",
                file=sys.stderr,
            )
            return 1
        if not pid or pid <= 0:
            print(f"remote pid missing from the operation: {row!r}",
                  file=sys.stderr)
            return 1
        print("remote attribution test passed")
        return 0
    finally:
        if process is not None and process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
        if daemon.poll() is None:
            daemon.terminate()
            try:
                daemon.wait(timeout=5)
            except subprocess.TimeoutExpired:
                daemon.kill()
                daemon.wait(timeout=5)
        model.shutdown()
        model.server_close()
        state.cleanup()


if __name__ == "__main__":
    raise SystemExit(main())
