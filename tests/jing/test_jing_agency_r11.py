#!/usr/bin/env python3
"""R11 景 GUI Agency/LAP 0.2 验收：纯订阅推送、写租约、O(可见数) 投影与分页大 blob。"""
import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import os
import sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from testkit import Agent, connect_with_retry



import queue


class PushClient:
    """0.2 推送协议客户端：单 reader 线程按 response.id 路由响应，通知独立队列收集。"""

    def __init__(self, sock):
        self.sock = sock
        self.f = sock.makefile("r", encoding="utf-8", newline="\n")
        self.responses = {}
        self.notes = []
        self.lock = threading.Lock()
        self.cv = threading.Condition(self.lock)
        self.next_id = 1
        self.alive = True
        self.t = threading.Thread(target=self._reader, daemon=True)
        self.t.start()

    def _reader(self):
        for line in self.f:
            try:
                obj = json.loads(line)
            except Exception:
                continue
            with self.cv:
                if "id" in obj and ("result" in obj or "error" in obj):
                    self.responses[obj["id"]] = obj
                else:
                    self.notes.append(obj)
                self.cv.notify_all()
        with self.cv:
            self.alive = False
            self.cv.notify_all()

    def call(self, method, params=None):
        with self.cv:
            cid = self.next_id
            self.next_id += 1
        req = {"jsonrpc": "2.0", "id": cid, "method": method}
        if params is not None:
            req["params"] = params
        self.sock.sendall((json.dumps(req, ensure_ascii=False) + "\n").encode("utf-8"))
        deadline = time.time() + 10.0
        with self.cv:
            while cid not in self.responses:
                if not self.alive:
                    raise RuntimeError("connection closed waiting for response")
                rem = deadline - time.time()
                if rem <= 0:
                    raise TimeoutError(f"timeout waiting response id={cid} method={method}")
                self.cv.wait(min(rem, 0.5))
            return self.responses.pop(cid)

    def close(self):
        try:
            self.sock.close()
        except Exception:
            pass


