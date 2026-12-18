#!/usr/bin/env python3
"""End-to-end JSONL RPC mode test for Jing."""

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
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        self.rfile.read(length)
        with self.lock:
            type(self).requests.append({})
            count = len(type(self).requests)
        if count == 1:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "rpc-shell",
                        "type": "function",
                        "function": {
                            "name": "shell",
                            "arguments": json.dumps(
                                {"command": "printf rpc-shell"}
                            ),
                        },
                    }
                ],
            }
        else:
            message = {"role": "assistant", "content": "RPC OK"}
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_rpc.py <jing>", file=sys.stderr)
        return 2
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-rpc-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    environment = os.environ.copy()
    environment.update(
        {
            "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_ENDPOINT": f"http://127.0.0.1:{model.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
        }
    )
    process = subprocess.Popen(
        [sys.argv[1], "--mode", "rpc"],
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
        for line in process.stdout:
            try:
                incoming.put(json.loads(line))
            except Exception:
                incoming.put({"raw": line})

    threading.Thread(target=reader, daemon=True).start()

    def send(value: dict) -> None:
        process.stdin.write(json.dumps(value, ensure_ascii=False) + "\n")
        process.stdin.flush()

    def wait_for(predicate, timeout: float = 15.0) -> dict:
        deadline = time.time() + timeout
        while time.time() < deadline:
            try:
                value = incoming.get(timeout=max(0.05, deadline - time.time()))
            except queue.Empty:
                break
            if predicate(value):
                return value
        raise RuntimeError("timeout waiting for RPC output")

    def response_for(command_id: int) -> dict:
        return wait_for(
            lambda value: value.get("type") == "response"
            and value.get("id") == command_id
        )

    try:
        send({"id": 1, "type": "get_state"})
        first = response_for(1)
        if not first.get("ok"):
            raise RuntimeError(f"get_state failed: {first!r}")
        session_id = first["data"]["session_id"]

        send({"id": 2, "type": "prompt", "text": "测试 RPC"})
        accepted = response_for(2)
        if not accepted.get("ok") or not accepted["data"].get("accepted"):
            raise RuntimeError(f"prompt not accepted: {accepted!r}")
        approval = wait_for(lambda value: value.get("type") == "approval_request")
        if "printf rpc-shell" not in approval.get("command", ""):
            raise RuntimeError(f"unexpected approval command: {approval!r}")
        send({"id": 3, "type": "approval", "allow": True})
        approval_response = response_for(3)
        if not approval_response.get("ok"):
            raise RuntimeError(f"approval failed: {approval_response!r}")
        finished = wait_for(
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        if finished.get("title") != "景":
            raise RuntimeError(f"unexpected turn_finished: {finished!r}")

        send({"id": 4, "type": "session.fork"})
        forked = response_for(4)
        if not forked.get("ok") or forked["data"]["id"] == session_id:
            raise RuntimeError(f"session.fork failed: {forked!r}")
        branch_id = forked["data"]["id"]

        send({"id": 5, "type": "session.list"})
        listing = response_for(5)
        branch = next(
            (item for item in listing["data"]["sessions"] if item["id"] == branch_id),
            None,
        )
        if branch is None or branch.get("parent_id") != session_id:
            raise RuntimeError(f"fork metadata missing: {listing!r}")

        send({"id": 6, "type": "session.export"})
        exported = response_for(6)
        if not exported.get("ok"):
            raise RuntimeError(f"session.export failed: {exported!r}")
        for path in exported["data"].values():
            if not os.path.exists(path):
                raise RuntimeError(f"export file missing: {path}")
        with open(exported["data"]["jsonl"], encoding="utf-8") as handle:
            if "RPC OK" not in handle.read():
                raise RuntimeError("exported JSONL does not contain assistant answer")

        send({"id": 7, "type": "shutdown"})
        shutdown = response_for(7)
        if not shutdown.get("ok"):
            raise RuntimeError(f"shutdown failed: {shutdown!r}")
        process.wait(timeout=15)
    except Exception as error:
        process.kill()
        print(f"RPC test failed: {error}", file=sys.stderr)
        stderr = process.stderr.read() if process.stderr else ""
        if stderr:
            print(stderr, file=sys.stderr)
        return 1
    finally:
        model.shutdown()
        model.server_close()
        state.cleanup()
    if process.returncode != 0:
        print(f"Jing RPC exited with {process.returncode}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
