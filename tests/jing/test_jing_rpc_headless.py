#!/usr/bin/env python3
"""Headless RPC server: `libliui_jing --mode rpc --serve --headless`.

The daemon has no GUI (WAYLAND_DISPLAY removed from its environment), no
stdio client (stdin is /dev/null) and stays alive with zero clients. It
only accepts clients through <state>/rpc-server.sock, so an ssh-spawned
`--mode rpc --serve` process (the usual remote-session entry) cannot take
the server lock and instead relays into this daemon.

Checks:
  - the daemon stays alive with no stdin and no clients; the socket exists;
  - raw socket client 1 gets "A"; an ssh-style `--mode rpc --serve` child
    relays to the daemon and gets "B"; its `shutdown` only leaves itself;
  - a client's `shutdown` does not stop the daemon; the next client reuses
    the freed id and is "A" again;
  - a prompt round-trip works through the daemon (fake model answer);
  - closing the only client mid-turn stops the orphaned turn (state busy
    false, lock_owner "") and the daemon keeps serving;
  - SIGTERM stops the daemon cleanly (exit 0) and removes the socket.
"""

from __future__ import annotations

import json
import os
import queue
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import ctypes
import sqlite3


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
        if "slow-headless" in last_user:
            time.sleep(4.0)
            message = {"role": "assistant", "content": "slow done"}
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


class RawClient:
    """A JSONL client over the Unix socket (no subprocess)."""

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
        value = dict(value)
        value["id"] = command_id
        self.sock.sendall(
            (json.dumps(value, ensure_ascii=False) + "\n").encode("utf-8"))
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
        raise RuntimeError("timeout waiting for socket RPC output")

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
    """An ssh-style `--mode rpc --serve` child (stdio JSONL)."""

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
        value = dict(value)
        value["id"] = command_id
        assert self.process.stdin is not None
        self.process.stdin.write(
            json.dumps(value, ensure_ascii=False) + "\n")
        self.process.stdin.flush()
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
        raise RuntimeError("timeout waiting for relay RPC output")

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


