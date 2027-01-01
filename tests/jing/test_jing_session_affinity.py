#!/usr/bin/env python3
"""R2 会话隔离与异步归属绑定端到端测试（无头 RPC + 本地假 OpenAI 服务）。

覆盖审计 R2 验收标准：
1. CC-01：客户端 A 回合慢执行时客户端 B 排队发消息，随后锁移交/回合结束窗口内 B 尝试切到会话 S_B；
   最终 B 的排队消息必须只写入归属会话 S_A（events），S_B 零污染。
2. CC-02：会话 A 启动后台 shell job（observe_ms 短观察窗转后台），切到新会话 B 后该 job 才输出并完成；
   B 的 events 与模型 history 零后台输出/完成污染，A 的 events 收到归属的后台完成记录。
3. CC-03：A 的短延时定时器在切到 B 并设置 B 自身定时器后到期触发；session_timers:<B> 字节级不变，
   A 的触发记录写入 A 的 events 而不写入 B 的 events。
"""

from __future__ import annotations

import ctypes
import json
import os
import queue
import shutil
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

_LIBZ = ctypes.CDLL("libzstd.so.1")
_LIBZ.ZSTD_getFrameContentSize.restype = ctypes.c_ulonglong
_LIBZ.ZSTD_getFrameContentSize.argtypes = [ctypes.c_void_p, ctypes.c_size_t]
_LIBZ.ZSTD_decompress.restype = ctypes.c_size_t
_LIBZ.ZSTD_decompress.argtypes = [ctypes.c_void_p, ctypes.c_size_t, ctypes.c_void_p, ctypes.c_size_t]
_LIBZ.ZSTD_isError.restype = ctypes.c_uint
_LIBZ.ZSTD_isError.argtypes = [ctypes.c_size_t]


def decode_history_blob(blob: bytes) -> list:
    if blob[:3] == b"JZ2":
        raw = blob[3:]
        sz = _LIBZ.ZSTD_getFrameContentSize(raw, len(raw))
        cap = sz if sz < (1 << 62) else 64 * 1024 * 1024
        buf = ctypes.create_string_buffer(cap)
        n = _LIBZ.ZSTD_decompress(buf, cap, raw, len(raw))
        assert not _LIBZ.ZSTD_isError(n), "zstd decompress failed"
        return json.loads(buf.raw[:n].decode("utf-8"))
    if blob[:3] == b"JZL":
        return json.loads(zlib.decompress(blob[3:]).decode("utf-8"))
    return json.loads(blob.decode("utf-8"))


def strict_pairing(messages: list) -> str:
    i, n = 0, len(messages)
    while i < n:
        m = messages[i]
        if not isinstance(m, dict) or not isinstance(m.get("role"), str):
            return f"non-object/bad-role at {i}"
        role = m["role"]
        if role == "tool":
            return f"orphan tool at {i}"
        if role == "assistant" and m.get("tool_calls"):
            ids = []
            for tc in m["tool_calls"]:
                if not isinstance(tc, dict) or not tc.get("id"):
                    return f"bad tool_call id at {i}"
                ids.append(tc["id"])
            if len(ids) != len(set(ids)):
                return f"duplicate id in assistant at {i}"
            i += 1
            tids = []
            while i < n and isinstance(messages[i], dict) and messages[i].get("role") == "tool":
                tids.append(messages[i].get("tool_call_id"))
                i += 1
            if sorted(ids) != sorted(tids):
                return f"pair mismatch after {i}: expected {ids}, got {tids}"
            continue
        i += 1
    return ""


def tool_call(tid: str, name: str, args: dict) -> dict:
    return {
        "id": tid, "type": "function",
        "function": {"name": name, "arguments": json.dumps(args, ensure_ascii=False)},
    }


