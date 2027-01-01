#!/usr/bin/env python3
"""M4 end-to-end hard acceptance for SessionRuntime parallel RPC routing.

Hard criteria:
  - 8 sessions run 10s fake-model turns truly in parallel: all complete <= 15s (1.5x window),
    fake model server peak concurrent slow requests == 8;
  - 500 view switches (session.open) during background turns all succeed, 0 background
    turn disturbance, 0 cross-session broadcast/SQL display;
  - SQL replay: bad_pairing == 0, cross_nonce == 0, per-sid usage ledger reconciliation error == 0
    (matched bidirectionally by non-empty request_id), user_version == 5.
"""
from __future__ import annotations

import json
import os
import re
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

MARK_RE = re.compile(r"MARK_[0-9a-f]{32}")
TASK_RE = re.compile(r"task=(TASK_[A-Za-z0-9_]+)")
DUR_RE = re.compile(r"dur=(\d+)")


def safe_content(m: dict) -> str:
    c = m.get("content", "")
    if isinstance(c, str):
        return c
    if isinstance(c, list):
        parts = []
        for p in c:
            if isinstance(p, dict) and isinstance(p.get("text"), str):
                parts.append(p["text"])
            elif isinstance(p, str):
                parts.append(p)
        return " ".join(parts)
    return "" if c is None else str(c)


class ModelHandler(BaseHTTPRequestHandler):
    lock = threading.Lock()
    active_slow = 0
    peak_slow = 0
    task_to_sid: dict[str, str] = {}
    task_to_mark: dict[str, str] = {}
    # request_id -> (sid, prompt_tokens, completion_tokens, total_tokens)
    completed: dict[str, tuple[str, int, int, int]] = {}
    slow_done_mono: dict[str, float] = {}  # sid -> mono timestamp when slow response fully written
    prompt_tokens_base = 0

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            req = json.loads(raw.decode("utf-8"))
        except Exception:
            req = {}
        messages = req.get("messages", []) if isinstance(req, dict) else []
        if not isinstance(messages, list):
            messages = []
        last_user = ""
        for m in reversed(messages):
            if isinstance(m, dict) and m.get("role") == "user":
                last_user = safe_content(m)
                break
        tm = TASK_RE.search(last_user)
        task = tm.group(1) if tm else "TASK_UNKNOWN"
        sid = ModelHandler.task_to_sid.get(task, "")
        mark = ModelHandler.task_to_mark.get(task, "MARK_" + "0" * 32)
        dm = DUR_RE.search(last_user)
        dur_ms = int(dm.group(1)) if dm else 0

        is_slow = "toolpair" not in last_user and dur_ms > 0
        call_id = "call_" + task
        is_tool_first = ("toolpair" in last_user) and not any(
            isinstance(m, dict) and m.get("role") == "tool"
            and m.get("tool_call_id") == call_id
            for m in messages
        )

        if is_slow:
            with ModelHandler.lock:
                ModelHandler.active_slow += 1
                ModelHandler.peak_slow = max(ModelHandler.peak_slow, ModelHandler.active_slow)
            try:
                time.sleep(dur_ms / 1000.0)
            finally:
                with ModelHandler.lock:
                    ModelHandler.active_slow -= 1
            msg = {"role": "assistant", "content": "DONE:" + mark}
            completion_tokens = 20
        elif is_tool_first:
            msg = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": call_id,
                        "type": "function",
                        "function": {"name": "get_goal", "arguments": "{}"},
                    }
                ],
            }
            completion_tokens = 15
        else:
            prefix = "TOOL_DONE:" if "toolpair" in last_user else "DONE:"
            msg = {"role": "assistant", "content": prefix + mark}
            completion_tokens = 20

        # Estimate prompt_tokens from actual request size (per AGENTS.md rule, avoid tiny constant).
        prompt_tokens = max(1, len(raw) // 4)
        total_tokens = prompt_tokens + completion_tokens
        usage = {
            "prompt_tokens": prompt_tokens,
            "completion_tokens": completion_tokens,
            "total_tokens": total_tokens,
        }
        finish_reason = "tool_calls" if is_tool_first else "stop"
        req_id = "req_" + uuid.uuid4().hex
        body = json.dumps(
            {
                "choices": [{"message": msg, "finish_reason": finish_reason, "index": 0}],
                "usage": usage,
            },
            ensure_ascii=False,
        ).encode("utf-8")
        try:
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("X-Request-Id", req_id)
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)
            self.wfile.flush()
        except OSError:
            # BrokenPipe etc. on client cancel: NOT a completed response.
            return
        with ModelHandler.lock:
            ModelHandler.completed[req_id] = (
                sid, prompt_tokens, completion_tokens, total_tokens
            )
            if is_slow and sid:
                ModelHandler.slow_done_mono[sid] = time.monotonic()

    def log_message(self, *args) -> None:
        pass


