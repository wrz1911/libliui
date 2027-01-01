#!/usr/bin/env python3
"""0.2 multi-client shell session contract (resume_token ownership + grace + TTL)."""

from __future__ import annotations

import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wire02 import WireClient  # noqa: E402


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_unixd_multiclient.py <unixd>", file=sys.stderr)
        return 2
    daemon = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="libliui-unixd-multi-") as root:
        path = os.path.join(root, "unixd.sock")
        env = os.environ.copy()
        env["LIBLIUI_UNIXD_SESSION_GRACE_MS"] = "1500"
        env["LIBLIUI_UNIXD_SESSION_TTL_MS"] = "60000"
        process = subprocess.Popen(
            [daemon, "--socket", path], env=env,
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        a = b = None
        try:
            deadline = time.monotonic() + 5
            while not os.path.exists(path) and time.monotonic() < deadline:
                time.sleep(0.03)
            # 首帧不是 hello（直接发 environment）：服务端必须明确报错并关闭连接
            raw0 = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            raw0.settimeout(3)
            raw0.connect(path)
            raw0.sendall(("JUN2").encode("latin1") + b"\x02\x00\x01\x00" + b"\x00"*4)  # 非 hello 下面用 pack_frame 发
            raw0.close()
            import wire02
            raw1 = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            raw1.settimeout(3)
            raw1.connect(path)
            raw1.sendall(wire02.pack_frame(wire02.T_REQ, 5, {"op": "environment"}))
            data0 = raw1.recv(4096)
            assert b"unsupported" in data0 and b'"ok":false' in data0, data0
            # 首帧非 hello 被拒后连接被关闭
            raw1.settimeout(2)
            try:
                more = raw1.recv(16)
                assert more == b"", f"expected EOF after non-hello first frame, got {more!r}"
            except ConnectionResetError:
                pass
            raw1.close()
            a = WireClient(path, timeout=10.0)
            b = WireClient(path, timeout=10.0)

            raw = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            raw.settimeout(3)
            raw.connect(path)
            raw.sendall(b'{"op":"hello","protocol":"libliui-unix/0.1"}\n')
            buf = b""
            while b"\n" not in buf:
                chunk = raw.recv(4096)
                if not chunk:
                    break
                buf += chunk
            raw.close()
            assert b"unsupported protocol" in buf and b"0.1" in buf, f"0.1 was not rejected: {buf}"

            started = a.call({"op": "shell.start", "command": "cat", "timeout_ms": 10000, "stdin": True})
            job = started["job_id"]
            tok = started["resume_token"]
            assert job and len(tok) == 32
            for op_req in [
                {"op": "shell.poll", "job_id": job, "wait_ms": 0},
                {"op": "shell.input", "job_id": job, "eof": False},
                {"op": "shell.signal", "job_id": job, "signal": "TERM"},
                {"op": "shell.stop", "job_id": job},
            ]:
                r = b.call_raw(op_req, b"steal")[0]
                assert not r.get("ok") and "owner mismatch" in r.get("error", ""), (op_req["op"], r)

            b.call({"op": "shell.input", "job_id": job, "resume_token": tok, "eof": True}, b"from-b\n")
            text = b""
            for _ in range(50):
                polled = a.call({"op": "shell.poll", "job_id": job, "wait_ms": 100, "max_events": 100})
                for ev in polled.get("events", []):
                    text += ev["data_bytes"]
                if polled.get("finished"):
                    break
            assert b"from-b" in text and polled.get("finished"), (text, polled)

            for op_req in [{"op": "shell.input", "job_id": job, "resume_token": tok},
                           {"op": "shell.signal", "job_id": job, "resume_token": tok, "signal": "TERM"}]:
                rr = b.call_raw(op_req, b"")[0]
                assert not rr.get("ok") and "finished" in str(rr.get("error", "")), rr
            p1 = a.call({"op": "shell.poll", "job_id": job, "wait_ms": 0})
            assert p1["finished"] is True
            p2 = b.call({"op": "shell.poll", "job_id": job, "resume_token": tok, "wait_ms": 0})
            assert p2["finished"] is True, f"finished result did not survive first drain: {p2}"

            s2 = a.call({"op": "shell.start", "command": "for i in $(seq 1 40); do echo line-$i; sleep 0.1; done",
                         "timeout_ms": 15000, "stdin": False})
            jid2, tok2 = s2["job_id"], s2["resume_token"]
            time.sleep(0.3)
            a.close()
            a = None
            seen = ""
            for _ in range(10):
                pr = b.call({"op": "shell.poll", "job_id": jid2, "resume_token": tok2, "offset": 1,
                             "wait_ms": 150})
                for ev in pr.get("events", []):
                    seen += ev["data_bytes"].decode()
                if "line-3" in seen:
                    break
            assert "line-1" in seen, f"session output lost after owner disconnect: {seen!r}"

            b.close()
            b = None
            time.sleep(2.2)
            b = WireClient(path, timeout=10.0)
            orphan_q = b.call_raw({"op": "shell.poll", "job_id": jid2, "resume_token": tok2, "wait_ms": 0})[0]
            assert not orphan_q.get("ok"), f"orphan session should have been reclaimed after grace: {orphan_q}"

            ok_job = b.call({"op": "shell.start", "command": "printf ok-multi", "timeout_ms": 5000, "stdin": False})["job_id"]
            got_ok = False
            for _ in range(50):
                pr = b.call({"op": "shell.poll", "job_id": ok_job, "wait_ms": 100})
                if any(b"ok-multi" in ev["data_bytes"] for ev in pr.get("events", [])):
                    got_ok = True
                if pr.get("finished"):
                    break
            assert got_ok, "final healthy poll missing ok-multi"
            print("PASS: 0.2 multiclient ownership, raw input, grace survival, orphan reclaim, TTL result retention")
            return 0
        finally:
            for c in (a, b):
                if c is not None:
                    try:
                        c.close()
                    except Exception:
                        pass
            process.terminate()
            try:
                process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
