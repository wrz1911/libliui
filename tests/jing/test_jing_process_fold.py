#!/usr/bin/env python3
"""Verify large process (thinking) entries are shown folded in the
conversation view while the full text stays in the session/world nodes."""

from __future__ import annotations

import importlib.util
import json
import os
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

PROCESS_LINES = 400


def load_agency_helpers():
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
    import testkit
    return testkit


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

        for index in range(PROCESS_LINES):
            emit(
                {
                    "choices": [
                        {
                            "delta": {
                                "reasoning_content": (
                                    f"第{index:03d}行推理：这里是一段比较长的思考内容，"
                                    "用于验证折叠显示。\n"
                                )
                            }
                        }
                    ]
                }
            )
        emit({"choices": [{"delta": {"content": "折叠完成。"}}]})
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_process_fold.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-fold-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    socket_path = os.path.join(state.name, "fold.sock")
    environment = os.environ.copy()
    environment.update(
        {
            "JING_ENDPOINT": f"http://127.0.0.1:{server.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    process = subprocess.Popen(
        [
            sys.argv[1],
            "--agency",
            socket_path,
            "--wish",
            "折叠测试",
            "--quit-after-ms",
            "30000",
        ],
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    agent = None
    try:
        sock = helpers.connect_with_retry(socket_path, time.monotonic() + 8)
        agent = helpers.Agent(sock)
        agent.call(
            "session.hello",
            {"protocol": "libliui-agency/0.2", "profile": "agent"},
        )
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                str(node.get("id", "")).startswith("jing.message.")
                and "折叠完成。" in str(node.get("value", ""))
                for node in value
            ),
            time.monotonic() + 15,
            "assistant completion",
        )
        time.sleep(0.3)
        nodes = agent.snapshot()
        chat = next(node for node in nodes if node.get("id") == "jing.chat")
        maximum = chat["numeric"]["max"]
        # 400 lines unfolded would be roughly 400 * ~20px = 8000px of
        # content. Process entries now collapse to one summary line by
        # default, so the whole conversation fits the viewport.
        if maximum > 4000.0:
            print(
                f"process text is not folded: chat max={maximum}",
                file=sys.stderr,
            )
            return 1
        if maximum > 400.0:
            print(
                f"process entry did not collapse to a summary: max={maximum}",
                file=sys.stderr,
            )
            return 1
        message_nodes = [
            node
            for node in nodes
            if str(node.get("id", "")).startswith("jing.message.")
        ]
        process_nodes = [
            node for node in message_nodes
            if node.get("name") == "思考过程"
        ]
        if not process_nodes:
            print("no 思考过程 message node in the world",
                  file=sys.stderr)
            return 1
        text = str(process_nodes[-1].get("value", ""))
        if "第000行推理" not in text or f"第{PROCESS_LINES - 1:03d}行推理" not in text:
            print("world process node lost the full text", file=sys.stderr)
            return 1
    finally:
        if agent is not None:
            agent.close()
        process.terminate()
        try:
            process.wait(timeout=6)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=4)
        server.shutdown()
        server.server_close()
        state.cleanup()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
