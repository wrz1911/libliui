#!/usr/bin/env python3
"""Named remote hosts over --unix-socket / RPC.

Configures a host entry with host.add, switches to it with host.select
mid-session (shell then runs on the unixd and the ledger records the remote
execution host), switches back to local, stores it as the default
(host.default), restarts and checks the default is used at startup, and
finally removes it again.
"""

from __future__ import annotations

import json
import os
import queue
import socket
import sqlite3
import subprocess
import sys
from pathlib import Path
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
    counter = 0
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        last = {}
        for item in reversed(request.get("messages", [])):
            if item.get("role") != "system":
                last = item
                break
        has_tool = last.get("role") == "tool"
        last_user = ""
        for item in reversed(request.get("messages", [])):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break
        if not has_tool:
            if last_user.startswith("remote-fs-check "):
                path = last_user.split(" ", 1)[1]
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "host-fs",
                            "type": "function",
                            "function": {
                                "name": "fs_edit",
                                "arguments": json.dumps(
                                    {
                                        "path": path,
                                        "old_string": "alpha",
                                        "new_string": "ALPHA",
                                    }
                                ),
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
                return
            with self.lock:
                ModelHandler.counter += 1
                index = ModelHandler.counter
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": f"host-shell-{index}",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps(
                                {"command": f"printf host-test-{index}"}
                            ),
                        },
                    }
                ],
            }
        else:
            message = {"role": "assistant", "content": "ok"}
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


class Rpc:
    def __init__(self, binary: str, env: dict, extra: list[str]) -> None:
        self.proc = subprocess.Popen(
            [binary, "--mode", "rpc", *extra],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=env,
        )
        self.queue: queue.Queue[dict] = queue.Queue()
        self.next_id = 1
        self.reader = threading.Thread(target=self._read, daemon=True)
        self.reader.start()

    def _read(self) -> None:
        assert self.proc.stdout is not None
        for line in self.proc.stdout:
            try:
                self.queue.put(json.loads(line))
            except Exception:
                pass

    def _approve(self) -> None:
        assert self.proc.stdin is not None
        self.proc.stdin.write(
            json.dumps({"id": 999, "type": "approval", "allow": True}) + "\n"
        )
        self.proc.stdin.flush()

    def call(self, payload: dict, timeout: float = 20.0) -> dict:
        assert self.proc.stdin is not None
        request_id = payload.setdefault("id", self.next_id)
        self.next_id += 1
        self.proc.stdin.write(json.dumps(payload, ensure_ascii=False) + "\n")
        self.proc.stdin.flush()
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                message = self.queue.get(timeout=0.2)
            except queue.Empty:
                continue
            if message.get("type") == "approval_request":
                self._approve()
                continue
            if message.get("type") == "response" and message.get("id") == request_id:
                return message
        raise RuntimeError(f"timeout waiting for response {payload!r}")

    def prompt(self, text: str, timeout: float = 30.0) -> None:
        response = self.call({"type": "prompt", "text": text})
        if not response.get("ok"):
            raise RuntimeError(f"prompt rejected: {response!r}")
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                message = self.queue.get(timeout=0.2)
            except queue.Empty:
                continue
            if message.get("type") == "approval_request":
                self._approve()
                continue
            if message.get("type") == "event" and \
                    message.get("event") == "turn_finished":
                # turn_finished fires before worker tail clears running flag;
                # per AGENTS.md 6.1 wait until get_state busy == False.
                busy_deadline = time.monotonic() + 5.0
                while time.monotonic() < busy_deadline:
                    st = self.call({"type": "get_state"}, timeout=5.0)
                    if st.get("ok") and not st.get("data", {}).get("busy", True):
                        return
                    time.sleep(0.02)
                return
        raise RuntimeError("turn did not finish")

    def close(self) -> None:
        try:
            self.call({"type": "shutdown"}, timeout=10)
        except Exception:
            pass
        self.proc.terminate()
        try:
            self.proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            self.proc.kill()
            self.proc.wait(timeout=5)


def unix_hello(path: str) -> dict:
    sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "unixd"))
    from wire02 import WireClient
    with WireClient(path, timeout=5.0) as c:
        return c.hello_result


