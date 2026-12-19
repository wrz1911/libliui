#!/usr/bin/env python3
"""Start Jing with a local OpenAI-compatible endpoint and one wish."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class Handler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        with self.lock:
            type(self).requests.append(request)
        body = json.dumps(
            {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "我听见了你的愿望。",
                        }
                    }
                ]
            }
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
        print("usage: test_jing_smoke.py <jing>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-smoke-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    thread = threading.Thread(target=server.serve_forever, daemon=True)
    thread.start()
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
    try:
        completed = subprocess.run(
            [
                sys.argv[1],
                "--wish",
                "你好，景",
                "--quit-after-ms",
                "2500",
            ],
            env=environment,
            timeout=20,
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
    finally:
        server.shutdown()
        server.server_close()
        state.cleanup()
    if completed.returncode != 0:
        print(completed.stderr, file=sys.stderr)
        print(f"Jing exited with {completed.returncode}", file=sys.stderr)
        return 1
    with Handler.lock:
        requests = list(Handler.requests)
    if not requests:
        print("Jing did not send a model request", file=sys.stderr)
        return 1
    request = requests[0]
    if not request.get("tools") or request.get("model") != "fake-model":
        print("Jing request has no tool schema or wrong model", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
