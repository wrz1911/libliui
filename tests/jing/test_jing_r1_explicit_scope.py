#!/usr/bin/env python3
"""R1 acceptance: per-connection viewing_sid isolation, explicit-source fork without view hijack,
settings.set explicit sid (no cross-write), session-level workspace_root KV (shell cwd & restart restore),
and fs_write/fs_edit optimistic concurrency (expected_hash / expected_mtime_ns CAS)."""

from __future__ import annotations

import json
import os
import shutil
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import uuid
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

NL = chr(10)
PROTO = "libliui-jing-rpc/2"


def sse_tool(call_id: str, name: str, args: dict) -> list:
    return [
        {"choices": [{"delta": {"tool_calls": [{"index": 0, "id": call_id, "type": "function", "function": {"name": name, "arguments": json.dumps(args, ensure_ascii=False)}}]}, "index": 0}]},
        {"choices": [{"delta": {}, "finish_reason": "tool_calls", "index": 0}]},
    ]


def sse_text(text: str) -> list:
    return [
        {"choices": [{"delta": {"content": text}, "index": 0}]},
        {"choices": [{"delta": {}, "finish_reason": "stop", "index": 0}]},
    ]


class ModelState:
    def __init__(self, cas_file: str):
        self.cas_file = cas_file
        self.lock = threading.Lock()

    def plan(self, messages: list) -> list:
        # Find last user text and tool messages after it:
        last_user_idx = -1
        last_user_text = ""
        for i, m in enumerate(messages):
            if isinstance(m, dict) and m.get("role") == "user":
                last_user_idx = i
                last_user_text = str(m.get("content", ""))
        tail_tools = [m for m in messages[last_user_idx + 1:] if isinstance(m, dict) and m.get("role") == "tool"]

        if last_user_text.startswith("USER_"):
            # Plain short reply (no user nonce echo).
            return sse_text("ASSISTANT_REPLY_DONE")

        if last_user_text == "run_pwd":
            if not tail_tools:
                return sse_tool("call_pwd_1", "shell", {"command": "pwd"})
            return sse_text("PWD_TURN_DONE")

        if last_user_text == "cas_write_test":
            open_res = None
            stale_res = None
            fresh_res = None
            for m in tail_tools:
                tcid = str(m.get("tool_call_id", ""))
                c = str(m.get("content", ""))
                if tcid == "call_fopen_1":
                    open_res = c
                elif tcid == "call_fwrite_stale":
                    stale_res = c
                elif tcid == "call_fwrite_fresh":
                    fresh_res = c
            if open_res is None:
                return sse_tool("call_fopen_1", "fs_open", {"path": self.cas_file, "write": True})
            if stale_res is None:
                h1 = json.loads(open_res).get("hash", "")
                with open(self.cas_file, "w", encoding="utf-8") as f:
                    f.write("MODIFIED_BY_OTHER_PROCESS")
                return sse_tool("call_fwrite_stale", "fs_write", {
                    "handle": json.loads(open_res)["handle"],
                    "offset": 0, "data": "STALE_OVERWRITE_BAD", "expected_hash": h1,
                })
            if fresh_res is None:
                assert "file_changed_since_read" in stale_res, f"expected CAS conflict, got {stale_res}"
                conflict = json.loads(stale_res)
                handle = json.loads(open_res)["handle"]
                return sse_tool("call_fwrite_fresh", "fs_write", {
                    "handle": handle,
                    "offset": 0, "data": "FRESH_OK",
                    "expected_hash": conflict.get("current_hash", ""),
                })
            if "file_changed_since_read" in fresh_res or "failed" in fresh_res or "失败" in fresh_res:
                return sse_text("CAS_RETRY_FAILED_STILL_CONFLICT")
            return sse_text("CAS_RETRY_SUCCEEDED_OK")

        if last_user_text == "cas_edit_test":
            eres = [m for m in tail_tools if str(m.get("tool_call_id", "")).startswith("call_ef_")]
            if not eres:
                return sse_tool("call_ef_1", "fs_edit", {
                    "path": self.cas_file, "old_string": "FRESH_OK", "new_string": "EDITED_BAD", "expected_mtime_ns": 1,
                })
            c0 = str(eres[0].get("content", ""))
            if "file_changed_since_read" not in c0:
                return sse_text("CAS_EDIT_SHOULD_HAVE_CONFLICTED")
            return sse_text("CAS_EDIT_CONFLICT_REJECTED_OK")

        return sse_text("GENERIC_OK")


