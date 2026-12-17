#!/usr/bin/env python3
"""Exercise the public single-client Unix socket transport."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import time


def connect_with_retry(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(5)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.02)
    raise TimeoutError(f"no Unix socket listener at {path}")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_agency_unix.py <fixture>", file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory(prefix="libliui-agency-") as directory:
        path = os.path.join(directory, "agency.sock")
        process = subprocess.Popen(
            [sys.argv[1], path],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            deadline = time.monotonic() + 5
            while not os.path.exists(path):
                if process.poll() is not None:
                    stderr = process.stderr.read() if process.stderr else ""
                    print(f"fixture exited early: {stderr}", file=sys.stderr)
                    return 1
                if time.monotonic() > deadline:
                    print("timed out waiting for Unix socket", file=sys.stderr)
                    return 1
                time.sleep(0.02)
            mode = os.stat(path).st_mode & 0o777
            if mode != 0o600:
                print(f"expected 0600 socket mode, got {mode:o}", file=sys.stderr)
                return 1
            sock = connect_with_retry(path, time.monotonic() + 5)
            stream = None
            try:
                requests = [
                    {
                        "jsonrpc": "2.0",
                        "id": 1,
                        "method": "session.hello",
                        "params": {
                            "protocol": "libliui-agency/0.1",
                            "profile": "agent",
                        },
                    },
                    {"jsonrpc": "2.0", "id": 2, "method": "observe.snapshot"},
                    {
                        "jsonrpc": "2.0",
                        "id": 3,
                        "method": "time.control",
                        "params": {"action": "step", "ms": 3.5},
                    },
                ]
                payload = "".join(json.dumps(request) + "\n" for request in requests)
                sock.sendall(payload.encode("utf-8"))
                stream = sock.makefile("r", encoding="utf-8", newline="\n")
                responses = [json.loads(stream.readline()) for _ in requests]
                if responses[0]["result"]["session"] != "unix-fixture":
                    print("unexpected session id", file=sys.stderr)
                    return 1
                nodes = {node["id"]: node for node in responses[1]["result"]["nodes"]}
                if nodes["text"]["value"] != "unix socket world":
                    print("unexpected snapshot", file=sys.stderr)
                    return 1
                if abs(responses[2]["result"]["time"] - 3.5) > 0.0001:
                    print("unexpected time control", file=sys.stderr)
                    return 1
            finally:
                if stream is not None:
                    stream.close()
                sock.close()
            exit_code = process.wait(timeout=5)
            if exit_code != 0:
                print(process.stderr.read() if process.stderr else "", file=sys.stderr)
                return 1
            if os.path.exists(path):
                print("socket path was not removed", file=sys.stderr)
                return 1
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
    print("Agency Unix socket transport test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
