#!/usr/bin/env python3
"""Multi-client shell sessions on one libliui-unixd.

Sessions are created by the connection that calls shell.start (the owner);
that connection's disconnect stops and removes them.  While the owner is
connected, other same-uid connections may drive its sessions by job_id
(the client uses a separate control connection for shell.input/signal).

Checks:
  - connection B can shell.input into A's session and A sees the output;
  - after a session finishes, shell.input / shell.signal from another
    connection return an INVALID_STATE error instead of touching closed
    fds or a reaped pid;
  - when owner A disconnects, its running session is stopped and removed:
    the process exits and B's poll on the old id reports unknown session
    without dropping B's connection;
  - the daemon stays responsive on both connections afterwards.
"""

from __future__ import annotations

import base64
import json
import os
import socket
import subprocess
import sys
import tempfile
import time


class Conn:
    def __init__(self, path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(15)
        deadline = time.monotonic() + 5
        while True:
            try:
                self.sock.connect(path)
                break
            except OSError:
                if time.monotonic() >= deadline:
                    raise
                time.sleep(0.03)
        self.reader = self.sock.makefile("r", encoding="utf-8", newline="\n")
        self.next_id = 1

    def request(self, payload: dict) -> dict:
        request = dict(payload)
        request.setdefault("id", self.next_id)
        self.next_id += 1
        self.sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
        line = self.reader.readline()
        if not line:
            raise RuntimeError("unixd closed the connection")
        return json.loads(line)

    def call(self, payload: dict) -> dict:
        response = self.request(payload)
        if not response.get("ok"):
            raise RuntimeError(f"unixd error: {response}")
        return response["result"]

    def close(self) -> None:
        try:
            self.reader.close()
        finally:
            self.sock.close()


def b64(data: bytes) -> str:
    return base64.b64encode(data).decode("ascii")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_unixd_multiclient.py <unixd>", file=sys.stderr)
        return 2
    daemon = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="libliui-unixd-multi-") as root:
        path = os.path.join(root, "unixd.sock")
        process = subprocess.Popen(
            [daemon, "--socket", path],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        a = b = b2 = None
        try:
            a = Conn(path)
            b = Conn(path)
            b.call({"op": "hello", "protocol": "libliui-unix/0.1"})

            # 1) Cross-connection input: B writes into A's session.
            job = a.call({"op": "shell.start", "command": "cat",
                          "timeout_ms": 10000})["job_id"]
            for _ in range(100):
                polled = a.call({"op": "shell.poll", "job_id": job,
                                 "wait_ms": 50})
                if polled.get("pid"):
                    break
            b.call({"op": "shell.input", "job_id": job,
                    "data_base64": b64(b"from-b\n"), "eof": True})
            text = b""
            finished = None
            for _ in range(100):
                polled = a.call({"op": "shell.poll", "job_id": job,
                                 "wait_ms": 50})
                for event in polled.get("events", []):
                    if event.get("event") == "shell.output":
                        text += base64.b64decode(event["data_base64"])
                if polled.get("finished"):
                    finished = polled
                    break
            if finished is None or b"from-b" not in text:
                print(f"cross-connection input failed: {text!r} "
                      f"{finished!r}", file=sys.stderr)
                return 1

            # 2) A finished session that nobody has polled yet rejects
            #    input/signal with INVALID_STATE and keeps the connection
            #    usable (a stale job id must not tear down the client link).
            finished_job = a.call({"op": "shell.start", "command": "true",
                                   "timeout_ms": 5000})["job_id"]
            time.sleep(0.6)
            late_input = b.request({"op": "shell.input",
                                    "job_id": finished_job,
                                    "data_base64": b64(b"x"),
                                    "eof": False})
            if (late_input.get("ok")
                    or "finished" not in str(late_input.get("error", ""))):
                print(f"input on finished session not rejected: "
                      f"{late_input}", file=sys.stderr)
                return 1
            late_signal = b.request({"op": "shell.signal",
                                     "job_id": finished_job,
                                     "signal": "TERM"})
            if (late_signal.get("ok")
                    or "finished" not in str(late_signal.get("error", ""))):
                print(f"signal on finished session not rejected: "
                      f"{late_signal}", file=sys.stderr)
                return 1
            drained = a.request({"op": "shell.poll",
                                 "job_id": finished_job, "wait_ms": 0})
            if not drained.get("ok") or not drained["result"].get(
                    "finished"):
                print(f"finished session did not report finished: "
                      f"{drained}", file=sys.stderr)
                return 1
            # Polling the now-collected session id is an error, not a
            # disconnect.
            stale = b.request({"op": "shell.poll", "job_id": finished_job,
                               "wait_ms": 0})
            if stale.get("ok") or "unknown shell session" not in str(
                    stale.get("error", "")):
                print(f"stale job id poll unexpected: {stale}",
                      file=sys.stderr)
                return 1

            # 3) Owner disconnect stops its running session; another
            #    connection observes finished on poll.
            long_job = a.call({"op": "shell.start", "command": "sleep 30",
                               "timeout_ms": 60000})["job_id"]
            pid = 0
            for _ in range(100):
                polled = b.call({"op": "shell.poll", "job_id": long_job,
                                 "wait_ms": 50})
                pid = int(polled.get("pid", 0))
                if pid > 0:
                    break
            if pid <= 0:
                print("long session reported no pid", file=sys.stderr)
                return 1
            a.close()
            a = None
            # The owner's sessions are stopped and removed with it: the
            # process goes away and another connection's poll reports the
            # id as unknown instead of blocking forever.
            deadline = time.monotonic() + 5
            alive = True
            while time.monotonic() < deadline:
                try:
                    os.kill(pid, 0)
                except (ProcessLookupError, PermissionError):
                    alive = False
                    break
                time.sleep(0.05)
            if alive:
                print(f"owner-disconnect left pid {pid} running",
                      file=sys.stderr)
                return 1
            orphan = b.request({"op": "shell.poll", "job_id": long_job,
                                "wait_ms": 0})
            if orphan.get("ok") or "unknown shell session" not in str(
                    orphan.get("error", "")):
                print(f"owner-disconnect session poll unexpected: "
                      f"{orphan}", file=sys.stderr)
                return 1

            # 4) Both remaining connections keep working.
            b2 = Conn(path)
            b2.call({"op": "hello", "protocol": "libliui-unix/0.1"})
            for index, conn in enumerate((b, b2)):
                result = conn.call({"op": "shell.start",
                                    "command": f"printf ok-{index}",
                                    "timeout_ms": 5000})
                job_id = result["job_id"]
                output = b""
                done = False
                for _ in range(100):
                    polled = conn.call({"op": "shell.poll",
                                        "job_id": job_id,
                                        "wait_ms": 50})
                    for event in polled.get("events", []):
                        if event.get("event") == "shell.output":
                            output += base64.b64decode(
                                event["data_base64"])
                    if polled.get("finished"):
                        done = True
                        break
                if not done or f"ok-{index}".encode() not in output:
                    print(f"connection {index} degraded: {output!r} "
                          f"{done}", file=sys.stderr)
                    return 1
        finally:
            for conn in (a, b, b2):
                if conn is not None:
                    conn.close()
            process.terminate()
            try:
                process.wait(timeout=5)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