class ModelHandler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        body = json.loads(self.rfile.read(length).decode("utf-8"))
        events = self.server.model_state.plan(body.get("messages", []))
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        try:
            for ev in events:
                self.wfile.write(("data: " + json.dumps(ev, ensure_ascii=False) + NL + NL).encode("utf-8"))
                self.wfile.flush()
            self.wfile.write(("data: [DONE]" + NL + NL).encode("utf-8"))
            self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError):
            pass

    def log_message(self, *a):
        pass


class RpcClient:
    def __init__(self, path: str):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(5.0)
        deadline = time.monotonic() + 10.0
        while True:
            try:
                self.sock.connect(path)
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.05)
        self.sock.settimeout(None)
        self.f = self.sock.makefile("rb")
        self.resp = {}
        self.cv = threading.Condition()
        self.next_id = 0
        self.alive = True
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self):
        for line in self.f:
            try:
                obj = json.loads(line.decode("utf-8"))
            except Exception:
                continue
            if obj.get("type") == "approval_request":
                rid = obj.get("request_id", "")
                try:
                    self.send_raw({"type": "approval", "request_id": rid, "allow": True})
                except Exception:
                    pass
                continue
            with self.cv:
                if obj.get("type") == "response" and isinstance(obj.get("id"), int):
                    self.resp[obj["id"]] = obj
                self.cv.notify_all()
        with self.cv:
            self.alive = False
            self.cv.notify_all()

    def send_raw(self, msg: dict):
        data = (json.dumps(msg, ensure_ascii=False) + NL).encode("utf-8")
        with self.cv:
            self.sock.sendall(data)

    def call(self, payload: dict, timeout: float = 15.0) -> dict:
        with self.cv:
            self.next_id += 1
            cid = self.next_id
            self.send_raw(dict(payload, id=cid))
            deadline = time.monotonic() + timeout
            while cid not in self.resp:
                if not self.alive:
                    raise RuntimeError("rpc socket closed")
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError(f"rpc timeout for {payload.get('type')}")
                self.cv.wait(min(rem, 0.2))
            return self.resp.pop(cid)

    def close(self):
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


def entries_for(cl: RpcClient, sid: str) -> list:
    r = cl.call({"type": "session.entries", "session_id": sid, "limit": 2000})
    assert r.get("ok") is True, r
    return r["data"]["entries"]


def max_seq(cl: RpcClient, sid: str) -> int:
    ents = entries_for(cl, sid)
    return max((int(e.get('seq', 0)) for e in ents), default=0)


def wait_turn_done(cl: RpcClient, sid: str, marker: str, baseline_seq: int, timeout: float = 15.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        st = cl.call({'type': 'get_state', 'session_id': sid})
        busy = st.get('data', {}).get('busy', True)
        ents = entries_for(cl, sid)
        new_ents = [e for e in ents if int(e.get('seq', 0)) > baseline_seq]
        has_final = any(e.get('kind') == 'assistant' and marker in str(e.get('text', '')) for e in new_ents)
        if not busy and has_final:
            return ents
        time.sleep(0.1)
    raise AssertionError(f'turn did not finish for {sid} marker={marker}: {entries_for(cl, sid)}')


def start_server(binary: str, state_dir: str, ws_dir: str, endpoint: str) -> subprocess.Popen:
    env = dict(os.environ)
    for k in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "XAUTHORITY"):
        env.pop(k, None)
    env.update({
        "JING_ENDPOINT": endpoint,
        "JING_API_KEY": "test-key",
        "JING_MODEL": "fake-model",
        "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
        "JING_STATE_DIR": state_dir,
        "JING_WORKSPACE": ws_dir,
        "JING_DESKTOP_NOTIFY": "0",
        "JING_LANDLOCK_SANDBOX": "0",
    })
    proc = subprocess.Popen(
        [binary, "--mode", "rpc", "--serve", "--headless"],
        env=env, stdin=subprocess.DEVNULL,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE,
    )
    sock = os.path.join(state_dir, "rpc-server.sock")
    deadline = time.monotonic() + 10.0
    while time.monotonic() < deadline and not os.path.exists(sock):
        if proc.poll() is not None:
            out, err = proc.communicate(timeout=5)
            raise RuntimeError(f"server exited early: {err.decode('utf-8', 'replace')[-2000:]}")
        time.sleep(0.05)
    assert os.path.exists(sock), "rpc socket not created"
    return proc