class Handler(BaseHTTPRequestHandler):
    lock = threading.Lock()
    pairing_violations: list[str] = []

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(length).decode("utf-8"))
        msgs = req.get("messages", [])
        err = strict_pairing(msgs)
        if err:
            with Handler.lock:
                Handler.pairing_violations.append(err)
            body = json.dumps({"error": {"message": "PAIR_400: " + err}}).encode()
            self.send_response(400)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)
            return

        conv = [m for m in msgs if m.get("role") != "system"]
        last = conv[-1] if conv else {}
        last_role = last.get("role")
        last_content = str(last.get("content", ""))

        # 找最近一条真实 user 消息（用于路由意图）
        last_user_text = ""
        for m in reversed(conv):
            if m.get("role") == "user":
                last_user_text = str(m.get("content", ""))
                break

        message = {"role": "assistant", "content": ""}
        tail_tools = []
        for m in reversed(conv):
            if m.get("role") == "user":
                break
            if m.get("role") == "tool":
                tail_tools.append(m)
        has_tool_since_user = len(tail_tools) > 0

        if "Q_A_SLOW_START" in last_user_text and last_role == "user" and not has_tool_since_user:
            time.sleep(1.2)
            message["content"] = "A慢回合完成"
        elif "Q_A_SLOW_START" in last_user_text and last_role == "tool":
            message["content"] = "A慢回合完成"
        elif "Q_B_QUEUED_AFFINITY" in last_user_text:
            if last_role == "user":
                message["content"] = "B排队消息已在归属会话执行"
            else:
                message["content"] = "B排队消息已在归属会话执行"
        elif "JOB_BG_AFFINITY" in last_user_text:
            # 当前会话（最新 user 后）是否已发过 call_job_bg_a 的 tool 结果
            already_called = any(m.get("tool_call_id") == "call_job_bg_a" for m in tail_tools)
            if last_role == "user" and not already_called:
                message["tool_calls"] = [tool_call("call_job_bg_a", "shell", {
                    "command": "sleep 1.1; printf R2_BG_SENTINEL_TEXT", "observe_ms": 80,
                })]
                message["finish_reason"] = "tool_calls"
            else:
                message["content"] = "后台任务已启动"
        elif "JOB_BG_POLLING" in last_user_text:
            already_called = any(m.get("tool_call_id") == "call_list_jobs_b" for m in tail_tools)
            if last_role == "user" and not already_called:
                message["tool_calls"] = [tool_call("call_list_jobs_b", "shell_jobs", {})]
                message["finish_reason"] = "tool_calls"
            else:
                message["content"] = "B会话任务列表查询完成"
        elif "TIMER_A_MARK" in last_user_text:
            already_called = any(m.get("tool_call_id") == "call_timer_a" for m in tail_tools)
            if last_role == "user" and not already_called:
                message["tool_calls"] = [tool_call("call_timer_a", "schedule_timer", {
                    "delay_ms": 1400, "prompt": "TIMER_A_FIRE_SENTINEL",
                })]
                message["finish_reason"] = "tool_calls"
            else:
                message["content"] = "A定时器已创建"
        elif "TIMER_B_SET_MARK" in last_user_text:
            already_called = any(m.get("tool_call_id") == "call_timer_b" for m in tail_tools)
            if last_role == "user" and not already_called:
                message["tool_calls"] = [tool_call("call_timer_b", "schedule_timer", {
                    "delay_ms": 60000, "prompt": "TIMER_B_KEEP_SENTINEL",
                })]
                message["finish_reason"] = "tool_calls"
            else:
                message["content"] = "B定时器已创建"
        else:
            message["content"] = "OK_NORMAL"

        resp = {
            "id": "chatcmpl-r2", "object": "chat.completion", "created": 1700000000,
            "model": req.get("model", "fake-model"),
            "choices": [{"index": 0, "message": message, "finish_reason": message.get("finish_reason", "stop")}],
            "usage": {"prompt_tokens": 100, "completion_tokens": 10, "total_tokens": 110},
        }
        body = json.dumps(resp, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


class RpcClient:
    def __init__(self, args: list[str], env: dict[str, str]):
        self.proc = subprocess.Popen(
            args, stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, bufsize=1, env=env,
        )
        self.q: queue.Queue[dict] = queue.Queue()
        self._next_id = 1
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        for line in self.proc.stdout:
            try:
                obj = json.loads(line)
            except Exception:
                continue
            if obj.get("type") == "approval_request":
                self.send_raw({"type": "approval", "allow": True})
            self.q.put(obj)

    def send_raw(self, obj: dict) -> None:
        self.proc.stdin.write(json.dumps(obj, ensure_ascii=False) + "\n")
        self.proc.stdin.flush()

    def send(self, obj: dict) -> int:
        cid = self._next_id
        self._next_id += 1
        msg = dict(obj)
        msg["id"] = cid
        self.send_raw(msg)
        return cid

    def wait_resp(self, cid: int, timeout: float = 15.0) -> dict:
        t0 = time.time()
        stash = []
        while time.time() - t0 < timeout:
            try:
                obj = self.q.get(timeout=0.2)
            except queue.Empty:
                continue
            if obj.get("type") == "response" and obj.get("id") == cid:
                for s in reversed(stash):
                    self.q.put(s)
                return obj
            stash.append(obj)
        for s in stash:
            self.q.put(s)
        raise TimeoutError(f"wait_resp id={cid} timeout")

    def req(self, obj: dict, timeout: float = 15.0) -> dict:
        cid = self.send(obj)
        return self.wait_resp(cid, timeout)

    def wait_event(self, names: set[str], timeout: float = 30.0) -> dict:
        t0 = time.time()
        while time.time() - t0 < timeout:
            try:
                obj = self.q.get(timeout=0.2)
            except queue.Empty:
                continue
            if obj.get("type") == "event" and obj.get("event") in names:
                return obj
        raise TimeoutError(f"wait_event {names} timeout")

    def drain(self) -> None:
        while True:
            try:
                self.q.get_nowait()
            except queue.Empty:
                break

    def close(self) -> None:
        try:
            if self.proc.stdin and not self.proc.stdin.closed:
                self.proc.stdin.close()
        except Exception:
            pass
        try:
            self.proc.wait(timeout=10)
        except Exception:
            self.proc.kill()
            self.proc.wait(timeout=5)


def current_sid(client: RpcClient) -> str:
    st = client.req({"type": "get_state"}, timeout=10)
    assert st.get("ok"), f"get_state failed: {st}"
    return st["data"]["session_id"]


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_session_affinity.py <libliui_jing>", file=sys.stderr)
        return 2
    bin_path = sys.argv[1]
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()

    tmp = Path(tempfile.mkdtemp(prefix="jing-r2-affinity-"))
    try:
        base_env = os.environ.copy()
        base_env.update({
            "JING_ENDPOINT": f"http://127.0.0.1:{server.server_port}/chat/completions",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": str(tmp / "state"),
            "JING_WORKSPACE": str(tmp / "ws"),
            "JING_DESKTOP_NOTIFY": "0",
            "JING_LANDLOCK_SANDBOX": "0",
        })
        base_env.pop("JING_MAX_TOOL_CALLS", None)

        # ---------- 场景 1：CC-01 多客户端排队消息在切会话尝试后仍写进归属会话 ----------
        a = RpcClient([bin_path, "--mode", "rpc", "--serve"], base_env)
        b = None
        try:
            t0 = time.time()
            while True:
                try:
                    sa0 = a.req({"type": "get_state"}, timeout=3)
                    if sa0.get("ok") and sa0.get("data", {}).get("client") == "A":
                        break
                except Exception:
                    pass
                if time.time() - t0 > 20:
                    raise RuntimeError("client A (server) failed to become ready")
                time.sleep(0.2)
            b = RpcClient([bin_path, "--mode", "rpc", "--serve"], base_env)
            t0 = time.time()
            while True:
                try:
                    sb = b.req({"type": "get_state"}, timeout=3)
                    if sb.get("ok") and sb.get("data", {}).get("client") == "B":
                        break
                except Exception:
                    pass
                if time.time() - t0 > 20:
                    raise RuntimeError("client B failed to attach to server")
                time.sleep(0.2)

            s_a = current_sid(a)
            a.req({"type": "session.new"})
            s_b_target = current_sid(a)
            assert s_b_target != s_a, f"session.new did not change session: {s_a} vs {s_b_target}"
            a.req({"type": "session.open", "session_id": s_a})
            assert current_sid(a) == s_a

            a.drain(); b.drain()
            a.send({"type": "prompt", "text": "Q_A_SLOW_START 请执行慢任务"})
            time.sleep(0.25)
            b.send({"type": "prompt", "text": "Q_B_QUEUED_AFFINITY 排队消息归属标记", "client_msg_id": "cm-b-aff"})
            time.sleep(0.3)

            # A 关闭 stdin 触发锁移交
            a.proc.stdin.close()
            time.sleep(0.3)

            # 在回合结束/队列放行窗口内 B 高频尝试 session.open 切到 S_B（2.5 秒）
            t_end = time.time() + 2.5
            cid_iter = 5000
            while time.time() < t_end:
                cid_iter += 1
                try:
                    b.send_raw({"type": "session.open", "session_id": s_b_target, "id": cid_iter})
                except Exception:
                    break
                time.sleep(0.05)

            db_path = Path(base_env["JING_STATE_DIR"]) / "jing.sqlite3"
            deadline = time.time() + 20
            found_reply = False
            while time.time() < deadline:
                con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
                r = con.execute(
                    "SELECT COUNT(*) FROM events WHERE session_id=? AND text LIKE '%B排队消息已在归属会话执行%'",
                    (s_a,),
                ).fetchone()[0]
                con.close()
                if r >= 1:
                    found_reply = True
                    break
                time.sleep(0.2)
            assert found_reply, "queued prompt reply did not land in session S_A"
            time.sleep(1.0)

            con = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
            bad_user = con.execute(
                "SELECT session_id, text FROM events WHERE kind='user' AND text LIKE '%Q_B_QUEUED_AFFINITY%'"
            ).fetchall()
            sb_ev = con.execute(
                "SELECT COUNT(*) FROM events WHERE session_id=? AND (text LIKE '%Q_B_QUEUED_AFFINITY%' OR text LIKE '%B排队消息已在归属会话执行%')",
                (s_b_target,),
            ).fetchone()[0]
            con.close()
            assert bad_user and all(r[0] == s_a for r in bad_user), f"queued user messages in wrong session: {bad_user}"
            assert sb_ev == 0, f"queued prompt leaked into S_B events ({sb_ev} rows)"
            print("PASS R2-1 CC-01 queued prompt stays in owner session despite session.open attempts", flush=True)
        finally:
            if b is not None:
                b.close()
            try:
                a.proc.kill()
            except Exception:
                pass
            a.proc.wait(timeout=5)

        # ---------- 场景 2 & 3：单无头 RPC 进程内后台 job 与定时器跨会话归属 ----------
        state2 = tmp / "state23"
        env2 = dict(base_env, JING_STATE_DIR=str(state2))
        c = RpcClient([bin_path, "--mode", "rpc"], env2)
        try:
            s_sess_a = current_sid(c)
            c.req({"type": "prompt", "text": "JOB_BG_AFFINITY 启动后台任务"})
            c.wait_event({"turn_finished"}, timeout=30)
            t0 = time.time()
            while time.time() - t0 < 15:
                st = c.req({"type": "get_state"})
                if st.get("ok") and not st["data"].get("busy", True):
                    break
                time.sleep(0.1)
            time.sleep(0.2)
            c.req({"type": "session.new"})
            s_sess_b = current_sid(c)
            assert s_sess_b != s_sess_a

            time.sleep(2.5)
            c.req({"type": "prompt", "text": "JOB_BG_POLLING 查看当前任务"})
            c.wait_event({"turn_finished"}, timeout=30)
            time.sleep(0.6)

            db2 = sqlite3.connect(f"file:{state2 / 'jing.sqlite3'}?mode=ro", uri=True)
            b_leak_ev = db2.execute(
                "SELECT COUNT(*) FROM events WHERE session_id=? AND (text LIKE '%R2_BG_SENTINEL_TEXT%' OR title='shell · 后台完成')",
                (s_sess_b,),
            ).fetchone()[0]
            a_got_done = db2.execute(
                "SELECT COUNT(*) FROM events WHERE session_id=? AND title='shell · 后台完成'",
                (s_sess_a,),
            ).fetchone()[0]
            b_hist_row = db2.execute("SELECT history FROM session_state WHERE session_id=?", (s_sess_b,)).fetchone()
            b_hist_text = ""
            if b_hist_row and b_hist_row[0]:
                b_hist_text = json.dumps(decode_history_blob(b_hist_row[0]), ensure_ascii=False)
            assert b_leak_ev == 0, f"B session events polluted by A background job: count={b_leak_ev}"
            assert "R2_BG_SENTINEL_TEXT" not in b_hist_text, "B model history polluted by A job output"
            assert a_got_done >= 1, "A session did not receive its own background job completion event via append_to"
            print("PASS R2-2 CC-02 background job output/completion isolated to owner session", flush=True)

            c.req({"type": "session.open", "session_id": s_sess_a})
            c.drain()
            c.req({"type": "prompt", "text": "TIMER_A_MARK 设置会话A定时器"})
            c.wait_event({"turn_finished"}, timeout=30)
            time.sleep(0.5)
            c.req({"type": "session.new"})
            s_sess_b2 = current_sid(c)
            assert s_sess_b2 not in (s_sess_a, s_sess_b)
            c.req({"type": "prompt", "text": "TIMER_B_SET_MARK 设置会话B2定时器"})
            c.wait_event({"turn_finished"}, timeout=30)
            time.sleep(0.5)

            row_b2 = db2.execute("SELECT value FROM app_settings WHERE key=?", (f"session_timers:{s_sess_b2}",)).fetchone()
            assert row_b2 and "TIMER_B_KEEP_SENTINEL" in row_b2[0], f"B2 timer not persisted: {row_b2}"
            val_b2_before = row_b2[0]
            row_a = db2.execute("SELECT value FROM app_settings WHERE key=?", (f"session_timers:{s_sess_a}",)).fetchone()
            assert row_a and "TIMER_A_FIRE_SENTINEL" in row_a[0], f"A timer not persisted in A key: {row_a}"

            time.sleep(2.8)
            db2.close()
            db2 = sqlite3.connect(f"file:{state2 / 'jing.sqlite3'}?mode=ro", uri=True)
            val_b2_after_row = db2.execute("SELECT value FROM app_settings WHERE key=?", (f"session_timers:{s_sess_b2}",)).fetchone()
            assert val_b2_after_row and val_b2_after_row[0] == val_b2_before, (
                "session_timers:<B2> was modified/overwritten by A timer firing!"
            )
            b2_fire_ev = db2.execute(
                "SELECT COUNT(*) FROM events WHERE session_id=? AND text LIKE '%TIMER_A_FIRE_SENTINEL%'",
                (s_sess_b2,),
            ).fetchone()[0]
            a_fire_ev = db2.execute(
                "SELECT COUNT(*) FROM events WHERE session_id=? AND text LIKE '%TIMER_A_FIRE_SENTINEL%'",
                (s_sess_a,),
            ).fetchone()[0]
            assert b2_fire_ev == 0, "A timer fired into B2 session events!"
            assert a_fire_ev >= 1, "A timer trigger record not written to owner session A events!"
            db2.close()
            print("PASS R2-3 CC-03 timer of A fires without overwriting session_timers:B or polluting B", flush=True)

            assert not Handler.pairing_violations, f"pairing violations: {Handler.pairing_violations}"
            c.req({"type": "shutdown"}, timeout=10)
            c.proc.wait(timeout=10)
            assert c.proc.returncode == 0, f"rpc exit code {c.proc.returncode}"
        finally:
            if c.proc.poll() is None:
                c.proc.kill()
                c.proc.wait(timeout=5)
    finally:
        server.shutdown()
        shutil.rmtree(tmp, ignore_errors=True)

    print("ALL R2 SESSION AFFINITY TESTS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
