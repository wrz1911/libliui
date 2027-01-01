#!/usr/bin/env python3
"""Two writers on one state dir: a headless RPC daemon and a plain
`--mode rpc` process alternating on the same session.

Before the fix both processes cached their own `next_entry_id_`; the
second writer's INSERT hit UNIQUE(session_id, seq) and the prompt failed
with "无法写入用户消息". Now the seq is allocated inside the BEGIN
IMMEDIATE transaction with MAX(seq)+1, so both writers succeed and the
session's seq sequence stays contiguous without duplicates.

Checks:
  - the daemon accepts a prompt and finishes the turn;
  - the plain process (same state dir, takes jing.lock) accepts a prompt
    and finishes the turn;
  - alternating writes both succeed;
  - the second plain process never opens jing.sqlite3 directly (/proc/<pid>/fd)
    because it relays to the single writer owner;
  - the events table for the session has contiguous seq 1..N (no gaps or
    duplicates) and contains both user messages and both answers.
"""

from __future__ import annotations

import json
import os
import queue
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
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
        message = {"role": "assistant", "content": "答复:" + last_user}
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


class RawClient:
    """JSONL client over the daemon's Unix socket."""

    def __init__(self, path: str):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(path)
        self.incoming: queue.Queue[dict] = queue.Queue()
        self.next_id = 1
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        buffer = b""
        while True:
            try:
                chunk = self.sock.recv(65536)
            except OSError:
                break
            if not chunk:
                break
            buffer += chunk
            while b"\n" in buffer:
                line, buffer = buffer.split(b"\n", 1)
                try:
                    self.incoming.put(json.loads(line.decode("utf-8")))
                except Exception:
                    continue

    def send(self, value: dict) -> int:
        command_id = self.next_id
        self.next_id += 1
        self.sock.sendall(
            (json.dumps(dict(value, id=command_id), ensure_ascii=False)
             + "\n").encode("utf-8"))
        return command_id

    def wait_for(self, predicate, timeout: float = 20.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = self.incoming.get(
                    timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError("timeout waiting for daemon output")

    def response_for(self, command_id: int,
                     timeout: float = 20.0) -> dict:
        return self.wait_for(
            lambda value: value.get("type") == "response"
            and value.get("id") == command_id,
            timeout,
        )

    def close(self) -> None:
        try:
            self.sock.close()
        except OSError:
            pass


class ProcessClient:
    """Plain `--mode rpc` process on stdin/stdout."""

    def __init__(self, command: list[str], environment: dict[str, str]):
        self.process = subprocess.Popen(
            command,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            bufsize=1,
            env=environment,
        )
        assert self.process.stdin is not None
        assert self.process.stdout is not None
        self.incoming: queue.Queue[dict] = queue.Queue()
        self.next_id = 1
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        assert self.process.stdout is not None
        for line in self.process.stdout:
            try:
                self.incoming.put(json.loads(line))
            except Exception:
                self.incoming.put({"raw": line})

    def send(self, value: dict) -> int:
        command_id = self.next_id
        self.next_id += 1
        self.process.stdin.write(  # type: ignore[union-attr]
            json.dumps(dict(value, id=command_id), ensure_ascii=False)
            + "\n")
        self.process.stdin.flush()  # type: ignore[union-attr]
        return command_id

    def wait_for(self, predicate, timeout: float = 20.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = self.incoming.get(
                    timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError("timeout waiting for local process output")

    def response_for(self, command_id: int,
                     timeout: float = 20.0) -> dict:
        return self.wait_for(
            lambda value: value.get("type") == "response"
            and value.get("id") == command_id,
            timeout,
        )

    def stop(self) -> None:
        try:
            self.process.terminate()
            self.process.wait(timeout=3)
        except Exception:
            self.process.kill()


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_shared_state.py <jing>",
              file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    state = tempfile.TemporaryDirectory(prefix="libliui-shared-state-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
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
    daemon = subprocess.Popen(
        [binary, "--mode", "rpc", "--serve", "--headless"],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=environment,
    )
    socket_path = os.path.join(state.name, "rpc-server.sock")
    client = None
    local = None
    try:
        deadline = time.time() + 15.0
        while time.time() < deadline and not os.path.exists(socket_path):
            time.sleep(0.05)
        if not os.path.exists(socket_path):
            raise RuntimeError("daemon socket did not appear")
        client = RawClient(socket_path)
        state_reply = client.response_for(
            client.send({"type": "get_state"}))
        session_id = state_reply["data"]["session_id"]

        # The plain process loads the same state dir and the same session
        # (it takes jing.lock, which is free because no GUI is open).
        local = ProcessClient([binary, "--mode", "rpc"], environment)
        local_state = local.response_for(
            local.send({"type": "get_state"}))
        if local_state["data"]["session_id"] != session_id:
            raise RuntimeError(
                f"local process on another session: {local_state!r}")

        # Alternate writes on the shared session.
        for round_index in range(3):
            daemon_text = f"daemon-{round_index}"
            accepted = client.response_for(
                client.send({"type": "prompt", "text": daemon_text}))
            if not accepted.get("ok") or \
                    not accepted["data"].get("accepted"):
                raise RuntimeError(
                    f"daemon prompt {round_index} failed: {accepted!r}")
            client.wait_for(
                lambda value: value.get("type") == "event"
                and value.get("event") == "turn_finished")

            local_text = f"local-{round_index}"
            accepted = local.response_for(
                local.send({"type": "prompt", "text": local_text}))
            if not accepted.get("ok"):
                raise RuntimeError(
                    f"local prompt {round_index} failed: {accepted!r}")
            local.wait_for(
                lambda value: value.get("type") == "event"
                and value.get("event") == "turn_finished")

        # R9 G1 单写者铁证：第二进程 local 全程经 RPC relay 接入 owner，绝不直接打开主库 SQLite 文件。
        fd_dir = f"/proc/{local.process.pid}/fd"
        opened_targets = []
        for fd_name in os.listdir(fd_dir):
            try:
                opened_targets.append(os.readlink(os.path.join(fd_dir, fd_name)))
            except OSError:
                pass
        leaked = [
            path for path in opened_targets
            if os.path.basename(path) in (
                "jing.sqlite3", "jing.sqlite3-wal",
                "jing.sqlite3-shm", "jing.sqlite3-journal",
            )
        ]
        if leaked:
            raise RuntimeError(
                f"second process holds direct SQLite fds: {leaked}")
        daemon_fds = [
            os.readlink(os.path.join(f"/proc/{daemon.pid}/fd", fd_name))
            for fd_name in os.listdir(f"/proc/{daemon.pid}/fd")
            if os.path.exists(os.path.join(f"/proc/{daemon.pid}/fd", fd_name))
            or os.path.lexists(os.path.join(f"/proc/{daemon.pid}/fd", fd_name))
        ]
        if not any(os.path.basename(p) == "jing.sqlite3" for p in daemon_fds):
            raise RuntimeError("owner daemon does not hold jing.sqlite3 fd")

        db_path = os.path.join(state.name, "jing.sqlite3")
        db = sqlite3.connect("file:" + db_path + "?mode=ro", uri=True)
        try:
            rows = db.execute(
                "SELECT seq, kind, text FROM events WHERE session_id = ? "
                "ORDER BY seq", (session_id,)).fetchall()
        finally:
            db.close()
        seqs = [row[0] for row in rows]
        if not seqs:
            raise RuntimeError("no events in shared session")
        if seqs != list(range(1, len(seqs) + 1)):
            raise RuntimeError(
                f"seq not contiguous after shared writes: {seqs}")
        texts = {row[2] for row in rows}
        for round_index in range(3):
            for expected in (f"daemon-{round_index}",
                             f"答复:daemon-{round_index}",
                             f"local-{round_index}",
                             f"答复:local-{round_index}"):
                if expected not in texts:
                    raise RuntimeError(
                        f"missing event {expected!r}; have {sorted(texts)}")
        users = [row for row in rows if row[1] == "user"]
        if len(users) != 6:
            raise RuntimeError(f"expected 6 user events, got {users!r}")

        client.response_for(client.send({"type": "shutdown"}))
        client.close()
        client = None
        local.stop()
        local = None
        daemon.terminate()
        daemon.wait(timeout=15)
    except Exception as error:
        print(f"shared state test failed: {error}", file=sys.stderr)
        try:
            daemon.kill()
        except Exception:
            pass
        return 1
    finally:
        if client is not None:
            client.close()
        if local is not None:
            local.stop()
        try:
            daemon.terminate()
            daemon.wait(timeout=5)
        except Exception:
            try:
                daemon.kill()
            except Exception:
                pass
        model.shutdown()
        model.server_close()
        state.cleanup()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