class RpcSockClient:
    def __init__(self, path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        deadline = time.monotonic() + 15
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
        self.next_id = 1000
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

    def call(self, payload: dict, timeout: float = 20.0) -> dict:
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

    def close(self) -> None:
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


def count_bad_pairing(msgs: list[tuple[str, dict]]) -> int:
    bad = 0
    pending_ids: list[str] = []
    in_tool_group = False
    for role, body in msgs:
        if role == "assistant":
            if in_tool_group:
                bad += 1
                in_tool_group = False
                pending_ids = []
            tcs = body.get("tool_calls")
            if isinstance(tcs, list) and len(tcs) > 0:
                ids = []
                ok_ids = True
                for tc in tcs:
                    if isinstance(tc, dict) and isinstance(tc.get("id"), str):
                        ids.append(tc["id"])
                    else:
                        ok_ids = False
                if not ok_ids or len(set(ids)) != len(ids):
                    bad += 1
                    pending_ids = []
                    in_tool_group = False
                else:
                    pending_ids = list(ids)
                    in_tool_group = True
        elif role == "tool":
            if not in_tool_group or not pending_ids:
                bad += 1
                in_tool_group = False
                pending_ids = []
            else:
                tcid = body.get("tool_call_id")
                if tcid != pending_ids[0]:
                    bad += 1
                pending_ids = pending_ids[1:]
                if not pending_ids:
                    in_tool_group = False
        else:
            if in_tool_group:
                bad += 1
                in_tool_group = False
                pending_ids = []
    if in_tool_group:
        bad += 1
    return bad


def main() -> int:
    binary = os.path.abspath(sys.argv[1])
    srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    srv.daemon_threads = True
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    endpoint = f"http://127.0.0.1:{srv.server_port}/chat/completions"

    try:
        with tempfile.TemporaryDirectory(prefix="jing-m4-par-") as root:
            state = os.path.join(root, "state")
            ws = os.path.join(root, "ws")
            os.makedirs(ws, exist_ok=True)
            env = os.environ.copy()
            env.update({
                "JING_STATE_DIR": state,
                "JING_WORKSPACE": ws,
                "JING_ENDPOINT": endpoint,
                "JING_API_KEY": "m4-key",
                "JING_MODEL": "fake-model",
                "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
                "JING_DESKTOP_NOTIFY": "0",
                "JING_LANDLOCK_SANDBOX": "0",
            })
            proc = subprocess.Popen(
                [binary, "--mode", "rpc", "--serve", "--headless"],
                env=env, stdin=subprocess.DEVNULL,
                stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            sock_path = os.path.join(state, "rpc-server.sock")
            c1 = c2 = None
            try:
                c1 = RpcSockClient(sock_path)
                c2 = RpcSockClient(sock_path)
                assert c1.call({"type": "hello", "protocol": "libliui-jing-rpc/1"}).get("ok") is True
                assert c2.call({"type": "hello", "protocol": "libliui-jing-rpc/1"}).get("ok") is True

                sids = []
                for _ in range(8):
                    rn = c1.call({"type": "session.new"})
                    assert rn.get("ok") is True, rn
                    sids.append(rn["data"]["id"])
                assert len(set(sids)) == 8
                rn_idle = c1.call({"type": "session.new"})
                assert rn_idle.get("ok") is True, rn_idle
                idle_sid = rn_idle["data"]["id"]

                tasks = [f"TASK_{i}_{uuid.uuid4().hex[:8]}" for i in range(8)]
                marks = [f"MARK_{uuid.uuid4().hex}" for _ in range(8)]
                mark_set = set(marks)
                mark_by_sid = dict(zip(sids, marks))
                for i in range(8):
                    ModelHandler.task_to_sid[tasks[i]] = sids[i]
                    ModelHandler.task_to_mark[tasks[i]] = marks[i]

                # Fire 8 parallel 10s turns via explicit session_id (prompts never contain reply MARK_).
                t_first = None
                for i, sid in enumerate(sids):
                    t_send = time.monotonic()
                    if t_first is None:
                        t_first = t_send
                    rp = c1.call({
                        "type": "prompt",
                        "session_id": sid,
                        "text": f"slow task={tasks[i]} dur=10000",
                        "client_msg_id": f"m4-slow-{i}-{uuid.uuid4().hex[:6]}",
                    }, timeout=15.0)
                    assert rp.get("ok") is True, f"prompt {i} failed: {rp}"

                # 500 view switches during the running background turns (C1 owns all 8 slots).
                t_sw0 = time.monotonic()
                view_ok = 0
                for k in range(500):
                    target = sids[k % 8]
                    ro = c1.call({"type": "session.open", "session_id": target}, timeout=15.0)
                    if ro.get("ok") is True:
                        view_ok += 1
                view_switch_ms = (time.monotonic() - t_sw0) * 1000.0

                # Wait until all 8 slow turns completed and observed via C2 broadcast events.
                deadline = time.monotonic() + 20.0
                observed_done = set()
                client_all_done_ms = None
                while time.monotonic() < deadline:
                    with c2.cv:
                        for ev in c2.events:
                            if ev.get("type") == "event" and ev.get("event") == "assistant_message":
                                ev_sid = ev.get("session_id", "")
                                txt = ev.get("text", "") or ""
                                for mk in MARK_RE.findall(txt):
                                    if mk in mark_set and txt.strip() == "DONE:" + mk:
                                        if mark_by_sid.get(ev_sid) == mk:
                                            observed_done.add(ev_sid)
                    if len(observed_done) == 8:
                        client_all_done_ms = (time.monotonic() - t_first) * 1000.0
                        break
                    time.sleep(0.05)

                with ModelHandler.lock:
                    done_times = dict(ModelHandler.slow_done_mono)
                    peak_slow = ModelHandler.peak_slow
                server_all_done_ms = None
                if all(sid in done_times for sid in sids):
                    server_all_done_ms = (max(done_times[sid] for sid in sids) - t_first) * 1000.0

                # Phase 2: tool pairing turns on the same 8 sessions (tool_calls -> role=tool).
                for i, sid in enumerate(sids):
                    rt = c1.call({
                        "type": "prompt",
                        "session_id": sid,
                        "text": f"toolpair task={tasks[i]}",
                        "client_msg_id": f"m4-tool-{i}-{uuid.uuid4().hex[:6]}",
                    }, timeout=15.0)
                    assert rt.get("ok") is True, f"tool prompt {i} failed: {rt}"

                # Wait for 8 TOOL_DONE assistant_message broadcasts on C2 and turns settled.
                tool_done_seen = set()
                t_td0 = time.monotonic()
                t_tool_deadline = t_td0 + 20.0
                while time.monotonic() < t_tool_deadline:
                    with c2.cv:
                        for ev in c2.events:
                            if ev.get("type") == "event" and ev.get("event") == "assistant_message":
                                ev_sid = ev.get("session_id", "")
                                txt = ev.get("text", "") or ""
                                for mk in MARK_RE.findall(txt):
                                    if txt.strip() == "TOOL_DONE:" + mk and mark_by_sid.get(ev_sid) == mk:
                                        tool_done_seen.add(ev_sid)
                    if len(tool_done_seen) == 8:
                        break
                    time.sleep(0.05)
                # Give slots a moment to finish history persistence after final broadcast.
                t_settle = time.monotonic() + 5.0
                while time.monotonic() < t_settle:
                    all_idle = True
                    for sid in sids:
                        gs = c1.call({"type": "get_state", "session_id": sid}, timeout=5.0)
                        if gs.get("data", {}).get("busy") is not False:
                            all_idle = False
                            break
                    if all_idle and len(tool_done_seen) == 8:
                        time.sleep(0.3)
                        break
                    time.sleep(0.1)

                # Graceful stop via SIGTERM to our own child process so run_rpc_mode cleanup runs.
                proc.terminate()
                proc.wait(timeout=20)

                db_path = os.path.join(state, "jing.sqlite3")
                db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
                user_version = db.execute("PRAGMA user_version;").fetchone()[0]

                bad_pairing = 0
                cross_nonce = 0
                per_sid_msgs: dict[str, list] = {}
                for s_id, msg_seq, role, cj in db.execute(
                    "SELECT session_id, msg_seq, role, content_json FROM session_messages "
                    "WHERE is_barrier = 0 ORDER BY session_id, msg_seq"
                ):
                    per_sid_msgs.setdefault(s_id, []).append((s_id, msg_seq, role, cj))
                for s_id, items in per_sid_msgs.items():
                    expected_mk = mark_by_sid.get(s_id)
                    model_seq = []
                    for _sid, _seq, role, cj in items:
                        for found in MARK_RE.findall(cj):
                            if not expected_mk or found != expected_mk:
                                cross_nonce += 1
                        if role in ("assistant", "tool"):
                            try:
                                body = json.loads(cj)
                            except Exception:
                                body = {}
                            model_seq.append((role, body if isinstance(body, dict) else {}))
                    bad_pairing += count_bad_pairing(model_seq)

                for s_id, hist_raw in db.execute("SELECT session_id, history FROM session_state"):
                    for found in MARK_RE.findall(hist_raw):
                        if mark_by_sid.get(s_id) != found:
                            cross_nonce += 1

                for s_id, text in db.execute("SELECT session_id, text FROM events WHERE session_id != ''"):
                    for found in MARK_RE.findall(text or ""):
                        if mark_by_sid.get(s_id) != found:
                            cross_nonce += 1

                # usage_ledger bidirectional reconciliation by non-empty request_id.
                empty_sid_ledger = db.execute(
                    "SELECT COUNT(*) FROM usage_ledger WHERE session_id = ''"
                ).fetchone()[0]
                ledger_pos_rows = db.execute(
                    "SELECT session_id, request_id, prompt_tokens, completion_tokens, total_tokens "
                    "FROM usage_ledger WHERE total_tokens > 0"
                ).fetchall()
                sql_by_req: dict[str, tuple] = {}
                ledger_err_detail = []
                for s_id, rid, pt, ct, tt in ledger_pos_rows:
                    if not rid:
                        ledger_err_detail.append("empty_request_id")
                        continue
                    if rid in sql_by_req:
                        ledger_err_detail.append(f"dup_request_id:{rid}")
                    sql_by_req[rid] = (s_id, pt, ct, tt)
                with ModelHandler.lock:
                    srv_completed = dict(ModelHandler.completed)
                only_in_sql = set(sql_by_req) - set(srv_completed)
                only_in_srv = set(srv_completed) - set(sql_by_req)
                mismatched = sum(
                    1 for rid in (set(sql_by_req) & set(srv_completed))
                    if tuple(sql_by_req[rid]) != tuple(srv_completed[rid])
                )
                ledger_err = (
                    len(only_in_sql) + len(only_in_srv) + mismatched +
                    (1 if empty_sid_ledger else 0)
                )

                broadcast_cross = 0
                with c2.cv:
                    for ev in c2.events:
                        if not isinstance(ev, dict):
                            continue
                        ev_sid = ev.get("session_id", "")
                        txt = ev.get("text", "") or ""
                        if not isinstance(txt, str):
                            continue
                        for found in MARK_RE.findall(txt):
                            if nonce_or_mark_in(found, mark_set) and mark_by_sid.get(ev_sid) != found:
                                broadcast_cross += 1
                db.close()

                result = {
                    "server_wall_ms": round(server_all_done_ms, 1) if server_all_done_ms is not None else None,
                    "client_wall_ms": round(client_all_done_ms, 1) if client_all_done_ms is not None else None,
                    "peak_models": peak_slow,
                    "view_switches": 500,
                    "view_ok": view_ok,
                    "view_switch_ms": round(view_switch_ms, 1),
                    "bad_pairing": bad_pairing,
                    "cross_nonce": cross_nonce,
                    "ledger_err": ledger_err,
                    "ledger_only_sql": len(only_in_sql),
                    "ledger_only_srv": len(only_in_srv),
                    "ledger_mismatch": mismatched,
                    "ledger_rows_pos": len(ledger_pos_rows),
                    "srv_completed": len(srv_completed),
                    "empty_sid_ledger": empty_sid_ledger,
                    "broadcast_cross": broadcast_cross,
                    "user_version": user_version,
                    "tool_done_count": len(tool_done_seen),
                }
                print("M4_RPC_RESULT " + json.dumps(result, ensure_ascii=False), flush=True)
                if ledger_err != 0:
                    print("ledger_err_detail sample:", ledger_err_detail[:5],
                          "only_sql:", list(only_in_sql)[:3], "only_srv:", list(only_in_srv)[:3],
                          file=sys.stderr, flush=True)
                    for rid in list(only_in_sql)[:3]:
                        print("  sql row:", rid, sql_by_req[rid], file=sys.stderr, flush=True)
                    for rid in list(only_in_srv)[:3]:
                        print("  srv row:", rid, srv_completed[rid], file=sys.stderr, flush=True)

                assert result["server_wall_ms"] is not None and result["server_wall_ms"] <= 15000.0, result
                assert result["client_wall_ms"] is not None and result["client_wall_ms"] <= 15000.0, result
                assert peak_slow == 8, result
                assert view_ok == 500, result
                assert len(tool_done_seen) == 8, result
                assert bad_pairing == 0, result
                assert cross_nonce == 0, result
                assert broadcast_cross == 0, result
                assert ledger_err == 0, result
                assert user_version == 5, result
                return 0
            finally:
                if c1 is not None:
                    c1.close()
                if c2 is not None:
                    c2.close()
                if proc.poll() is None:
                    proc.kill()
                    proc.wait(timeout=10)
    finally:
        srv.shutdown()
        srv.server_close()


def nonce_or_mark_in(found: str, s: set) -> bool:
    return found in s


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except Exception as exc:
        print(f"M4 parallel runtime test failed: {exc}", file=sys.stderr, flush=True)
        raise
