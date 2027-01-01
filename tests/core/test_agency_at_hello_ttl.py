#!/usr/bin/env python3
"""P3-G Grant AT_HELLO TTL, pending receipts, slow-authorize WARN and bind parent dir checks."""

from __future__ import annotations

import json
import os
import socket
import stat
import subprocess
import sys
import tempfile
import time


class LineReader:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.buf = b""

    def read_one(self, timeout: float = 5.0) -> dict:
        deadline = time.monotonic() + timeout
        while b"\n" not in self.buf:
            rem = deadline - time.monotonic()
            if rem <= 0:
                raise TimeoutError("timed out reading line")
            self.sock.settimeout(max(0.05, rem))
            chunk = self.sock.recv(4096)
            if not chunk:
                raise EOFError("connection closed")
            self.buf += chunk
        line, self.buf = self.buf.split(b"\n", 1)
        return json.loads(line.decode("utf-8"))

    def read_until(self, pred, timeout: float = 5.0):
        deadline = time.monotonic() + timeout
        notes = []
        while time.monotonic() < deadline:
            obj = self.read_one(timeout=max(0.05, deadline - time.monotonic()))
            if pred(obj):
                return obj, notes
            notes.append(obj)
        raise TimeoutError("predicate not matched before timeout")

    def expect_eof(self, timeout: float = 5.0):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            try:
                self.read_one(timeout=max(0.05, deadline - time.monotonic()))
            except EOFError:
                return
            except TimeoutError:
                break
        raise AssertionError("expected EOF after close_after_flush")


def connect(path: str, timeout: float = 5.0) -> socket.socket:
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(3.0)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.02)
    raise TimeoutError(f"cannot connect {path}")


def send_hello(sock: socket.socket, rid: int):
    sock.sendall(
        (
            json.dumps(
                {
                    "jsonrpc": "2.0",
                    "id": rid,
                    "method": "session.hello",
                    "params": {
                        "protocol": "libliui-agency/0.3",
                        "profile": "agent",
                        "capabilities": ["observe", "act"],
                    },
                }
            )
            + "\n"
        ).encode("utf-8")
    )


def start_fixture(fixture: str, path: str, driver: str, extra: dict[str, str]) -> subprocess.Popen:
    env = os.environ.copy()
    env.update(extra)
    args = [fixture, path] + (["poll"] if driver == "poll" else [])
    proc = subprocess.Popen(
        args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True, env=env,
    )
    # Wait for socket listener to appear:
    s = connect(path, timeout=8.0)
    s.close()
    time.sleep(0.05)
    return proc


def stop_fixture(proc: subprocess.Popen) -> str:
    try:
        if proc.stdin is not None and not proc.stdin.closed:
            proc.stdin.close()
    except Exception:
        pass
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.terminate()
        try:
            proc.wait(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)
    err = proc.stderr.read() if proc.stderr is not None else ""
    return err


def reason_of(obj: dict) -> str:
    return str(obj.get("error", {}).get("data", {}).get("reason", ""))


