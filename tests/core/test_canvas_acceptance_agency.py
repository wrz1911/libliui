#!/usr/bin/env python3
"""External Agent control acceptance for the public Canvas contract scene."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def skip(reason: str) -> int:
    print(f"SKIP: {reason}")
    return 0


class Agent:
    def __init__(self, sock: socket.socket) -> None:
        self.sock = sock
        self.stream = sock.makefile("r", encoding="utf-8", newline="\n")
        self.next_id = 1

    def call(self, method: str, params: dict | None = None) -> dict:
        request = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        self.next_id += 1
        if params is not None:
            request["params"] = params
        self.sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
        line = self.stream.readline()
        if not line:
            raise RuntimeError("Agency connection closed")
        response = json.loads(line)
        if "error" in response:
            raise RuntimeError(f"{method} failed: {response}")
        return response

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
    raise TimeoutError(f"no Unix socket listener at {path}")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_canvas_acceptance_agency.py <acceptance>",
              file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        return skip("no Wayland session")
    with tempfile.TemporaryDirectory(prefix="libliui-canvas-agency-") as directory:
        socket_path = os.path.join(directory, "acceptance.sock")
        output = os.path.join(directory, "acceptance.ppm")
        process = subprocess.Popen(
            [
                sys.argv[1],
                "--require-wayland",
                "--agency",
                socket_path,
                "--output",
                output,
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        agent = None
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 8)
            agent = Agent(sock)
            hello = agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.1", "profile": "agent"},
            )
            if hello["result"]["app"]["name"] != "libliui canvas acceptance":
                print(f"unexpected app: {hello}", file=sys.stderr)
                return 1
            if hello["result"]["capabilities"] != ["observe", "act", "input"]:
                print(f"unexpected grant: {hello}", file=sys.stderr)
                return 1
            nodes = []
            canvas_object = None
            deadline = time.monotonic() + 8.0
            while time.monotonic() < deadline:
                nodes = agent.call("observe.snapshot")["result"]["nodes"]
                canvas_object = next(
                    (value for value in nodes
                     if value.get("id") == "acceptance:object:blur"),
                    None,
                )
                if any(value.get("id") == "acceptance:canvas"
                       for value in nodes) and canvas_object is not None:
                    break
                time.sleep(0.05)
            node = next(
                (value for value in nodes
                 if value.get("id") == "acceptance.paint_blur"),
                None,
            )
            if node is None or node.get("role") != "slider":
                print(f"acceptance paint blur node missing: {nodes}",
                      file=sys.stderr)
                return 1
            if node.get("actions") != ["set_value"]:
                print(f"acceptance node actions missing: {node}", file=sys.stderr)
                return 1
            if canvas_object is None:
                print(f"acceptance Canvas object node missing: {nodes}",
                      file=sys.stderr)
                return 1
            if (canvas_object.get("name") != "Blur sample" or
                    canvas_object.get("bounds") != [720.0, 70.0, 100.0, 30.0] or
                    canvas_object.get("actions") != ["set_value"] or
                    canvas_object.get("numeric", {}).get("max") != 16.0):
                print(f"acceptance Canvas object projection wrong: "
                      f"{canvas_object}", file=sys.stderr)
                return 1
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "pointer",
                        "phase": "press",
                        "x": 770.0,
                        "y": 85.0,
                        "button": "left",
                    }
                },
            )
            deadline = time.monotonic() + 5.0
            input_value = None
            while time.monotonic() < deadline:
                nodes = agent.call("observe.snapshot")["result"]["nodes"]
                node = next(
                    (value for value in nodes
                     if value.get("id") == "acceptance.paint_blur"),
                    None,
                )
                input_value = (
                    node.get("numeric", {}).get("value")
                    if node is not None else None
                )
                if input_value is not None and abs(input_value - 8.0) < 0.01:
                    break
                time.sleep(0.05)
            if input_value is None or abs(input_value - 8.0) >= 0.01:
                print(f"Canvas input.inject did not update blur: "
                      f"{input_value}", file=sys.stderr)
                return 1
            agent.call(
                "act",
                {
                    "node": "acceptance:object:blur",
                    "action": "set_value",
                    "args": {"value": 12},
                },
            )
            agent.close()
            agent = None
            try:
                exit_code = process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                print("canvas acceptance did not exit after capture",
                      file=sys.stderr)
                return 1
            if exit_code != 0:
                print(f"canvas acceptance exited with {exit_code}",
                      file=sys.stderr)
                return 1
            data = Path(output).read_bytes()
            if len(data) < 32 or not data.startswith(b"P6\n1350 780\n"):
                print("canvas acceptance output was not a 1350x780 PPM",
                      file=sys.stderr)
                return 1
            stdout = process.stdout.read() if process.stdout else ""
            if "Canvas public-contract acceptance passed" not in stdout:
                print("canvas acceptance did not report success",
                      file=sys.stderr)
                return 1
            if os.path.exists(socket_path):
                print("acceptance socket was not removed on exit",
                      file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
        print("Canvas acceptance external Agent control test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
