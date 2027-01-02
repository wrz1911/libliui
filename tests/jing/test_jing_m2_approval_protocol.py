#!/usr/bin/env python3
"""M2 RPC protocol acceptance: request_id modal slots, answered_by trace, TTL timeout."""
from __future__ import annotations

import json
import os
import queue
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def tool_call(call_id: str, name: str, args: dict) -> dict:
    return {
        "role": "assistant",
        "content": "",
        "tool_calls": [
            {"id": call_id, "type": "function",
             "function": {"name": name, "arguments": json.dumps(args, ensure_ascii=False)}}
        ],
    }


class ModelHandler(BaseHTTPRequestHandler):
    workspace = ""

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(length).decode("utf-8"))
        messages = req.get("messages", [])
        ws = type(self).workspace
        last_user = ""
        for m in reversed(messages):
            if m.get("role") == "user":
                last_user = str(m.get("content", ""))
                break
        done_ids = {m.get("tool_call_id") for m in messages if m.get("role") == "tool"}

        msg = None
        if "need-approval-A" in last_user:
            if "call-approval-a" not in done_ids:
                msg = tool_call("call-approval-a", "shell", {"command": "touch " + os.path.join(ws, "approved_a.txt")})
            else:
                msg = {"role": "assistant", "content": "approved-a-finished"}
        elif "need-question-A" in last_user:
            if "call-question-a" not in done_ids:
                msg = tool_call("call-question-a", "ask_user_question", {
                    "question": "选择方向 Q?", "header": "测试提问",
                    "options": [{"label": "选项甲", "description": "d1"}, {"label": "选项乙", "description": "d2"}],
                    "allow_free_text": True,
                })
            else:
                msg = {"role": "assistant", "content": "question-finished"}
        elif "need-timeout-A" in last_user:
            if "call-timeout-a" not in done_ids:
                msg = tool_call("call-timeout-a", "shell", {"command": "touch " + os.path.join(ws, "timeout_cmd.txt")})
            else:
                msg = {"role": "assistant", "content": "timeout-replied"}
        elif "need-timeout-Q" in last_user:
            if "call-timeout-q" not in done_ids:
                msg = tool_call("call-timeout-q", "ask_user_question", {
                    "question": "超时问题?", "options": [{"label": "X", "description": ""}]
                })
            else:
                msg = {"role": "assistant", "content": "question-timeout-replied"}
        else:
            msg = {"role": "assistant", "content": "plain-ok"}

        body = json.dumps({"choices": [{"message": msg}]}, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        pass


class RpcSockClient:
    def __init__(self, path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        deadline = time.monotonic() + 10
        while True:
            try:
                self.sock.connect(path)
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        self.f = self.sock.makefile("rb")
        self.resp: dict[int, dict] = {}
        self.events: list[dict] = []
        self.cv = threading.Condition()
        self.next_id = 100
        self.alive = True
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        for line in self.f:
            try:
                obj = json.loads(line.decode("utf-8"))
            except Exception:
                continue
            with self.cv:
                if obj.get("type") == "response" and isinstance(obj.get("id"), int):
                    self.resp[obj["id"]] = obj
                else:
                    self.events.append(obj)
                self.cv.notify_all()
        with self.cv:
            self.alive = False
            self.cv.notify_all()

    def call(self, payload: dict, timeout: float = 10.0) -> dict:
        with self.cv:
            self.next_id += 1
            cid = self.next_id
            msg = dict(payload, id=cid)
            self.sock.sendall((json.dumps(msg, ensure_ascii=False) + "\n").encode("utf-8"))
            deadline = time.monotonic() + timeout
            while cid not in self.resp:
                if not self.alive:
                    raise RuntimeError("socket closed")
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError(f"timeout waiting response id={cid} for {payload}")
                self.cv.wait(min(rem, 0.2))
            return self.resp.pop(cid)

    def wait_event(self, pred, timeout: float = 10.0) -> dict:
        deadline = time.monotonic() + timeout
        idx = 0
        with self.cv:
            while True:
                while idx < len(self.events):
                    ev = self.events[idx]
                    idx += 1
                    if pred(ev):
                        return ev
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError("timeout waiting event")
                self.cv.wait(min(rem, 0.2))

    def close(self) -> None:
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


def start_jing(binary: str, root: str, endpoint: str, extra_env: dict | None = None) -> subprocess.Popen:
    state = os.path.join(root, "state")
    ws = os.path.join(root, "ws")
    os.makedirs(ws, exist_ok=True)
    env = os.environ.copy()
    env.update({
        "JING_STATE_DIR": state,
        "JING_WORKSPACE": ws,
        "JING_ENDPOINT": endpoint,
        "JING_API_KEY": "k",
        "JING_MODEL": "fake-model",
        "JING_DESKTOP_NOTIFY": "0",
        "JING_LANDLOCK_SANDBOX": "0",
    })
    if extra_env:
        env.update(extra_env)
    return subprocess.Popen(
        [binary, "--mode", "rpc", "--serve", "--headless"],
        env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )


def main() -> int:
    binary = os.path.abspath(sys.argv[1])
    ModelHandler.workspace = ""
    srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    endpoint = f"http://127.0.0.1:{srv.server_port}/chat/completions"

    try:
        # ========== Scenario 1: request_id slots, non-owner rules, answered_by trace, question ==========
        with tempfile.TemporaryDirectory(prefix="jing-m2-rpc1-") as root:
            ModelHandler.workspace = os.path.join(root, "ws")
            proc = start_jing(binary, root, endpoint)
            sock_path = os.path.join(root, "state", "rpc-server.sock")
            ca = cb = None
            try:
                ca = RpcSockClient(sock_path)
                cb = RpcSockClient(sock_path)
                assert ca.call({"type": "hello", "protocol": "libliui-jing-rpc/2"}).get("ok") is True
                assert cb.call({"type": "hello", "protocol": "libliui-jing-rpc/2"}).get("ok") is True

                # A submits prompt needing shell approval.
                rp = ca.call({"type": "prompt", "text": "need-approval-A"})
                assert rp.get("ok") is True, rp
                ev_appr = cb.wait_event(lambda e: e.get("type") == "approval_request", timeout=10)
                rid = ev_appr.get("request_id", "")
                sid = ev_appr.get("session_id", "")
                assert rid and sid, f"approval_request missing request_id/session_id: {ev_appr}"

                # Non-owner B without request_id MUST be rejected and modal stays pending.
                bad1 = cb.call({"type": "approval", "allow": True})
                assert bad1.get("ok") is False, f"non-owner approval without request_id accepted: {bad1}"
                # Non-owner B with bogus request_id rejected.
                bad2 = cb.call({"type": "approval", "allow": True, "request_id": "no-such-id"})
                assert bad2.get("ok") is False, f"bogus request_id accepted: {bad2}"
                st_pending = cb.call({"type": "get_state"})
                assert st_pending["data"].get("approval_pending") is True, "pending approval was wrongly consumed!"
                assert not os.path.exists(os.path.join(root, "ws", "approved_a.txt")), "command ran before real approval!"

                # Non-owner B WITH real request_id delegates allow -> ok, answered_by recorded and broadcast.
                ok_del = cb.call({"type": "approval", "allow": True, "request_id": rid})
                assert ok_del.get("ok") is True and ok_del["data"].get("request_id") == rid, ok_del
                assert ok_del["data"].get("answered_by"), f"missing answered_by in response: {ok_del}"
                ev_res = cb.wait_event(
                    lambda e: e.get("event") == "approval_resolved" and e.get("request_id") == rid,
                    timeout=5,
                )
                assert ev_res.get("answered_by") == ok_del["data"]["answered_by"] and ev_res.get("delegated") is True, ev_res

                # Wait for A turn to finish and command executed.
                deadline = time.monotonic() + 15
                while time.monotonic() < deadline:
                    st = ca.call({"type": "get_state"})
                    if not st["data"].get("busy", True):
                        break
                    time.sleep(0.05)
                assert os.path.exists(os.path.join(root, "ws", "approved_a.txt")), "approved command did not run"

                # Scenario: question with request_id from non-owner B.
                ca.call({"type": "prompt", "text": "need-question-A"})
                ev_q = cb.wait_event(lambda e: e.get("type") == "question_request", timeout=10)
                qrid = ev_q.get("request_id", "")
                assert qrid, f"question_request missing request_id: {ev_q}"
                q_bad = cb.call({"type": "question", "request_id": "wrong-q", "skipped": False, "selected": "选项甲"})
                assert q_bad.get("ok") is False, q_bad
                q_ok = cb.call({"type": "question", "request_id": qrid, "skipped": False, "selected": "选项甲"})
                assert q_ok.get("ok") is True and q_ok["data"].get("answered_by"), q_ok
                deadline = time.monotonic() + 15
                while time.monotonic() < deadline:
                    st = ca.call({"type": "get_state"})
                    if not st["data"].get("busy", True):
                        break
                    time.sleep(0.05)
                assert not st["data"].get("busy", True), "question turn stuck busy!"

                # SQL ledger trace assertions: answered_by persisted in session events.
                db = sqlite3.connect(f"file:{os.path.join(root, 'state', 'jing.sqlite3')}?mode=ro", uri=True)
                traces = db.execute(
                    "SELECT text FROM events WHERE session_id=? AND title LIKE '%结果留痕%'", (sid,)
                ).fetchall()
                all_trace_text = "\n".join(t[0] for t in traces)
                assert rid in all_trace_text and "answered_by=" in all_trace_text, f"ledger missing answered_by trace: {all_trace_text}"
                q_traces = db.execute(
                    "SELECT text FROM events WHERE session_id=? AND title LIKE '%提问 · 结果留痕%'", (sid,)
                ).fetchall()
                assert any(qrid in t[0] and "answered_by=" in t[0] for t in q_traces), f"question ledger missing trace: {q_traces}"
                db.close()
                print("Scenario 1 PASS: non-owner no-id rejected, delegated answered_by recorded in events + ledger, question request_id ok", flush=True)
            finally:
                for c in (ca, cb):
                    if c:
                        c.close()
                proc.terminate()
                try:
                    proc.wait(timeout=6)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)

        # ========== Scenario 2: TTL timeout (approval + question) punctual refusal ==========
        with tempfile.TemporaryDirectory(prefix="jing-m2-rpc2-") as root:
            ModelHandler.workspace = os.path.join(root, "ws")
            proc = start_jing(binary, root, endpoint, {"JING_MODAL_TTL_MS": "300"})
            sock_path = os.path.join(root, "state", "rpc-server.sock")
            ca = None
            try:
                ca = RpcSockClient(sock_path)
                assert ca.call({"type": "hello", "protocol": "libliui-jing-rpc/2"}).get("ok") is True

                # 2a. Approval TTL timeout (never answered) -> approval_timeout event + command NOT executed + turn finishes.
                rp = ca.call({"type": "prompt", "text": "need-timeout-A"})
                assert rp.get("ok") is True, rp
                t0 = time.monotonic()
                ev_to = ca.wait_event(lambda e: e.get("event") == "approval_timeout", timeout=8)
                elapsed_ms = (time.monotonic() - t0) * 1000.0
                rid_to = ev_to.get("request_id")
                assert 150.0 <= elapsed_ms <= 3000.0, f"timeout not punctual: {elapsed_ms}ms"
                assert ev_to.get("allowed") is False and ev_to.get("answered_by") == "system:timeout", ev_to
                assert ev_to.get("kind") == "approval"

                # Late answer after timeout rejected.
                late = ca.call({"type": "approval", "allow": True, "request_id": rid_to})
                assert late.get("ok") is False, f"late answer after timeout accepted: {late}"

                # Turn completes (tool denied -> model answers timeout-replied), timed-out shell never ran.
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    st = ca.call({"type": "get_state"})
                    if not st["data"].get("busy", True):
                        break
                    time.sleep(0.05)
                assert not st["data"].get("busy", True), "turn stuck busy after approval timeout!"
                assert not os.path.exists(os.path.join(root, "ws", "timeout_cmd.txt")), "timed-out shell command actually executed!"

                # 2b. Question TTL timeout -> approval_timeout kind=question and turn finishes.
                ca.call({"type": "prompt", "text": "need-timeout-Q"})
                ev_tq = ca.wait_event(
                    lambda e: e.get("event") == "approval_timeout" and e.get("kind") == "question",
                    timeout=8,
                )
                assert ev_tq.get("request_id"), ev_tq
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    st = ca.call({"type": "get_state"})
                    if not st["data"].get("busy", True):
                        break
                    time.sleep(0.05)
                assert not st["data"].get("busy", True), "question timeout turn stuck busy!"

                db = sqlite3.connect(f"file:{os.path.join(root, 'state', 'jing.sqlite3')}?mode=ro", uri=True)
                to_rows = db.execute(
                    "SELECT title, text FROM events WHERE title LIKE '%approval_timeout%'"
                ).fetchall()
                assert len(to_rows) >= 2, f"expected approval_timeout rows in events table: {to_rows}"
                db.close()
                print(f"Scenario 2 PASS: TTL approval timeout punctual ({elapsed_ms:.0f}ms), late answer rejected, cmd not run, question timeout ok", flush=True)
            finally:
                if ca:
                    ca.close()
                proc.terminate()
                try:
                    proc.wait(timeout=6)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
    finally:
        srv.shutdown()
        srv.server_close()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
