#!/usr/bin/env python3
"""A client that stops reading must not block the RPC server (P0-1).

The server is `libliui_jing --mode rpc --serve` (client A on stdin/stdout).
A raw Unix-socket client connects to <state>/rpc-server.sock and never
reads anything. A asks the model for a 4 MiB answer: the server broadcasts
that line to every client, so the non-reading client's socket buffer fills
up. Before the per-client bounded write queue, the broadcast blocked the
whole server (and A's own get_state never came back).

Checks:
  - A still receives the 4 MiB `assistant_message` event itself;
  - A's `get_state` answers within 3 seconds while the slow client is
    stuck;
  - another prompt still completes while the slow client is stuck;
  - closing the slow client and sending `shutdown` from A lets the server
    exit cleanly.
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

BIG = "x" * 4_000_000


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
        if "big" in last_user:
            message = {"role": "assistant", "content": BIG}
        else:
            message = {"role": "assistant", "content": "ok"}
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


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_slow_client.py <jing>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    state = tempfile.TemporaryDirectory(prefix="libliui-slow-client-")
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
    process = subprocess.Popen(
        [binary, "--mode", "rpc", "--serve"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        bufsize=1,
        env=environment,
    )
    assert process.stdin is not None and process.stdout is not None
    incoming: queue.Queue[dict] = queue.Queue()

    def reader() -> None:
        assert process.stdout is not None
        for line in process.stdout:
            try:
                incoming.put(json.loads(line))
            except Exception:
                incoming.put({"raw": line})

    threading.Thread(target=reader, daemon=True).start()
    next_id = 1

    def send(value: dict) -> int:
        nonlocal next_id
        command_id = next_id
        next_id += 1
        value = dict(value)
        value["id"] = command_id
        assert process.stdin is not None
        process.stdin.write(
            json.dumps(value, ensure_ascii=False) + "\n")
        process.stdin.flush()
        return command_id

    def wait_for(predicate, timeout: float = 20.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = incoming.get(
                    timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError("timeout waiting for RPC output")

    def response_for(command_id: int, timeout: float = 20.0) -> dict:
        return wait_for(
            lambda value: value.get("type") == "response"
            and value.get("id") == command_id,
            timeout,
        )

    slow = None
    try:
        first = response_for(send({"type": "get_state"}))
        if not first.get("ok"):
            raise RuntimeError(f"get_state failed: {first!r}")

        # A raw client that connects and never reads a byte.
        slow = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        slow.connect(os.path.join(state.name, "rpc-server.sock"))
        time.sleep(0.3)

        accepted = response_for(send({"type": "prompt", "text": "big"}))
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"prompt not accepted: {accepted!r}")

        # A must still receive the whole 4 MiB assistant message itself.
        message = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and len(str(value.get("text", ""))) == len(BIG),
            timeout=30.0,
        )
        if not message:
            raise RuntimeError("4 MiB assistant message missing")

        # The server must answer A while the slow client is stuck.
        started = time.time()
        state_reply = response_for(send({"type": "get_state"}), timeout=5.0)
        elapsed = time.time() - started
        if not state_reply.get("ok") or elapsed > 3.0:
            raise RuntimeError(
                f"server blocked by slow client: ok={state_reply} "
                f"waited={elapsed:.1f}s")
        print(f"get_state while slow client stuck: {elapsed:.2f}s",
              flush=True)

        # Another prompt also completes while the slow client is stuck.
        turn = response_for(send({"type": "prompt", "text": "after"}))
        if not turn.get("ok"):
            raise RuntimeError(f"second prompt failed: {turn!r}")
        wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished",
            timeout=20.0,
        )

        slow.close()
        slow = None
        time.sleep(0.3)
        response_for(send({"type": "shutdown"}))
        process.wait(timeout=15)
    except Exception as error:
        print(f"slow client test failed: {error}", file=sys.stderr)
        try:
            process.kill()
        except Exception:
            pass
        try:
            stderr = process.stderr.read() if process.stderr else ""
        except Exception:
            stderr = ""
        if stderr:
            print(stderr[-1000:], file=sys.stderr)
        return 1
    finally:
        if slow is not None:
            try:
                slow.close()
            except Exception:
                pass
        model.shutdown()
        model.server_close()
        state.cleanup()
    if process.returncode != 0:
        print(f"server exited with {process.returncode}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
