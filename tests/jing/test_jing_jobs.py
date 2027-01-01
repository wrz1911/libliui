#!/usr/bin/env python3
"""Verify Jing's shell jobs view: the agency World exposes jing.jobs with
open/stop/close actions reflecting a background shell job."""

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


def load_agency_helpers():
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
    import testkit
    return testkit


class Handler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        request = json.loads(self.rfile.read(length).decode("utf-8"))
        with self.lock:
            type(self).requests.append(request)
            index = len(type(self).requests)
        if index == 1:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "",
                            "tool_calls": [
                                {
                                    "id": "call-sleep",
                                    "type": "function",
                                    "function": {
                                        "name": "shell",
                                        "arguments": json.dumps(
                                            {
                                                "command": "sleep 30",
                                                "observe_ms": 150,
                                            }
                                        ),
                                    },
                                }
                            ],
                        }
                    }
                ]
            }
        else:
            response = {
                "choices": [
                    {
                        "message": {
                            "role": "assistant",
                            "content": "后台作业已启动。",
                        }
                    }
                ]
            }
        body = json.dumps(response).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_jobs.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-jobs-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    socket_path = os.path.join(state.name, "jing.sock")
    environment = os.environ.copy()
    environment.update(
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
    process = subprocess.Popen(
        [sys.argv[1], "--agency", socket_path],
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
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(node.get("id") == "jing.window" for node in value),
            time.monotonic() + 8,
            "window",
        )
        # Switch to full access so `sleep 30` runs without an approval
        # prompt (the task would otherwise wait for the user).
        agent.call(
            "act",
            {"node": "jing.permission", "action": "invoke"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.permission.full_access"
                for node in value
            ),
            time.monotonic() + 8,
            "permission menu",
        )
        agent.call(
            "act",
            {"node": "jing.permission.full_access", "action": "invoke"},
        )
        helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.permission"
                and node.get("value") == "完全权限"
                for node in value
            ),
            time.monotonic() + 8,
            "full access permission",
        )

        response = agent.call(
            "command",
            {"name": "wish.submit", "args": {"text": "启动后台作业"}},
        )
        if not response.get("result", {}).get("result", {}).get("submitted"):
            print(f"wish.submit failed: {response}", file=sys.stderr)
            return 1

        # Wait for the turn to finish (the shell tool returned status:
        # running and the model answered) so the job is a background job
        # before interacting with the panel.
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.jobs"
                and "shell-1" in str(node.get("description", ""))
                and node.get("value") == "1/1"
                for node in value
            )
            and any(
                node.get("id") == "jing.status"
                and node.get("value") == "待命"
                for node in value
            ),
            time.monotonic() + 12,
            "jing.jobs shows the running job after the turn",
        )
        jobs_node = next(n for n in nodes if n.get("id") == "jing.jobs")
        if "运行中" not in jobs_node.get("description", ""):
            print(f"jobs description: {jobs_node!r}", file=sys.stderr)
            return 1

        agent.call("act", {"node": "jing.jobs", "action": "invoke"})
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(node.get("id") == "jing.jobs.panel" for node in value),
            time.monotonic() + 8,
            "jobs panel opened",
        )
        ids = {str(node.get("id", "")) for node in nodes}
        missing = {"jing.jobs.panel", "jing.jobs.row.0", "jing.jobs.stop.0",
                   "jing.jobs.close"} - ids
        if missing:
            print(f"jobs panel nodes missing: {sorted(missing)}", file=sys.stderr)
            return 1
        stop_node = next(n for n in nodes if n.get("id") == "jing.jobs.stop.0")
        stop_bounds = stop_node["bounds"]
        if stop_bounds[2] <= 0 or stop_bounds[3] <= 0:
            print(f"stop button has empty bounds: {stop_node!r}",
                  file=sys.stderr)
            return 1

        agent.call("act", {"node": "jing.jobs.stop.0", "action": "invoke"})
        nodes = helpers.wait_for(
            agent.snapshot,
            lambda value: any(
                node.get("id") == "jing.jobs"
                and node.get("value") == "0/1"
                for node in value
            ) and not any(
                node.get("id") == "jing.jobs.stop.0" for node in value
            ),
            time.monotonic() + 12,
            "job stopped from the panel",
        )
        row = next(n for n in nodes if n.get("id") == "jing.jobs.row.0")
        if "已结束" not in str(row.get("value", "")):
            print(f"row did not settle as finished: {row!r}", file=sys.stderr)
            return 1

        agent.call("act", {"node": "jing.jobs.close", "action": "invoke"})
        helpers.wait_for(
            agent.snapshot,
            lambda value: not any(
                node.get("id") == "jing.jobs.panel" for node in value
            ),
            time.monotonic() + 8,
            "jobs panel closed",
        )
    finally:
        if agent is not None:
            agent.close()
        process.terminate()
        try:
            process.wait(timeout=5)
        except subprocess.TimeoutExpired:
            process.kill()
        server.shutdown()
        server.server_close()
        state.cleanup()
    if len(Handler.requests) < 2:
        print(f"unexpected model request count: {len(Handler.requests)}",
              file=sys.stderr)
        return 1
    first_tools = [
        tool.get("function", {}).get("name", "")
        for tool in Handler.requests[0].get("tools", [])
    ]
    if "shell_jobs" not in first_tools:
        print("shell_jobs not offered to the model", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