def run_ttl_suite(fixture: str, driver: str) -> None:
    with tempfile.TemporaryDirectory(prefix="libliui-at-hello-ttl-") as d:
        path = os.path.join(d, "agency.sock")
        proc = start_fixture(
            fixture, path, driver,
            {
                "LIBLIUI_HELLO_AUTHORIZE": "never_pull",
                "LIBLIUI_PENDING_AUTH_TIMEOUT_MS": "500",
                "LIBLIUI_MAX_CLIENTS": "2",
            },
        )
        a = b = c = e = None
        try:
            # A & B fill the two slots as pending hello.
            a = connect(path)
            ra = LineReader(a)
            send_hello(a, 11)
            note_a, _ = ra.read_until(lambda o: o.get("method") == "session.authorization_pending", timeout=3.0)
            assert note_a["params"]["timeout_ms"] == 500, note_a

            b = connect(path)
            rb = LineReader(b)
            send_hello(b, 22)
            note_b, _ = rb.read_until(lambda o: o.get("method") == "session.authorization_pending", timeout=3.0)
            assert note_b["params"]["timeout_ms"] == 500, note_b

            # Full slots: third client gets explicit busy error then EOF.
            c = connect(path)
            rc = LineReader(c)
            busy_obj = rc.read_one(timeout=3.0)
            assert reason_of(busy_obj) == "server_busy", busy_obj
            rc.expect_eof(timeout=3.0)
            c.close()
            c = None

            # Non-hello request while pending -> explicit waiting reply without dropping connection.
            a.sendall(b'{"jsonrpc":"2.0","id":77,"method":"ping","params":{}}\n')
            wait_obj, _ = ra.read_until(lambda o: o.get("id") == 77 and "error" in o, timeout=3.0)
            assert reason_of(wait_obj) == "authorization_pending", wait_obj
            assert "authorization pending" in wait_obj["error"]["message"]

            # Both A and B expire via TTL -> authorization_expired error then clean EOF.
            exp_a, _ = ra.read_until(lambda o: reason_of(o) == "authorization_expired", timeout=3.0)
            assert exp_a.get("id") == 11, exp_a
            ra.expect_eof(timeout=4.0)
            exp_b, _ = rb.read_until(lambda o: reason_of(o) == "authorization_expired", timeout=3.0)
            assert exp_b.get("id") == 22, exp_b
            rb.expect_eof(timeout=4.0)
            a.close()
            a = None
            b.close()
            b = None

            # New client E must now be admitted into pending (slot released), not busy!
            time.sleep(0.08)
            e = connect(path)
            re_ = LineReader(e)
            send_hello(e, 44)
            note_e, _ = re_.read_until(
                lambda o: o.get("method") == "session.authorization_pending" or reason_of(o) == "server_busy",
                timeout=3.0,
            )
            assert note_e.get("method") == "session.authorization_pending", f"slot not released: {note_e}"
        finally:
            for s in (a, b, c, e):
                if s is not None:
                    s.close()
            stop_fixture(proc)

    # Duplicate hello while pending must be rejected & closed.
    with tempfile.TemporaryDirectory(prefix="libliui-at-hello-dup-") as d:
        path = os.path.join(d, "agency.sock")
        proc = start_fixture(
            fixture, path, driver,
            {
                "LIBLIUI_HELLO_AUTHORIZE": "never_pull",
                "LIBLIUI_PENDING_AUTH_TIMEOUT_MS": "5000",
                "LIBLIUI_MAX_CLIENTS": "4",
            },
        )
        s = None
        try:
            s = connect(path)
            r = LineReader(s)
            send_hello(s, 1)
            r.read_until(lambda o: o.get("method") == "session.authorization_pending", timeout=3.0)
            send_hello(s, 2)
            err, _ = r.read_until(lambda o: "error" in o, timeout=3.0)
            assert reason_of(err) == "duplicate_hello_pending", err
            r.expect_eof(timeout=3.0)
        finally:
            if s is not None:
                s.close()
            stop_fixture(proc)

    # Host pulled (delivered=true) but never decides -> still expired and cleaned.
    with tempfile.TemporaryDirectory(prefix="libliui-at-hello-deliv-") as d:
        path = os.path.join(d, "agency.sock")
        proc = start_fixture(
            fixture, path, driver,
            {
                "LIBLIUI_HELLO_AUTHORIZE": "never",
                "LIBLIUI_PENDING_AUTH_TIMEOUT_MS": "350",
            },
        )
        s = None
        try:
            s = connect(path)
            r = LineReader(s)
            send_hello(s, 7)
            r.read_until(lambda o: o.get("method") == "session.authorization_pending", timeout=3.0)
            r.read_until(lambda o: reason_of(o) == "authorization_expired", timeout=3.0)
            r.expect_eof(timeout=4.0)
        finally:
            if s is not None:
                s.close()
            stop_fixture(proc)


def run_slow_authorize_warn(fixture: str) -> None:
    for slow_ms, should_warn in (("70", True), ("1", False)):
        with tempfile.TemporaryDirectory(prefix="libliui-auth-slow-") as d:
            path = os.path.join(d, "agency.sock")
            proc = start_fixture(
                fixture, path, "serve",
                {"LIBLIUI_AUTHORIZE": "allow", "LIBLIUI_SLOW_AUTHORIZE_MS": slow_ms},
            )
            s = None
            try:
                s = connect(path)
                r = LineReader(s)
                send_hello(s, 5)
                res, _ = r.read_until(lambda o: o.get("id") == 5 and "result" in o, timeout=3.0)
                assert res["result"].get("capabilities"), res
            finally:
                if s is not None:
                    s.close()
                err = stop_fixture(proc)
            warned = (">20ms" in err and "authorize" in err and "WARN" in err)
            assert warned == should_warn, f"slow={slow_ms} warned={warned} stderr={err!r}"


def run_bind_parent_dir(fixture: str) -> None:
    with tempfile.TemporaryDirectory(prefix="libliui-bind-parent-") as d:
        subdir = os.path.join(d, "nested", "parent")
        path = os.path.join(subdir, "agency.sock")
        assert not os.path.exists(subdir)
        proc = start_fixture(fixture, path, "serve", {})
        try:
            st = os.stat(subdir)
            assert stat.S_ISDIR(st.st_mode), "parent is not a dir"
            mode = stat.S_IMODE(st.st_mode)
            assert mode == 0o700, f"expected 0700, got {oct(mode)}"
            assert st.st_uid == os.geteuid(), f"uid mismatch {st.st_uid} != {os.geteuid()}"
        finally:
            stop_fixture(proc)


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_agency_at_hello_ttl.py <fixture>", file=sys.stderr)
        return 2
    fixture = sys.argv[1]
    for driver in ("serve", "poll"):
        run_ttl_suite(fixture, driver)
        print(f"TTL/busy/pending-reply/duplicate/delivered tests passed ({driver})", flush=True)
    run_slow_authorize_warn(fixture)
    print("slow authorize WARN and fast no-WARN tests passed", flush=True)
    run_bind_parent_dir(fixture)
    print("bind parent dir 0700 creation test passed", flush=True)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
