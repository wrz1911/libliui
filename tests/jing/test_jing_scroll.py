#!/usr/bin/env python3
"""Verify Jing chat scroll keeps a stream preview and opens at the bottom."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        _ = self.rfile.read(length)
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        for i in range(120):
            emit(
                {
                    "choices": [
                        {
                            "delta": {
                                "content": f"第{i:03d}段回答，"
                                + "长内容" * 12
                                + "\n"
                            }
                        }
                    ]
                }
            )
            time.sleep(0.025)

        for token in ("回答", "完成"):
            emit({"choices": [{"delta": {"content": token}}]})
            time.sleep(0.1)
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


class Agent:
    def __init__(self, sock: socket.socket) -> None:
        self.sock = sock
        self.stream = sock.makefile("r", encoding="utf-8", newline="\n")
        self.next_id = 1

    def call(self, method: str, params: dict | None = None) -> dict:
        req = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        self.next_id += 1
        if params is not None:
            req["params"] = params
        self.sock.sendall((json.dumps(req) + "\n").encode("utf-8"))
        line = self.stream.readline()
        if not line:
            raise RuntimeError("Agency closed")
        response = json.loads(line)
        if "error" in response:
            raise RuntimeError(f"{method} failed: {response}")
        return response

    def snapshot(self) -> list[dict]:
        return self.call("observe.snapshot")["result"]["nodes"]

    def close(self) -> None:
        self.stream.close()
        self.sock.close()


def connect_with_retry(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(2)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.03)
    raise TimeoutError(path)


def wait_for(producer, predicate, deadline: float, label: str):
    last = None
    while time.monotonic() < deadline:
        last = producer()
        if predicate(last):
            return last
        time.sleep(0.05)
    raise TimeoutError(f"{label}: last={last!r}")


def chat_node(nodes: list[dict]) -> dict | None:
    return next((node for node in nodes if node.get("id") == "jing.chat"), None)


def stop_process(proc: subprocess.Popen) -> None:
    proc.terminate()
    try:
        proc.wait(timeout=4)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=4)


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_scroll.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-scroll-")
    env = os.environ.copy()
    env.update(
        {
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{server.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    try:
        sock_path = os.path.join(state.name, "scroll.sock")
        proc = subprocess.Popen(
            [
                sys.argv[1],
                "--agency",
                sock_path,
                "--wish",
                "测试滚动预览",
                "--quit-after-ms",
                "30000",
            ],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            sock = connect_with_retry(sock_path, time.monotonic() + 8)
            agent = Agent(sock)
            hello = agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.2", "profile": "agent"},
            )
            if hello["result"]["app"]["name"] != "景":
                print(f"unexpected app: {hello}", file=sys.stderr)
                return 1
            nodes = wait_for(
                agent.snapshot,
                lambda value: (chat_node(value) or {})
                .get("numeric", {})
                .get("max", 0)
                > 500,
                time.monotonic() + 8,
                "streaming scrollable chat",
            )
            bounds = chat_node(nodes)["bounds"]
            x = bounds[0] + bounds[2] - 6.0
            y = bounds[1] + bounds[3] * 0.35
            for phase, extra in (
                ("move", {}),
                ("press", {"button": "left"}),
                ("release", {"button": "left"}),
            ):
                agent.call(
                    "input.inject",
                    {
                        "event": {
                            "type": "pointer",
                            "phase": phase,
                            "x": x,
                            "y": y,
                            **extra,
                        }
                    },
                )

            def previewed(value: list[dict]) -> bool:
                num = (chat_node(value) or {}).get("numeric", {})
                return 20.0 < num.get("value", 0) < num.get("max", 0) - 1.0

            nodes = wait_for(
                agent.snapshot,
                previewed,
                time.monotonic() + 5,
                "scrollbar track preview",
            )
            preview = chat_node(nodes)["numeric"]["value"]
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith("jing.message.")
                    and "回答完成" in str(node.get("value", ""))
                    for node in value
                ),
                time.monotonic() + 10,
                "assistant completion",
            )
            after = chat_node(nodes)["numeric"]
            if (
                after["max"] <= 0
                or after["value"] <= 0
                or abs(after["value"] - preview) > 80.0
            ):
                print(
                    "preview scroll jumped after stream reset: "
                    f"preview={preview} after={after}",
                    file=sys.stderr,
                )
                return 1
            sock.close()
        finally:
            stop_process(proc)

        sock_path2 = os.path.join(state.name, "scroll2.sock")
        proc2 = subprocess.Popen(
            [sys.argv[1], "--agency", sock_path2, "--quit-after-ms", "5000"],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            sock2 = connect_with_retry(sock_path2, time.monotonic() + 8)
            agent2 = Agent(sock2)
            agent2.call(
                "session.hello",
                {"protocol": "libliui-agency/0.2", "profile": "agent"},
            )
            wait_for(
                agent2.snapshot,
                lambda value: (chat_node(value) or {})
                .get("numeric", {})
                .get("max", 0)
                > 0,
                time.monotonic() + 8,
                "reopened scrollable chat",
            )
            time.sleep(0.4)
            numeric = chat_node(agent2.snapshot())["numeric"]
            if numeric["value"] < numeric["max"] - 2.0:
                print(
                    "reopened window is not at bottom: "
                    f"value={numeric['value']} max={numeric['max']}",
                    file=sys.stderr,
                )
                return 1
            sock2.close()
        finally:
            stop_process(proc2)
        return 0
    finally:
        server.shutdown()
        server.server_close()
        state.cleanup()


if __name__ == "__main__":
    raise SystemExit(main())