def operation_for(db_path: str, command: str):
    database = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
    try:
        return database.execute(
            "SELECT exec_host_kind, exec_host_id, exec_hostname, "
            "exec_boot_id, pid FROM operations WHERE command LIKE ? "
            "ORDER BY id DESC LIMIT 1",
            (f"%{command}%",),
        ).fetchone()
    finally:
        database.close()


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_jing_remote_hosts.py <jing> <unixd>",
              file=sys.stderr)
        return 2
    jing_binary = os.path.abspath(sys.argv[1])
    unixd_binary = os.path.abspath(sys.argv[2])
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-hosts-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    daemon_socket = os.path.join(state.name, "unixd.sock")
    daemon = subprocess.Popen(
        [unixd_binary, "--socket", daemon_socket],
        stdout=subprocess.DEVNULL,
        stderr=subprocess.DEVNULL,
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
    db_path = os.path.join(state.name, "jing.sqlite3")
    rpc = None
    try:
        for _ in range(200):
            if os.path.exists(daemon_socket):
                break
            time.sleep(0.03)
        hello = unix_hello(daemon_socket)

        rpc = Rpc(jing_binary, environment, [])
        listed = rpc.call({"type": "host.list"})
        if not listed.get("ok") or listed["data"]["hosts"]:
            print(f"unexpected initial hosts: {listed}", file=sys.stderr)
            return 1
        if listed["data"].get("remote_connections_enabled") is not False:
            print(f"remote connections should default off: {listed}",
                  file=sys.stderr)
            return 1
        # Remote hosts require the settings switch "允许远程连接".
        disabled = rpc.call({"type": "host.select", "name": "box"})
        if disabled.get("ok"):
            print(f"host.select worked with switch off: {disabled}",
                  file=sys.stderr)
            return 1
        database = sqlite3.connect(db_path, timeout=5)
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
        state_now = rpc.call({"type": "get_state"})
        if state_now["data"].get("host") != "" or \
                state_now["data"].get("exec_host_kind") != "local":
            print(f"unexpected initial state: {state_now}", file=sys.stderr)
            return 1

        added = rpc.call({"type": "host.add",
                          "name": "box", "socket": daemon_socket})
        if not added.get("ok"):
            print(f"host.add failed: {added}", file=sys.stderr)
            return 1
        # An ssh host without remote_socket is rejected on select.
        rpc.call({"type": "host.add", "name": "broken",
                  "socket": daemon_socket + ".ssh", "ssh": "nobody@example"})
        broken = rpc.call({"type": "host.select", "name": "broken"})
        if broken.get("ok"):
            print(f"broken ssh host was accepted: {broken}", file=sys.stderr)
            return 1
        rpc.call({"type": "host.remove", "name": "broken"})

        # Local operation first.
        rpc.prompt("local host check")
        local_row = operation_for(db_path, "host-test-1")
        if local_row is None or local_row[0] != "local":
            print(f"local operation misattributed: {local_row!r}",
                  file=sys.stderr)
            return 1

        selected = rpc.call({"type": "host.select", "name": "box"})
        if not selected.get("ok") or \
                selected["data"].get("exec_host_kind") != "remote":
            print(f"host.select failed: {selected}", file=sys.stderr)
            return 1
        state_now = rpc.call({"type": "get_state"})
        if state_now["data"].get("host") != "box" or \
                state_now["data"].get("exec_host_kind") != "remote":
            print(f"state after select: {state_now}", file=sys.stderr)
            return 1

        # Mid-session switch takes effect for the next turn's shell call.
        rpc.prompt("remote host check")
        remote_row = operation_for(db_path, "host-test-2")
        if (
            remote_row is None
            or remote_row[0] != "remote"
            or remote_row[1] != hello["host_id"]
            or remote_row[3] != hello["boot_id"]
            or not remote_row[4]
            or remote_row[4] <= 0
        ):
            print(f"remote operation misattributed: {remote_row!r}",
                  file=sys.stderr)
            return 1

        back = rpc.call({"type": "host.select", "name": "local"})
        if not back.get("ok") or \
                back["data"].get("exec_host_kind") != "local":
            print(f"host.select local failed: {back}", file=sys.stderr)
            return 1
        rpc.prompt("back to local")
        back_row = operation_for(db_path, "host-test-3")
        if back_row is None or back_row[0] != "local":
            print(f"local operation after switch back: {back_row!r}",
                  file=sys.stderr)
            return 1

        # Store the host as default and restart: it is used at startup.
        defaulted = rpc.call({"type": "host.default", "name": "box"})
        if not defaulted.get("ok"):
            print(f"host.default failed: {defaulted}", file=sys.stderr)
            return 1
        rpc.close()
        rpc = Rpc(jing_binary, environment, [])
        state_now = rpc.call({"type": "get_state"})
        if state_now["data"].get("host") != "box" or \
                state_now["data"].get("exec_host_kind") != "remote":
            print(f"default host not used at startup: {state_now}",
                  file=sys.stderr)
            return 1
        rpc.prompt("startup default host")
        startup_row = operation_for(db_path, "host-test-4")
        if startup_row is None or startup_row[0] != "remote" or \
                startup_row[1] != hello["host_id"]:
            print(f"startup default host misattributed: {startup_row!r}",
                  file=sys.stderr)
            return 1
        remote_fs_path = os.path.join(state.name, "remote-fs-check.txt")
        with open(remote_fs_path, "w", encoding="utf-8") as handle:
            handle.write("alpha\n")
        rpc.prompt("remote-fs-check " + remote_fs_path)
        with open(remote_fs_path, encoding="utf-8") as handle:
            if handle.read() != "ALPHA\n":
                print("default host fs_edit did not reach unixd",
                      file=sys.stderr)
                return 1
        rpc.close()
        rpc = None

        # Unknown --unix-host is a startup error (exit code 2).
        unknown = subprocess.run(
            [jing_binary, "--mode", "rpc", "--unix-host", "nope"],
            env=environment,
            input="",
            capture_output=True,
            text=True,
            timeout=20,
        )
        if unknown.returncode != 2 or "unknown unix host" not in unknown.stderr:
            print(f"unknown --unix-host not rejected: rc={unknown.returncode} "
                  f"stderr={unknown.stderr!r}", file=sys.stderr)
            return 1

        # host.remove drops the default too.
        rpc = Rpc(jing_binary, environment, [])
        removed = rpc.call({"type": "host.remove", "name": "box"})
        if not removed.get("ok"):
            print(f"host.remove failed: {removed}", file=sys.stderr)
            return 1
        listed = rpc.call({"type": "host.list"})
        if listed["data"]["hosts"] or listed["data"].get("default"):
            print(f"host still listed after remove: {listed}",
                  file=sys.stderr)
            return 1
        # An ssh host whose tunnel command fails is reported at startup.
        fakebin = os.path.join(state.name, "bin")
        os.makedirs(fakebin, exist_ok=True)
        fake_ssh = os.path.join(fakebin, "ssh")
        with open(fake_ssh, "w", encoding="utf-8") as handle:
            handle.write("#!/bin/sh\nexit 7\n")
        os.chmod(fake_ssh, 0o755)
        added = rpc.call({"type": "host.add", "name": "tunnel",
                          "socket": os.path.join(state.name, "tunnel.sock"),
                          "ssh": "user@example",
                          "remote_socket": "/run/user/1000/libliui/unix.sock"})
        if not added.get("ok"):
            print(f"host.add tunnel failed: {added}", file=sys.stderr)
            return 1
        rpc.close()
        rpc = None
        env_ssh = dict(environment)
        env_ssh["PATH"] = fakebin + os.pathsep + environment.get("PATH", "")
        failed = subprocess.run(
            [jing_binary, "--mode", "rpc", "--unix-host", "tunnel"],
            env=env_ssh, input="", capture_output=True, text=True,
            timeout=30,
        )
        if failed.returncode != 1 or "ssh 隧道" not in failed.stderr:
            print(f"ssh tunnel failure not reported: rc={failed.returncode} "
                  f"stderr={failed.stderr!r}", file=sys.stderr)
            return 1
        print("remote hosts test passed")
        return 0
    finally:
        if rpc is not None:
            rpc.close()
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