def run_r11_gui_checks(binary: str) -> None:
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        raise RuntimeError("test_jing_agency_r11 requires Wayland session")
    tmp = tempfile.TemporaryDirectory(prefix="jing-r11-gui-")
    root = tmp.name
    state = os.path.join(root, "state")
    ws = os.path.join(root, "ws")
    os.makedirs(ws, exist_ok=True)
    env = os.environ.copy()
    env.update({
        "JING_STATE_DIR": state,
        "JING_WORKSPACE": ws,
        "JING_DESKTOP_NOTIFY": "0",
        "JING_ENDPOINT": "http://127.0.0.1:1/unused",
        "JING_API_KEY": "test",
    })
    # 1. 先初始化全新 schema 数据库后关闭
    subprocess.run(
        [binary, "--mode", "rpc"],
        input='{"id":1,"type":"shutdown"}\n',
        env=env, capture_output=True, text=True, timeout=30, check=True)

    # 2. 预置两个长会话（500 条 vs 5000 条 events）和 4MiB 二进制 artifact
    db_path = os.path.join(state, "jing.sqlite3")
    db = sqlite3.connect(db_path, timeout=30)
    now_ms = int(time.time() * 1000)

    def insert_session(sid, title, n):
        cols = [r[1] for r in db.execute("PRAGMA table_info(sessions)").fetchall()]
        row = {c: None for c in cols}
        row.update({"id": sid, "title": title, "created_at": now_ms,
                    "updated_at": now_ms, "entry_count": n})
        # parent_id/archived 等允许 NULL 或使用默认；只传非 None 且非默认安全列
        use = ["id", "title", "created_at", "updated_at", "entry_count"]
        use = [c for c in use if c in cols]
        ph = ",".join("?" for _ in use)
        db.execute(f"INSERT INTO sessions({','.join(use)}) VALUES({ph})",
                   [row[c] for c in use])
        ec = [r[1] for r in db.execute("PRAGMA table_info(events)").fetchall() if r[1] != "id"]
        batch = []
        for i in range(1, n + 1):
            rmap = {"session_id": sid, "seq": i, "ts": now_ms + i,
                    "channel": "conversation",
                    "kind": "user" if i % 2 else "assistant",
                    "title": "msg", "text": f"第{i}条历史内容 {sid}",
                    "artifact_id": "", "preview": f"第{i}条历史内容 {sid}"}
            batch.append(tuple(rmap.get(c, "") for c in ec))
        ph_e = ",".join("?" for _ in ec)
        db.executemany(f"INSERT INTO events({','.join(ec)}) VALUES({ph_e})", batch)
        db.execute("INSERT OR REPLACE INTO session_state(session_id, history, history_version) VALUES(?, '[]', 1)", (sid,))

    insert_session("sess-small", "500条会话", 500)
    insert_session("sess-large", "5000条会话", 5000)

    aid = "a" * 32
    total_bytes = 4 * 1024 * 1024  # 4 MiB 二进制（含非 UTF-8 字节走 base64 分支）
    blob_data = bytes((i * 37 + 128) & 0xFF for i in range(total_bytes))
    os.makedirs(os.path.join(state, "blobs"), exist_ok=True)
    with open(os.path.join(state, "blobs", aid), "wb") as f:
        f.write(blob_data)
    db.execute("INSERT INTO artifacts(id, size, media_type, created_at) VALUES(?,?,?,?)",
               (aid, total_bytes, "application/octet-stream", now_ms))
    db.commit()
    db.close()

    sock_path = os.path.join(root, "agency.sock")
    proc = subprocess.Popen(
        [binary, "--agency", sock_path, "--quit-after-ms", "90000"],
        env=env, cwd=ws, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    clients = []
    try:
        s1 = connect_with_retry(sock_path, time.monotonic() + 15)
        a = PushClient(s1)
        clients.append(a)
        a.call("session.hello", {"protocol": "libliui-agency/0.2", "profile": "agent"})

        s2 = connect_with_retry(sock_path, time.monotonic() + 5)
        b = PushClient(s2)
        clients.append(b)
        b.call("session.hello", {"protocol": "libliui-agency/0.2", "profile": "agent"})

        # ---- ③ 切会话投影节点 O(可见数) ----
        def open_sid_clean(sid):
            sl = b.call("command", {"name": "session.list", "args": {}})["result"]["result"]
            if sl.get("current") == sid:
                b.call("command", {"name": "session.new", "args": {}})
            r = b.call("command", {"name": "session.open", "args": {"id": sid}})
            assert "result" in r, f"session.open {sid} failed: {r}"
            time.sleep(0.25)

        def count_message_nodes():
            snap = b.call("observe.snapshot")["result"]
            return sum(1 for n in snap["nodes"] if str(n.get("id", "")).startswith("jing.message."))

        t0 = time.time()
        open_sid_clean("sess-small")
        n_small = count_message_nodes()
        t_small_ms = (time.time() - t0) * 1000.0

        t0 = time.time()
        open_sid_clean("sess-large")
        n_large = count_message_nodes()
        t_large_ms = (time.time() - t0) * 1000.0
        print(f"GUI O(visible) projection: 500-history nodes={n_small}, 5000-history nodes={n_large}, switch+snapshot times={t_small_ms:.1f}/{t_large_ms:.1f} ms", flush=True)
        assert n_small <= 128 and n_large <= 128, f"too many projected message nodes: {n_small}, {n_large}"
        assert n_large <= max(20, n_small * 2), f"node count grew with history size (500->5000): {n_small} -> {n_large}"

        # ---- ① 真实景纯订阅 50ms 主动推送 ----
        sub = a.call("observe.subscribe", {})
        assert "result" in sub, f"subscribe failed: {sub}"
        # A 不再发任何请求，只轮询 socket 字节
        deadline = time.time() + 5
        while time.time() < deadline:
            try:
                a.incoming.get_nowait() if hasattr(a, "incoming") else None
            except Exception:
                break
            break

        # 用一个原生轻量读线程读取 A 的推送，避免 Agent.call 读串行干扰
        # test_jing_agency.Agent 是单线程 makefile 读：直接在单独线程里调 a.call("describe")?
        # 更干净：新建纯 socket 客户端做推送测量（避免 Agent makefile 缓冲与 readline 并发冲突）
        psock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        psock.connect(sock_path)
        f = psock.makefile("rwb", buffering=0)
        f.write((json.dumps({"jsonrpc": "2.0", "id": 1, "method": "session.hello",
                             "params": {"protocol": "libliui-agency/0.2", "profile": "agent"}}) + "\n").encode())
        assert b"result" in f.readline()
        f.write((json.dumps({"jsonrpc": "2.0", "id": 2, "method": "observe.subscribe", "params": {}}) + "\n").encode())
        assert b"result" in f.readline()
        # 推送客户端从此完全不再写任何请求！
        worst_ms = 0.0
        for r in range(3):
            t0 = time.time()
            b.call("act", {"node": "jing.settings", "action": "invoke"} if r % 2 == 0
                   else {"node": "jing.settings.close", "action": "invoke"})
            # 若 settings.close 不存在，退回 time.control step（不产生节点事件则再切面板）
            line = f.readline()
            got_ev = False
            deadline_ms = time.time() + 2.0
            buf_extra = line
            while time.time() < deadline_ms:
                if b'"method":"observe.event"' in buf_extra.replace(b" ", b"") or b'"method": "observe.event"' in buf_extra:
                    got_ev = True
                    break
                buf_extra = f.readline()
            dt_ms = (time.time() - t0) * 1000.0
            if not got_ev:
                # 可能 act 的是关设置（若第一次 open 第二次 close 节点都变了应该都有事件）；再触发一次明确的模型设置命令产生变化
                t0 = time.time()
                b.call("command", {"name": "model.set", "args": {"model": "deepseek-flash" if r % 2 == 0 else "deepseek-v4-pro", "effort": "low"}})
                while time.time() < deadline_ms:
                    buf_extra = f.readline()
                    if b"observe.event" in buf_extra:
                        got_ev = True
                        break
                dt_ms = (time.time() - t0) * 1000.0
            assert got_ev, f"GUI pure subscriber did not receive spontaneous push in round {r}"
            worst_ms = max(worst_ms, dt_ms)
        print(f"GUI pure-subscription push worst latency (B send -> A event): {worst_ms:.2f} ms", flush=True)
        assert worst_ms < 50.0, f"GUI push latency {worst_ms}ms >= 50ms"
        psock.close()

        # ---- ② 真实景写租约 ----
        la = a.call("session.lease_acquire", {"ttl_ms": 30000})["result"]
        tok = la["lease_token"]
        rb = b.call("command", {"name": "model.set", "args": {"model": "deepseek-flash", "effort": "low"}})
        assert "error" in rb, f"second client write without lease was NOT rejected: {rb}"
        ra = a.call("command", {"name": "model.set", "args": {"model": "deepseek-flash", "effort": "low"}})
        assert "result" in ra, f"lease holder write failed: {ra}"
        a.call("session.lease_release", {"token": tok})
        rb2 = b.call("command", {"name": "model.set", "args": {"model": "deepseek-flash", "effort": "low"}})
        assert "result" in rb2, f"after release second client write failed: {rb2}"

        # ---- ④ 大 artifact 分页与单次请求不报 -32002 ----
        first = b.call("command", {"name": "artifact.read", "args": {"artifact_id": aid, "offset": 0, "max_bytes": 16 * 1024 * 1024}})
        assert "result" in first and not ("error" in first), f"artifact.read 16MiB failed with error: {first}"
        inner_res = first["result"]["result"]
        assert "error" not in inner_res, f"artifact.read inner error: {inner_res}"
        # 分页读完整个 4MiB 验证逐字节一致
        got = bytearray()
        offset = 0
        import base64
        for _ in range(100):
            rr = b.call("command", {"name": "artifact.read", "args": {"artifact_id": aid, "offset": offset, "max_bytes": 1048576}})
            assert "result" in rr and "error" not in rr["result"] and "result" in rr["result"] and "error" not in rr["result"]["result"], f"page read failed at {offset}: {rr}"
            res = rr["result"]["result"]
            chunk = base64.b64decode(res["data_base64"]) if res.get("encoding") == "base64" else res["data"].encode("utf-8")
            got.extend(chunk)
            offset += len(chunk)
            if res.get("eof") or len(chunk) == 0:
                break
        assert bytes(got) == blob_data, f"paginated 4MiB artifact mismatch: got {len(got)} vs {len(blob_data)}"

        # ---- ⑤ observe.snapshot include 字段过滤 ----
        snap_inc = b.call("observe.snapshot", {"include": {"fields": ["value"]}})["result"]
        assert all(set(n.keys()).issubset({"id", "value"}) and "id" in n for n in snap_inc["nodes"]), \
            f"include.fields did not filter snapshot nodes: keys sample {list(snap_inc['nodes'][0].keys())}"

        print("JING GUI R11 ALL CHECKS PASSED", flush=True)
    finally:
        for c in clients:
            try:
                c.close()
            except Exception:
                pass
        proc.terminate()
        try:
            out, err = proc.communicate(timeout=5)
        except subprocess.TimeoutExpired:
            proc.kill()
            out, err = proc.communicate()
        tmp.cleanup()


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_agency_r11.py <jing>", file=sys.stderr)
        return 2
    run_r11_gui_checks(os.path.abspath(sys.argv[1]))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
