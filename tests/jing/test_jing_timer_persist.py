#!/usr/bin/env python3
"""Jing RPC timer persistence across a process restart."""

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


class TimerHandler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        request = json.loads(raw.decode("utf-8"))
        last_user = ""
        for item in reversed(request.get("messages", [])):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break
        last = {}
        for item in reversed(request.get("messages", [])):
            if item.get("role") != "system":
                last = item
                break
        if "timer-persist-test" in last_user:
            if last.get("role") == "tool":
                message = {"role": "assistant", "content": "已安排持久化定时器"}
            else:
                message = {
                    "role": "assistant",
                    "content": "",
                    "tool_calls": [
                        {
                            "id": "persist-timer",
                            "type": "function",
                            "function": {
                                "name": "schedule_timer",
                                "arguments": json.dumps(
                                    {"delay_ms": 5000,
                                     "prompt": "persist fired"},
                                    ensure_ascii=False,
                                ),
                            },
                        }
                    ],
                }
        elif "persist fired" in last_user:
            message = {"role": "assistant", "content": "持久化定时器已触发"}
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


def start_process(exe: str, env: dict[str, str]):
    process = subprocess.Popen(
        [exe, "--mode", "rpc"],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        bufsize=1,
        env=env,
    )
    incoming: queue.Queue[dict] = queue.Queue()

    def reader() -> None:
        assert process.stdout is not None
        for line in process.stdout:
            try:
                incoming.put(json.loads(line))
            except Exception:
                incoming.put({"raw": line})

    threading.Thread(target=reader, daemon=True).start()
    return process, incoming


def send(process: subprocess.Popen, value: dict) -> None:
    assert process.stdin is not None
    process.stdin.write(json.dumps(value, ensure_ascii=False) + "\n")
    process.stdin.flush()


def wait_for(incoming: queue.Queue[dict], predicate, timeout: float = 15.0) -> dict:
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            value = incoming.get(timeout=max(0.05, deadline - time.time()))
        except queue.Empty:
            break
        if predicate(value):
            return value
    raise RuntimeError("timeout waiting for RPC event")


def stop(process: subprocess.Popen, incoming: queue.Queue[dict]) -> None:
    send(process, {"id": 99, "type": "shutdown"})
    wait_for(
        incoming,
        lambda value: value.get("type") == "response"
        and value.get("id") == 99
    )
    process.wait(timeout=15)
    if process.returncode != 0:
        raise RuntimeError(f"Jing RPC exited with {process.returncode}")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_timer_persist.py <jing>", file=sys.stderr)
        return 2
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-timer-")
    model = ThreadingHTTPServer(("127.0.0.1", 0), TimerHandler)
    threading.Thread(target=model.serve_forever, daemon=True).start()
    environment = os.environ.copy()
    environment.update(
        {
            "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_ENDPOINT": f"http://127.0.0.1:{model.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    first = None
    second = None
    try:
        first, incoming = start_process(sys.argv[1], environment)
        send(first, {"id": 1, "type": "prompt",
                     "text": "timer-persist-test"})
        wait_for(
            incoming,
            lambda value: value.get("type") == "response"
            and value.get("id") == 1 and value.get("ok")
        )
        wait_for(
            incoming,
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and value.get("text") == "已安排持久化定时器"
        )
        wait_for(
            incoming,
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished"
        )
        stop(first, incoming)
        first = None

        # Same state directory, new process: only the persisted timer can
        # trigger the next turn.
        second, incoming = start_process(sys.argv[1], environment)
        fired = wait_for(
            incoming,
            lambda value: value.get("type") == "event"
            and value.get("event") == "timer_fired"
            and "persist fired" in value.get("text", ""),
            timeout=10.0,
        )
        if not fired:
            raise RuntimeError("persisted timer did not fire")
        wait_for(
            incoming,
            lambda value: value.get("type") == "event"
            and value.get("event") == "assistant_message"
            and value.get("text") == "持久化定时器已触发",
            timeout=10.0,
        )
        wait_for(
            incoming,
            lambda value: value.get("type") == "event"
            and value.get("event") == "turn_finished",
            timeout=10.0,
        )
        stop(second, incoming)
        second = None
    finally:
        for process in (first, second):
            if process is not None:
                process.kill()
        model.shutdown()
        model.server_close()
        state.cleanup()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
