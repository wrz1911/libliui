#!/usr/bin/env python3
"""Exercise the public runtime authorization hook on the Unix server."""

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
        sock.settimeout(3.0)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.02)
    raise TimeoutError(f"no Unix socket listener at {path}")


def start_fixture(fixture: str, path: str, mode: str) -> subprocess.Popen:
    environment = dict(os.environ)
    environment["LIBLIUI_AUTHORIZE"] = mode
    return subprocess.Popen(
        [fixture, path],
        stdin=subprocess.PIPE,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        env=environment,
    )


def stop_fixture(process: subprocess.Popen) -> int:
    if process.stdin is not None:
        process.stdin.close()
    try:
        return process.wait(timeout=6)
    except subprocess.TimeoutExpired:
        process.kill()
        process.wait(timeout=5)
        return 1


def hello_bytes() -> bytes:
    request = {
        "jsonrpc": "2.0",
        "id": 1,
        "method": "session.hello",
        "params": {"protocol": "libliui-agency/0.1", "profile": "agent"},
    }
    return (json.dumps(request) + "\n").encode("utf-8")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_agency_authorize.py <fixture>", file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory(prefix="libliui-agency-auth-") as directory:
        # Denied peer: connection closes without a Session or a hello response.
        denied_path = os.path.join(directory, "denied.sock")
        denied = start_fixture(sys.argv[1], denied_path, "deny")
        try:
            sock = connect_with_retry(denied_path, time.monotonic() + 5)
            try:
                try:
                    sock.sendall(hello_bytes())
                except (BrokenPipeError, ConnectionResetError):
                    response = b""
                else:
                    try:
                        response = sock.recv(1)
                    except ConnectionResetError:
                        response = b""
            finally:
                sock.close()
        finally:
            denied_code = stop_fixture(denied)
        if response:
            print("denied peer received a response", file=sys.stderr)
            return 1
        if denied_code != 0:
            print(f"denied fixture exited with {denied_code}", file=sys.stderr)
            return 1

        # Allowed peer: normal Session, hello succeeds.
        allowed_path = os.path.join(directory, "allowed.sock")
        allowed = start_fixture(sys.argv[1], allowed_path, "allow")
        try:
            sock = connect_with_retry(allowed_path, time.monotonic() + 5)
            try:
                sock.sendall(hello_bytes())
                stream = sock.makefile("r", encoding="utf-8", newline="\n")
                try:
                    response = json.loads(stream.readline())
                finally:
                    stream.close()
            finally:
                sock.close()
        finally:
            allowed_code = stop_fixture(allowed)
        if response.get("result", {}).get("profile") != "agent":
            print(f"allowed peer hello failed: {response}", file=sys.stderr)
            return 1
        if allowed_code != 0:
            print(f"allowed fixture exited with {allowed_code}", file=sys.stderr)
            return 1
    print("Agency runtime authorization test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
