#!/usr/bin/env python3
"""Exercise hello-level grant authorization through the public server API."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import time


def connect(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(5)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.03)
    raise TimeoutError(f"no Unix socket listener at {path}")


def hello(sock: socket.socket) -> dict:
    request = {
        "jsonrpc": "2.0",
        "id": 1,
        "method": "session.hello",
        "params": {
            "protocol": "libliui-agency/0.1",
            "profile": "agent",
            "capabilities": [
                "observe",
                "act",
                "input",
                "command",
                "time",
                "render",
            ],
        },
    }
    sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
    line = sock.makefile("r", encoding="utf-8", newline="\n").readline()
    if not line:
        raise RuntimeError("authorization hello closed the connection")
    return json.loads(line)


def run_mode(fixture: str, mode: str, driver: str) -> int:
    with tempfile.TemporaryDirectory(prefix=f"libliui-auth-hello-{mode}-") as directory:
        path = os.path.join(directory, "agency.sock")
        env = os.environ.copy()
        env["LIBLIUI_HELLO_AUTHORIZE"] = mode
        process = subprocess.Popen(
            [fixture, path] + (["poll"] if driver == "poll" else []),
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
            env=env,
        )
        sock = None
        try:
            sock = connect(path, time.monotonic() + 5)
            response = hello(sock)
            if mode == "deny":
                if response.get("error", {}).get("code") != -32001:
                    print(f"deny did not produce -32001: {response}", file=sys.stderr)
                    return 1
                if "authorization denied" not in response["error"].get("message", ""):
                    print(f"deny message missing: {response}", file=sys.stderr)
                    return 1
            else:
                if "result" not in response:
                    print(f"{mode} did not authorize hello: {response}", file=sys.stderr)
                    return 1
                capabilities = response["result"].get("capabilities", [])
                expected = (
                    ["observe"]
                    if mode == "partial"
                    else ["observe", "act", "input", "command", "time", "render"]
                )
                if capabilities != expected:
                    print(
                        f"{mode} capabilities mismatch: {capabilities} != {expected}",
                        file=sys.stderr,
                    )
                    return 1
        finally:
            if sock is not None:
                sock.close()
            if process.poll() is None:
                process.terminate()
                process.wait(timeout=5)
        return 0


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_agency_authorize_hello.py <fixture>", file=sys.stderr)
        return 2
    fixture = sys.argv[1]
    for driver in ("poll", "serve"):
        for mode in ("allow", "partial", "deny"):
            if run_mode(fixture, mode, driver) != 0:
                return 1
            print(f"hello authorization {mode} ({driver}) passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
