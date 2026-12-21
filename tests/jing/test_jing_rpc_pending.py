#!/usr/bin/env python3
"""A client joining mid-turn receives the pending approval modal.

Server `libliui_jing --mode rpc --serve` (client A on stdio) starts a turn
whose shell tool is waiting for approval. A second client B connects through
the rpc-server.sock relay: the server replays `approval_request` to B,
`get_state` reports `approval_pending`/`approval_command`/`question_pending`,
and B (not the lock owner) may answer the pending approval; the turn then
finishes for both clients.
"""

from __future__ import annotations

import json
import os
import queue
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
        messages = request.get("messages", [])
        last = {}
        for item in reversed(messages):
            if item.get("role") != "system":
                last = item
                break
        with self.lock:
            type(self).requests += 1
        if last.get("role") == "tool":
            message = {"role": "assistant", "content": "pending replay done"}
        else:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "pending-shell",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps(
                                {"command": "printf pending-replay-ok"}
                            ),
                        },
                    }
                ],
            }
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


class Client:
    def __init__(self, argv: list[str], environment: dict[str, str]) -> None:
        self.process = subprocess.Popen(
            argv,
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
            json.dumps(value, ensure_ascii=False) + "\n"
        )
        self.process.stdin.flush()
        return command_id

    def wait_for(self, predicate, timeout: float = 20.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = self.incoming.get(
                    timeout=max(0.05, deadline - time.time())
                )
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError(
            f"timeout waiting ({self.process.args[:3]})"
        )

    def response_for(self, command_id: int, timeout: float = 20.0) -> dict:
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
        print("usage: test_jing_rpc_pending.py <jing>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    state = tempfile.TemporaryDirectory(prefix="libliui-rpc-pending-")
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
    client_a = None
    client_b = None
    try:
        client_a = Client([binary, "--mode", "rpc", "--serve"], environment)
        state_a = client_a.response_for(
            client_a.send({"type": "get_state"})
        )
        if not state_a.get("ok"):
            raise RuntimeError(f"A get_state failed: {state_a!r}")
        accepted = client_a.response_for(
            client_a.send({"type": "prompt", "text": "pending-replay"})
        )
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"A prompt not accepted: {accepted!r}")
        approval_a = client_a.wait_for(
            lambda value: value.get("type") == "approval_request"
        )
        if "printf pending-replay-ok" not in approval_a.get("command", ""):
            raise RuntimeError(f"A approval wrong: {approval_a!r}")

        client_b = Client([binary, "--mode", "rpc", "--serve"], environment)
        # B joins mid-turn: the server replays the pending modal on connect
        # (it arrives before B's get_state response, so read it first).
        approval_b = client_b.wait_for(
            lambda value: value.get("type") == "approval_request",
            timeout=25.0,
        )
        if "printf pending-replay-ok" not in approval_b.get("command", ""):
            raise RuntimeError(f"B replayed approval wrong: {approval_b!r}")
        pending_state = client_b.response_for(
            client_b.send({"type": "get_state"})
        )
        if pending_state.get("data", {}).get("client") != "B":
            raise RuntimeError(f"B get_state wrong: {pending_state!r}")
        data = pending_state.get("data", {})
        if (
            not data.get("approval_pending")
            or "printf pending-replay-ok"
            not in str(data.get("approval_command", ""))
            or data.get("question_pending") is not False
        ):
            raise RuntimeError(
                f"B get_state pending fields wrong: {pending_state!r}"
            )
        resolved = client_b.response_for(
            client_b.send({"type": "approval", "allow": True})
        )
        if not resolved.get("ok") or not resolved["data"].get("resolved"):
            raise RuntimeError(
                f"B non-owner approval should resolve the pending request: "
                f"{resolved!r}"
            )
        for who in (client_a, client_b):
            who.wait_for(
                lambda value: value.get("type") == "event"
                and value.get("event") == "turn_finished",
                timeout=25.0,
            )
        final_state = client_a.response_for(
            client_a.send({"type": "get_state"})
        )
        if final_state["data"].get("approval_pending") is not False:
            raise RuntimeError(
                f"approval_pending should clear: {final_state!r}"
            )
        print("rpc pending replay test passed")
        return 0
    except Exception as error:
        print(f"rpc pending replay test failed: {error}", file=sys.stderr)
        for name, who in (("A", client_a), ("B", client_b)):
            if who is None:
                continue
            try:
                who.process.terminate()
                stderr = (
                    who.process.stderr.read()
                    if who.process.stderr
                    else ""
                )
            except Exception:
                stderr = ""
            if stderr:
                print(f"--- client {name} stderr ---\n{stderr}",
                      file=sys.stderr)
        return 1
    finally:
        for who in (client_a, client_b):
            if who is not None:
                who.stop()
        model.shutdown()
        model.server_close()
        state.cleanup()


if __name__ == "__main__":
    raise SystemExit(main())
