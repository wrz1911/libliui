#!/usr/bin/env python3
"""M1 end-to-end RPC test: explicit session_id prompt + protocol handshake checks."""
from __future__ import annotations

import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


class Handler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            req = json.loads(raw.decode("utf-8"))
        except Exception:
            req = {}
        last_user = ""
        for m in reversed(req.get("messages", [])):
            if m.get("role") == "user":
                last_user = str(m.get("content", ""))
                break
        reply = "REPLY[" + last_user[:80] + "]"
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        chunk = {
            "choices": [{"delta": {"content": reply}, "index": 0}],
        }
        self.wfile.write(("data: " + json.dumps(chunk, ensure_ascii=False) + "\n\n").encode("utf-8"))
        end_chunk = {
            "choices": [{"delta": {}, "finish_reason": "stop", "index": 0}],
            "usage": {"prompt_tokens": 42, "completion_tokens": 9, "total_tokens": 51},
        }
        self.wfile.write(("data: " + json.dumps(end_chunk, ensure_ascii=False) + "\n\n").encode("utf-8"))
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        pass


def main() -> int:
    binary = os.path.abspath(sys.argv[1])
    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        with tempfile.TemporaryDirectory(prefix="jing-m1-rpc-") as root:
            state = os.path.join(root, "state")
            ws = os.path.join(root, "ws")
            os.makedirs(ws, exist_ok=True)
            env = os.environ.copy()
            env.update({
                "JING_STATE_DIR": state,
                "JING_WORKSPACE": ws,
                "JING_ENDPOINT": f"http://127.0.0.1:{srv.server_port}/chat/completions",
                "JING_API_KEY": "m1-test",
                "JING_MODEL": "m1-fake",
                "JING_DESKTOP_NOTIFY": "0",
                "JING_LANDLOCK_SANDBOX": "0",
            })
            proc = subprocess.Popen(
                [binary, "--mode", "rpc"],
                stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
                text=True, bufsize=1, env=env, cwd=ws,
            )
            import queue
            q: queue.Queue[dict] = queue.Queue()

            def reader():
                for line in proc.stdout:
                    try:
                        q.put(json.loads(line))
                    except Exception:
                        pass

            threading.Thread(target=reader, daemon=True).start()
            events: list[dict] = []

            def send(payload: dict) -> None:
                proc.stdin.write(json.dumps(payload, ensure_ascii=False) + "\n")
                proc.stdin.flush()

            def call(payload: dict, timeout: float = 20.0) -> dict:
                cid = payload.setdefault("id", int(time.time() * 1000000) % 100000000)
                payload = dict(payload, id=cid)
                send(payload)
                deadline = time.monotonic() + timeout
                while time.monotonic() < deadline:
                    try:
                        m = q.get(timeout=max(0.05, deadline - time.monotonic()))
                    except queue.Empty:
                        break
                    if m.get("type") == "approval_request":
                        send({"id": m.get("id"), "type": "approval", "allow": True})
                        continue
                    if m.get("type") == "response" and m.get("id") == cid:
                        return m
                    if m.get("type") == "event":
                        events.append(m)
                raise RuntimeError(f"timeout for {payload}")

            try:
                # 1. hello protocol handshake strong validation
                bad_hello = call({"type": "hello", "protocol": "libliui-jing-rpc/0.1"})
                assert bad_hello.get("ok") is False, f"bad hello accepted: {bad_hello}"
                assert bad_hello.get("expected_protocol") == "libliui-jing-rpc/2", bad_hello
                old_hello = call({"type": "hello", "protocol": "libliui-jing-rpc/1"})
                assert old_hello.get("ok") is False and old_hello.get("expected_protocol") == "libliui-jing-rpc/2", old_hello
                no_proto_hello = call({"type": "hello"})
                assert no_proto_hello.get("ok") is False, f"hello without protocol accepted: {no_proto_hello}"
                ok_hello = call({"type": "hello", "protocol": "libliui-jing-rpc/2"})
                assert ok_hello.get("ok") is True and ok_hello["data"]["protocol"] == "libliui-jing-rpc/2", ok_hello

                # Bad protocol on arbitrary command must be rejected without executing:
                bad_cmd = call({"type": "session.new", "protocol": "wrong"})
                assert bad_cmd.get("ok") is False, f"wrong protocol command executed: {bad_cmd}"

                # 2. Two sessions: initial A, then create/switch to B.
                st0 = call({"type": "get_state"})
                sid_a = st0["data"]["session_id"]
                assert sid_a, f"empty initial sid: {st0}"
                new_b = call({"type": "session.new"})
                assert new_b.get("ok") is True, new_b
                sid_b = new_b["data"]["id"]
                assert sid_b and sid_b != sid_a, (sid_a, sid_b)
                st_b = call({"type": "get_state"})
                assert st_b["data"]["session_id"] == sid_b, "view should be on B"

                # 3. Prompt explicitly addressed to A while current view is B.
                r_prompt = call({"type": "prompt", "text": "hello-explicit-A", "session_id": sid_a})
                assert r_prompt.get("data", {}).get("session_id") == sid_a, f"prompt reply must carry target sid A: {r_prompt}"
                assert r_prompt.get("ok") is True, f"idle cross-session prompt should be accepted/queued: {r_prompt}"

                # Prompt to non-existent sid must fail explicitly without touching B:
                r_bad_sid = call({"type": "prompt", "text": "should-not-run", "session_id": "nonexistent-sid"})
                assert r_bad_sid.get("ok") is False, r_bad_sid

                # Wait until A history contains reply and server busy is False.
                db_path = os.path.join(state, "jing.sqlite3")
                deadline = time.monotonic() + 30.0
                landed_a = False
                while time.monotonic() < deadline:
                    st = call({"type": "get_state"})
                    db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=5)
                    n_a = db.execute(
                        "SELECT COUNT(*) FROM events WHERE session_id=? AND text LIKE '%REPLY[hello-explicit-A]%'",
                        (sid_a,),
                    ).fetchone()[0]
                    db.close()
                    if n_a >= 1 and not st["data"].get("busy", True):
                        landed_a = True
                        break
                    time.sleep(0.1)
                assert landed_a, "A turn did not land in A within timeout"
                # Extra 0.3s to catch any late post-turn leakage.
                time.sleep(0.3)

                db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=5)
                a_user = db.execute(
                    "SELECT COUNT(*) FROM events WHERE session_id=? AND kind='user' AND text LIKE '%hello-explicit-A%'",
                    (sid_a,),
                ).fetchone()[0]
                a_reply = db.execute(
                    "SELECT COUNT(*) FROM events WHERE session_id=? AND text LIKE '%REPLY[hello-explicit-A]%'",
                    (sid_a,),
                ).fetchone()[0]
                b_leak = db.execute(
                    "SELECT COUNT(*) FROM events WHERE session_id=? AND (text LIKE '%hello-explicit-A%' OR text LIKE '%REPLY[%' OR text LIKE '%should-not-run%')",
                    (sid_b,),
                ).fetchone()[0]
                bad_leak = db.execute(
                    "SELECT COUNT(*) FROM events WHERE text LIKE '%should-not-run%'"
                ).fetchone()[0]
                ledger_a = db.execute(
                    "SELECT COUNT(*) FROM usage_ledger WHERE session_id=? AND session_id <> '' AND prompt_tokens > 0",
                    (sid_a,),
                ).fetchone()[0]
                ledger_empty = db.execute(
                    "SELECT COUNT(*) FROM usage_ledger WHERE session_id=''"
                ).fetchone()[0]
                ledger_b = db.execute(
                    "SELECT COUNT(*) FROM usage_ledger WHERE session_id=?",
                    (sid_b,),
                ).fetchone()[0]
                ver = db.execute("PRAGMA user_version").fetchone()[0]
                db.close()

                assert a_user >= 1 and a_reply >= 1, (a_user, a_reply)
                assert b_leak == 0, f"B leaked A events count={b_leak}"
                assert bad_leak == 0, "should-not-run prompt was executed!"
                assert ledger_a >= 1, "usage ledger for A missing"
                assert ledger_empty == 0, "empty sid ledger rows exist"
                assert ledger_b == 0, f"B got ledger rows={ledger_b}"
                assert ver == 5, f"schema version changed: {ver}"

                # Check stored history via RPC session.entries for B vs A (sanity):
                print(
                    f"M1 explicit-sid RPC test PASS: sid_a={sid_a[:8]} sid_b={sid_b[:8]} "
                    f"a_user={a_user} a_reply={a_reply} b_leak={b_leak} ledger_a={ledger_a} "
                    f"ledger_empty={ledger_empty} schema={ver}",
                    flush=True,
                )
                return 0
            finally:
                try:
                    send({"id": 999999, "type": "shutdown"})
                    proc.wait(timeout=8)
                except Exception:
                    proc.kill()
                    proc.wait(timeout=5)
    finally:
        srv.shutdown()
        srv.server_close()


if __name__ == "__main__":
    raise SystemExit(main())