def stop_server(proc: subprocess.Popen):
    if proc.poll() is None:
        proc.terminate()
        try:
            proc.wait(timeout=6)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)
    try:
        proc.communicate(timeout=3)
    except Exception:
        pass


def session_list_current(cl: RpcClient) -> str:
    r = cl.call({"type": "session.list"})
    assert r.get("ok") is True, r
    return r["data"]["current"]


def session_title(cl: RpcClient, sid: str) -> str:
    r = cl.call({"type": "session.list"})
    for s in r["data"]["sessions"]:
        if s["id"] == sid:
            return s["title"]
    return ""


def main() -> int:
    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="jing-r1-scope-") as tmp:
        state_dir = os.path.join(tmp, "state")
        ws_dir = os.path.join(tmp, "ws_default")
        ws_b = os.path.join(tmp, "ws_session_b")
        os.makedirs(state_dir, exist_ok=True)
        os.makedirs(ws_dir, exist_ok=True)
        os.makedirs(ws_b, exist_ok=True)
        ws_b_real = os.path.realpath(ws_b)
        cas_file = os.path.join(tmp, "cas_target.txt")
        with open(cas_file, "w", encoding="utf-8") as f:
            f.write("initial content")

        model_state = ModelState(cas_file)
        srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
        srv.model_state = model_state
        threading.Thread(target=srv.serve_forever, daemon=True).start()
        endpoint = f"http://127.0.0.1:{srv.server_port}/chat/completions"
        db_path = os.path.join(state_dir, "jing.sqlite3")

        proc = start_server(binary, state_dir, ws_dir, endpoint)
        clients = []
        try:
            ca = RpcClient(os.path.join(state_dir, "rpc-server.sock"))
            cb = RpcClient(os.path.join(state_dir, "rpc-server.sock"))
            clients.extend([ca, cb])
            ha = ca.call({"type": "hello", "protocol": PROTO})
            hb = cb.call({"type": "hello", "protocol": PROTO})
            assert ha.get("ok") is True and hb.get("ok") is True, (ha, hb)
            assert ha["data"]["protocol"] == PROTO

            # Legacy /1 protocol string explicitly carried in a command must be rejected:
            raw = RpcClient(os.path.join(state_dir, "rpc-server.sock"))
            clients.append(raw)
            old_cmd = raw.call({"type": "prompt", "text": "hi", "protocol": "libliui-jing-rpc/1"})
            assert old_cmd.get("ok") is False and old_cmd.get("code") == "protocol_mismatch", old_cmd
            raw.close()

            host_cur0 = session_list_current(ca)
            ra = ca.call({"type": "session.new"})
            rb = cb.call({"type": "session.new"})
            sid_a = ra["data"]["id"]
            sid_b = rb["data"]["id"]
            assert ra.get("ok") and rb.get("ok") and sid_a != sid_b
            assert session_list_current(ca) == host_cur0, "self session.new must not change shared current_id_"

            assert ca.call({"type": "get_state"})["data"]["session_id"] == sid_a
            assert cb.call({"type": "get_state"})["data"]["session_id"] == sid_b

            # Turn in A and B with distinct user texts (never echoed into assistant reply):
            base_a0 = max_seq(ca, sid_a)
            base_b0 = max_seq(cb, sid_b)
            ca.call({"type": "prompt", "text": "USER_A_ONLY_ALPHA", "session_id": sid_a})
            cb.call({"type": "prompt", "text": "USER_B_ONLY_BETA", "session_id": sid_b})
            wait_turn_done(ca, sid_a, "ASSISTANT_REPLY_DONE", base_a0)
            wait_turn_done(cb, sid_b, "ASSISTANT_REPLY_DONE", base_b0)

            ea = entries_for(ca, sid_a)
            a_user_seq = next(e["seq"] for e in ea if e.get("kind") == "user" and e.get("text") == "USER_A_ONLY_ALPHA")

            # 1. Cross-connection TOCTOU stress: cb switches host_ui view back and forth A<->B while ca reads without session_id.
            stop_stress = threading.Event()
            stress_errors = []

            def stress_host_switcher():
                try:
                    while not stop_stress.is_set():
                        cb.call({"type": "session.open", "session_id": sid_b, "target": "host_ui"})
                        cb.call({"type": "session.open", "session_id": sid_a, "target": "host_ui"})
                except Exception as ex:
                    stress_errors.append(ex)
                    stop_stress.set()

            th = threading.Thread(target=stress_host_switcher, daemon=True)
            th.start()
            try:
                for _ in range(100):
                    r = ca.call({"type": "session.entries", "limit": 500})
                    assert r.get("ok") and r["data"]["session_id"] == sid_a, f"ca view leaked: {r['data']['session_id']} != {sid_a}"
                    texts = [e.get("text", "") for e in r["data"]["entries"] if e.get("kind") == "user"]
                    assert "USER_A_ONLY_ALPHA" in texts and "USER_B_ONLY_BETA" not in texts, f"entries mixed: {texts}"
            finally:
                stop_stress.set()
                th.join(timeout=5)
            assert not stress_errors, f"stress switcher failed: {stress_errors}"
            assert session_list_current(ca) == sid_a or session_list_current(ca) in (sid_a, sid_b), "host current sanity"

            # Reset shared host view to B so we can prove fork does not hijack host current_id_:
            r_sh = cb.call({"type": "session.open", "session_id": sid_b, "target": "host_ui"})
            assert r_sh.get("ok")
            shared_before_fork = session_list_current(ca)
            assert shared_before_fork == sid_b

            # 2. Explicit source fork with default open=false:
            rf = ca.call({"type": "session.fork", "source_session_id": sid_a})
            assert rf.get("ok") and rf["data"]["source_session_id"] == sid_a, rf
            fork_full_id = rf["data"]["id"]
            assert fork_full_id != sid_a
            ef = entries_for(ca, fork_full_id)
            assert any(e.get("kind") == "user" and e.get("text") == "USER_A_ONLY_ALPHA" for e in ef), ef
            assert ca.call({"type": "get_state"})["data"]["session_id"] == sid_a, "fork default must not change caller viewing_sid"
            assert session_list_current(ca) == sid_b, "fork default must not change shared current_id_"

            # fork_from with explicit source and entry_seq (prefill holds selected user text; selected not copied):
            rff = ca.call({"type": "session.fork_from", "source_session_id": sid_a, "entry_seq": a_user_seq})
            assert rff.get("ok") and rff["data"]["prefill"] == "USER_A_ONLY_ALPHA", rff
            fork_from_id = rff["data"]["id"]
            eff_from = entries_for(ca, fork_from_id)
            assert not any(e.get("kind") == "user" and e.get("text") == "USER_A_ONLY_ALPHA" for e in eff_from), eff_from
            assert session_list_current(ca) == sid_b

            # open=true with default target=self switches only caller's own view:
            rfo = ca.call({"type": "session.fork_from", "source_session_id": sid_a, "entry_seq": a_user_seq, "open": True})
            assert rfo.get("ok"), rfo
            open_branch_id = rfo["data"]["id"]
            assert ca.call({"type": "get_state"})["data"]["session_id"] == open_branch_id
            assert session_list_current(ca) == sid_b, "open:true target=self must not change shared host view"

            # Restore ca to sid_a for subsequent checks:
            ca.call({"type": "session.open", "session_id": sid_a})
            assert ca.call({"type": "get_state"})["data"]["session_id"] == sid_a

            # 3. settings.set explicit session_id writes ONLY that session row:
            rs = ca.call({"type": "settings.set", "session_id": sid_b, "permission_mode": "full_access", "model": "deepseek-chat", "workspace_root": ws_b})
            assert rs.get("ok") and rs["data"]["session_id"] == sid_b and rs["data"]["permission_mode"] == "full_access", rs
            assert rs["data"]["model"] == "deepseek-chat", rs
            con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
            row_b = con.execute("SELECT model, permission_mode FROM session_settings WHERE session_id=?", (sid_b,)).fetchone()
            row_a = con.execute("SELECT model, permission_mode FROM session_settings WHERE session_id=?", (sid_a,)).fetchone()
            kv_b = con.execute("SELECT value FROM app_settings WHERE key=?", ("workspace_root:" + sid_b,)).fetchone()
            kv_a = con.execute("SELECT value FROM app_settings WHERE key=?", ("workspace_root:" + sid_a,)).fetchone()
            con.close()
            assert row_b and row_b[0] == "deepseek-chat" and row_b[1] == "full_access", row_b
            assert row_a is None or row_a[0] != "deepseek-chat", f"session A settings polluted: {row_a}"
            assert kv_b and os.path.realpath(kv_b[0]) == ws_b_real, kv_b
            assert kv_a is None, kv_a

            # Already-created slot B: shell pwd runs in ws_b:
            base_b_pwd = max_seq(ca, sid_b)
            ca.call({"type": "prompt", "session_id": sid_b, "text": "run_pwd"})
            eb = wait_turn_done(ca, sid_b, "PWD_TURN_DONE", base_b_pwd)
            tool_texts = [str(e.get("text", "")) for e in eb if e.get("kind") == "tool"]
            assert any(ws_b_real in t for t in tool_texts), f"slot B shell cwd not ws_b: all_entries={[(e.get('kind'), str(e.get('text',''))[:120]) for e in eb]} storereq_b={entries_for(ca, sid_b)[-8:]}"

            # 4. Restart server -> SessionRuntimeManager idle/new slot factory reads workspace_root:<sid> from KV:
            for c in (ca, cb):
                c.close()
            clients.clear()
            stop_server(proc)
            proc = None

            proc = start_server(binary, state_dir, ws_dir, endpoint)
            ca2 = RpcClient(os.path.join(state_dir, "rpc-server.sock"))
            clients.append(ca2)
            assert ca2.call({"type": "hello", "protocol": PROTO}).get("ok") is True
            # Make B current via self open on a fresh connection (fresh slot not yet built in new process):
            ro2 = ca2.call({"type": "session.open", "session_id": sid_b})
            assert ro2.get("ok")
            # Turn in B on fresh process (fresh slot built by settings_factory reading workspace_root:<sid>):
            base_restart_seq = max_seq(ca2, sid_b)
            ca2.call({"type": "prompt", "session_id": sid_b, "text": "run_pwd"})
            deadline = time.monotonic() + 15.0
            ok_pwd_restart = False
            while time.monotonic() < deadline:
                ents = [e for e in entries_for(ca2, sid_b) if int(e.get("seq", 0)) > base_restart_seq]
                st = ca2.call({"type": "get_state", "session_id": sid_b})["data"]
                tts = [str(e.get("text", "")) for e in ents if e.get("kind") == "tool" and ws_b_real in str(e.get("text", ""))]
                if tts and not st.get("busy") and any("PWD_TURN_DONE" in str(e.get("text", "")) for e in ents):
                    ok_pwd_restart = True
                    break
                time.sleep(0.15)
            assert ok_pwd_restart, "fresh slot after restart did not use session workspace_root"

            # 5. fs_write optimistic CAS end-to-end (fs_open -> external modify -> stale write rejected -> fresh retry ok):
            cur_cas = ca2.call({"type": "get_state"})["data"]["session_id"]
            base_cas_seq = max_seq(ca2, cur_cas)
            rcas = ca2.call({"type": "prompt", "text": "cas_write_test"})
            assert rcas.get("ok"), rcas
            # Read entries on ca2's current view sid (sid_b) for cas messages:
            deadline = time.monotonic() + 20.0
            cas_ok = False
            last_texts = []
            while time.monotonic() < deadline:
                ents = [e for e in entries_for(ca2, cur_cas) if int(e.get("seq", 0)) > base_cas_seq]
                last_texts = [str(e.get("text", "")) for e in ents]
                st = ca2.call({"type": "get_state", "session_id": cur_cas})["data"]
                if not st.get("busy") and any("CAS_RETRY_SUCCEEDED_OK" in t for t in last_texts):
                    cas_ok = True
                    break
                if any("CAS_RETRY_FAILED_STILL_CONFLICT" in t for t in last_texts):
                    break
                time.sleep(0.15)
            assert cas_ok, f"CAS flow did not reach expected success marker: {last_texts[-8:]}"
            with open(cas_file, encoding="utf-8") as f:
                final_content = f.read()
            assert final_content.startswith("FRESH_OK") and "STALE_OVERWRITE_BAD" not in final_content and "MODIFIED_BY_OTHER_PROCESS" not in final_content[:8], (
                f"file CAS result unexpected: {final_content!r}"
            )

            # Also verify fs_edit expected_mtime_ns CAS reject without touching file:
            base_edit_seq = max_seq(ca2, cur_cas)
            rce = ca2.call({"type": "prompt", "text": "cas_edit_test", "session_id": cur_cas})
            assert rce.get("ok"), rce
            deadline = time.monotonic() + 15.0
            edit_cas_ok = False
            while time.monotonic() < deadline:
                ents = [e for e in entries_for(ca2, cur_cas) if int(e.get("seq", 0)) > base_edit_seq]
                st = ca2.call({"type": "get_state", "session_id": cur_cas})["data"]
                if not st.get("busy") and any("CAS_EDIT_CONFLICT_REJECTED_OK" in str(e.get("text", "")) for e in ents):
                    edit_cas_ok = True
                    break
                if any("CAS_EDIT_SHOULD_HAVE_CONFLICTED" in str(e.get("text", "")) for e in ents):
                    break
                time.sleep(0.15)
            assert edit_cas_ok, "fs_edit expected_mtime_ns CAS did not reject stale edit"
            with open(cas_file, encoding="utf-8") as f:
                after_edit_cas = f.read()
            assert "EDITED_BAD" not in after_edit_cas, after_edit_cas

            print("R1_SCOPE_RESULT " + json.dumps({
                "protocol": PROTO,
                "toctou_reads_100_zero_leak_under_host_switch": True,
                "fork_default_no_view_hijack": True,
                "fork_from_checkpoint_prefill_ok": True,
                "settings_set_explicit_sid_zero_cross_write": True,
                "workspace_root_slot_cwd_live_and_restart_restore": True,
                "fs_write_cas_reject_and_retry_ok": True,
                "fs_edit_expected_mtime_cas_ok": True,
                "schema_version": sqlite3.connect(f"file:{db_path}?mode=ro", uri=True).execute("PRAGMA user_version").fetchone()[0],
            }, ensure_ascii=False), flush=True)
            srv.shutdown()
            srv.server_close()
            return 0
        except Exception:
            import traceback
            traceback.print_exc()
            # Dump server stderr on failure for diagnosis:
            return 1
        finally:
            for c in clients:
                c.close()
            if proc is not None:
                stop_server(proc)
            srv.shutdown()
            srv.server_close()


if __name__ == "__main__":
    raise SystemExit(main())