def wait_socket(path: str, timeout: float = 15.0) -> None:
    deadline = time.time() + timeout
    while time.time() < deadline:
        if os.path.exists(path):
            return
        time.sleep(0.05)
    raise RuntimeError(f"socket {path} did not appear")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_rpc_headless.py <jing>",
              file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    state = tempfile.TemporaryDirectory(prefix="libliui-rpc-headless-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    environment = os.environ.copy()
    environment.pop("WAYLAND_DISPLAY", None)
    environment.pop("WAYLAND_SOCKET", None)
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
    server = subprocess.Popen(
        [binary, "--mode", "rpc", "--serve", "--headless"],
        stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=environment,
    )
    server_out: list[str] = []

    def drain(stream) -> None:
        for line in stream:
            server_out.append(line)

    threading.Thread(target=drain, args=(server.stderr,),
                     daemon=True).start()
    threading.Thread(target=drain, args=(server.stdout,),
                     daemon=True).start()
    socket_path = os.path.join(state.name, "rpc-server.sock")
    client = None
    relay = None
    try:
        wait_socket(socket_path)
        time.sleep(1.0)
        if server.poll() is not None:
            raise RuntimeError(
                f"headless server exited with no input: {server.returncode}")

        # First socket client is "A".
        client = RawClient(socket_path)
        first = client.response_for(
            client.send({"type": "get_state"}))
        if not first.get("ok") or first["data"].get("client") != "A":
            raise RuntimeError(f"client A get_state: {first!r}")
        if first["data"].get("busy") is not False:
            raise RuntimeError(f"unexpected busy state: {first!r}")

        # The ssh-style `--mode rpc --serve` child cannot take the lock,
        # relays into the daemon and becomes client "B".
        relay = ProcessClient([binary, "--mode", "rpc", "--serve"],
                              environment)
        relay_state = relay.response_for(
            relay.send({"type": "get_state"}), timeout=25.0)
        if not relay_state.get("ok") or \
                relay_state["data"].get("client") != "B":
            raise RuntimeError(f"relay client: {relay_state!r}")
        relay.response_for(relay.send({"type": "shutdown"}))
        relay.process.wait(timeout=10)
        if relay.process.returncode != 0:
            raise RuntimeError(
                f"relay exit code {relay.process.returncode}")
        relay = None
        if server.poll() is not None:
            raise RuntimeError("daemon died when the relay left")

        # A client's shutdown only removes that client; the daemon stays.
        client.response_for(client.send({"type": "shutdown"}))
        client.close()
        client = None
        time.sleep(0.8)
        if server.poll() is not None:
            raise RuntimeError("daemon exited after the last client")
        if not os.path.exists(socket_path):
            raise RuntimeError("socket removed while daemon alive")

        # Reconnect: the freed id 1 is reused, so the new client is "A".
        client = RawClient(socket_path)
        again = client.response_for(client.send({"type": "get_state"}))
        if again["data"].get("client") != "A":
            raise RuntimeError(f"client id not reused: {again!r}")

        # Prompt round-trip through the headless daemon.
        accepted = client.response_for(
            client.send({"type": "prompt", "text": "hello"}))
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"prompt not accepted: {accepted!r}")
        client.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and value.get("text") == "OK")
        client.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished")

        # Closing the only client mid-turn stops the orphaned turn.
        accepted = client.response_for(
            client.send({"type": "prompt", "text": "slow-headless"}))
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"slow prompt not accepted: {accepted!r}")
        client.wait_for(
            lambda value: value.get("type") == "state"
            and value.get("busy") is True
            and value.get("lock_owner") == "A")
        client.close()
        client = None
        time.sleep(0.8)
        if server.poll() is not None:
            raise RuntimeError("daemon exited after owner disconnect")

        client = RawClient(socket_path)
        deadline = time.time() + 10.0
        state_reply = None
        while time.time() < deadline:
            reply = client.response_for(
                client.send({"type": "get_state"}))
            if reply.get("ok") and reply["data"].get("busy") is False:
                state_reply = reply
                break
            time.sleep(0.2)
        if state_reply is None:
            raise RuntimeError("orphaned turn was not stopped")
        if state_reply["data"].get("lock_owner") != "":
            raise RuntimeError(
                f"lock not cleared after orphan turn: {state_reply!r}")
        after = client.response_for(
            client.send({"type": "prompt", "text": "after orphan"}))
        if not after.get("ok") or not after["data"].get("accepted"):
            raise RuntimeError(f"prompt after orphan failed: {after!r}")
        client.wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished")

        # SIGTERM stops the daemon cleanly and removes the socket.
        server.terminate()
        server.wait(timeout=15)
        if server.returncode != 0:
            raise RuntimeError(
                f"daemon exit code {server.returncode}: "
                + "".join(server_out)[-500:])
        if os.path.exists(socket_path):
            raise RuntimeError("socket file left behind after SIGTERM")

        # RPC 路径回合结束时必须把 Agent 完整模型历史写入 session_state.history
        #（回归：曾只调 store.save_agent_history() 而未同步 agent->history()，
        #  导致 session_state.history 被空数组覆盖、重启后模型失忆且标题被重写）。
        db_path = os.path.join(state.name, "jing.sqlite3")
        conn = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
        row = conn.execute(
            "SELECT history FROM session_state ORDER BY history_version DESC LIMIT 1"
        ).fetchone()
        conn.close()
        if not row or row[0] is None:
            raise RuntimeError("session_state.history row missing after RPC turns")
        blob = bytes(row[0])
        zpos = blob.find(bytes([0x28, 0xb5, 0x2f, 0xfd]))
        if zpos >= 0:
            lib = ctypes.CDLL("libzstd.so.1")
            lib.ZSTD_getFrameContentSize.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
            lib.ZSTD_getFrameContentSize.restype = ctypes.c_ulonglong
            lib.ZSTD_decompress.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t]
            lib.ZSTD_decompress.restype = ctypes.c_size_t
            frame = blob[zpos:]
            fsize = lib.ZSTD_getFrameContentSize(frame, len(frame))
            if fsize == 0 or fsize > 64 * 1024 * 1024:
                raise RuntimeError(f"unexpected zstd frame size {fsize}")
            buf = ctypes.create_string_buffer(fsize + 64)
            n = lib.ZSTD_decompress(buf, len(buf), frame, len(frame))
            raw_json = buf.raw[:n].decode("utf-8")
        else:
            raw_json = blob.decode("utf-8")
        saved_hist = json.loads(raw_json)
        roles = [m.get("role") for m in saved_hist] if isinstance(saved_hist, list) else []
        if not isinstance(saved_hist, list) or len(saved_hist) < 2 or "assistant" not in roles:
            raise RuntimeError(
                f"session_state.history was not persisted with assistant turns: count={len(saved_hist) if isinstance(saved_hist, list) else 'n/a'} roles={roles}"
            )
        print(f"PASS: persisted session_state.history has {len(saved_hist)} messages (roles={sorted(set(roles))})")
    except Exception as error:
        print(f"rpc headless test failed: {error}", file=sys.stderr)
        try:
            server.kill()
        except Exception:
            pass
        if server_out:
            print("--- server output ---\n" + "".join(server_out)[-1000:],
                  file=sys.stderr)
        return 1
    finally:
        for who in (client, relay):
            if who is None:
                continue
            if isinstance(who, RawClient):
                who.close()
            else:
                who.stop()
        model.shutdown()
        model.server_close()
        state.cleanup()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
