#!/usr/bin/env python3
"""Exercise the public multi-client Unix socket Agency server."""

from __future__ import annotations

import json
import os
import select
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


def recv_lines(sock: socket.socket, count: int) -> list[dict]:
    stream = sock.makefile("r", encoding="utf-8", newline="\n")
    try:
        return [json.loads(stream.readline()) for _ in range(count)]
    finally:
        stream.close()


def hello(sock: socket.socket, request_id: int) -> dict:
    request = {
        "jsonrpc": "2.0",
        "id": request_id,
        "method": "session.hello",
        "params": {"protocol": "libliui-agency/0.1", "profile": "agent"},
    }
    sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
    return recv_lines(sock, 1)[0]


def main() -> int:
    if len(sys.argv) not in (2, 3):
        print("usage: test_agency_server.py <fixture> [poll]", file=sys.stderr)
        return 2
    fixture_command = [sys.argv[1]]
    if len(sys.argv) == 3:
        fixture_command.append(sys.argv[2])
    with tempfile.TemporaryDirectory(prefix="libliui-agency-server-") as directory:
        path = os.path.join(directory, "agency.sock")
        # Leave a stale socket behind. The server must unlink it after
        # detecting that no peer is listening.
        stale = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        stale.bind(path)
        stale.close()

        process = subprocess.Popen(
            [sys.argv[1], path, *fixture_command[1:]],
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        clients: list[socket.socket] = []
        try:
            deadline = time.monotonic() + 5
            first = connect_with_retry(path, deadline)
            clients.append(first)
            mode = os.stat(path).st_mode & 0o777
            if mode != 0o600:
                print(f"expected 0600 socket mode, got {mode:o}", file=sys.stderr)
                return 1
            second = connect_with_retry(path, deadline)
            clients.append(second)

            first_hello = hello(first, 1)
            second_hello = hello(second, 2)
            first_session = first_hello["result"]["session"]
            second_session = second_hello["result"]["session"]
            if first_session == second_session:
                print("clients unexpectedly share a session id", file=sys.stderr)
                return 1
            if first_hello["result"]["profile"] != "agent":
                print("unexpected profile", file=sys.stderr)
                return 1

            # An oversized provider payload must produce an explicit
            # JSON-RPC error instead of silently closing the connection.
            first.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 31,
                             "method": "observe.desktop"}) + "\n").encode("utf-8")
            )
            oversize = recv_lines(first, 1)[0]
            if (
                oversize.get("id") != 31
                or oversize.get("error", {}).get("code") != -32002
            ):
                print("oversized response was not reported", oversize,
                      file=sys.stderr)
                return 1
            first.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 32,
                             "method": "observe.snapshot"}) + "\n").encode("utf-8")
            )
            still_open = recv_lines(first, 1)[0]
            if "result" not in still_open:
                print("server closed after oversized response", still_open,
                      file=sys.stderr)
                return 1

            # Shared World: one client's time.control is visible to the other.
            step = {
                "jsonrpc": "2.0",
                "id": 3,
                "method": "time.control",
                "params": {"action": "step", "ms": 5.0},
            }
            first.sendall((json.dumps(step) + "\n").encode("utf-8"))
            step_response = recv_lines(first, 1)[0]
            if abs(step_response["result"]["time"] - 5.0) > 0.0001:
                print("unexpected step response", step_response, file=sys.stderr)
                return 1
            first.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 4,
                             "method": "observe.snapshot"}) + "\n").encode("utf-8")
            )
            second.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 5,
                             "method": "observe.snapshot"}) + "\n").encode("utf-8")
            )
            first_snapshot = recv_lines(first, 1)[0]
            second_snapshot = recv_lines(second, 1)[0]
            for response in (first_snapshot, second_snapshot):
                nodes = {node["id"]: node for node in response["result"]["nodes"]}
                if nodes["editor"]["value"] != "shared world":
                    print("unexpected shared world snapshot", response, file=sys.stderr)
                    return 1
                if abs(response["result"]["time"] - 5.0) > 0.0001:
                    print("world time is not shared", response, file=sys.stderr)
                    return 1

            # NDJSON may arrive in fragments; a response must wait for the newline.
            request = json.dumps(
                {"jsonrpc": "2.0", "id": 6, "method": "observe.snapshot"}
            )
            first.sendall(request[:20].encode("utf-8"))
            readable, _, _ = select.select([first], [], [], 0.15)
            if readable:
                print("server replied before a complete line", file=sys.stderr)
                return 1
            first.sendall((request[20:] + "\n").encode("utf-8"))
            partial_response = recv_lines(first, 1)[0]
            if partial_response["id"] != 6:
                print("unexpected partial framing response", file=sys.stderr)
                return 1

            # Both sessions share one World; the server serializes complete
            # requests and each command runs against the latest state.
            first.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 9,
                             "method": "command",
                             "params": {"name": "bump",
                                        "args": {}}}) + "\n").encode("utf-8")
            )
            second.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 10,
                             "method": "command",
                             "params": {"name": "bump",
                                        "args": {}}}) + "\n").encode("utf-8")
            )
            first_bump = recv_lines(first, 1)[0]
            second_bump = recv_lines(second, 1)[0]
            for response in (first_bump, second_bump):
                if "result" not in response or not isinstance(
                    response["result"].get("seq"), int
                ):
                    print("multi-session command failed", response,
                          file=sys.stderr)
                    return 1
            first.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 11,
                             "method": "observe.snapshot"}) + "\n").encode("utf-8")
            )
            after_bump = recv_lines(first, 1)[0]
            bump_nodes = {
                node["id"]: node for node in after_bump["result"]["nodes"]
            }
            if bump_nodes["editor"].get("value") != "bumped 2":
                print("multi-session command order lost", after_bump,
                      file=sys.stderr)
                return 1

            # A disconnected client must not stop the server.
            second.close()
            clients.remove(second)
            third = connect_with_retry(path, time.monotonic() + 5)
            clients.append(third)
            third_hello = hello(third, 7)
            if third_hello["result"]["session"] == first_session:
                print("replacement client reused the first session", file=sys.stderr)
                return 1

            first.sendall(
                (json.dumps({"jsonrpc": "2.0", "id": 8,
                             "method": "observe.snapshot"}) + "\n").encode("utf-8")
            )
            after_disconnect = recv_lines(first, 1)[0]
            if "result" not in after_disconnect:
                print("first client stopped working after peer disconnect",
                      file=sys.stderr)
                return 1

            for sock in clients:
                sock.close()
            clients.clear()
            process.stdin.close()
            exit_code = process.wait(timeout=5)
            if exit_code != 0:
                print(process.stderr.read(), file=sys.stderr)
                return 1
            if os.path.exists(path):
                print("socket path was not removed", file=sys.stderr)
                return 1
        finally:
            for sock in clients:
                sock.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
    print("Agency multi-client Unix server test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
