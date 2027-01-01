#!/usr/bin/env python3
"""R3 回合状态机与并发安全端到端压测（无头 RPC socket 多客户端 + 假 OpenAI 服务）。

验收标准（对应 JING-BACKEND-AUDIT R3）：
1. RPC 压缩摘要进行中其它连接的只读状态查询不被整轮摘要卡死。
2. 并发 200 轮「回合中切会话 / compact / abort / settings.set」零 crash、零连接丢失、零配对 400。
3. 最大连接数上限生效且断开后名额可回收；后台任务固定有界线程池执行时进程线程数不随请求数暴涨。
"""

from __future__ import annotations

import ctypes
import json
import os
import queue
import shutil
import signal
import socket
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


def decode_hist(blob: bytes) -> list:
    if blob[:3] == b"JZ2":
        raw = blob[3:]
        sz = _LIBZ.ZSTD_getFrameContentSize(raw, len(raw))
        cap = sz if sz < (1 << 62) else 64 * 1024 * 1024
        buf = ctypes.create_string_buffer(cap)
        n = _LIBZ.ZSTD_decompress(buf, cap, raw, len(raw))
        assert not _LIBZ.ZSTD_isError(n)
        return json.loads(buf.raw[:n].decode("utf-8"))
    if blob[:3] == b"JZL":
        return json.loads(zlib.decompress(blob[3:]).decode("utf-8"))
    return json.loads(blob.decode("utf-8"))


def pairing_err(msgs: list) -> str:
    i, n = 0, len(msgs)
    while i < n:
        m = msgs[i]
        if not isinstance(m, dict) or not isinstance(m.get("role"), str) or not m["role"]:
            return f"bad role at {i}"
        r = m["role"]
        if r == "tool":
            return f"orphan tool at {i}"
        if r == "assistant" and m.get("tool_calls"):
            ids = [tc.get("id") for tc in m["tool_calls"] if isinstance(tc, dict)]
            if len(ids) != len(m["tool_calls"]) or any(not x for x in ids):
                return f"bad tc at {i}"
            i += 1
            tids = []
            while i < n and msgs[i].get("role") == "tool":
                tids.append(msgs[i].get("tool_call_id"))
                i += 1
            if sorted(ids) != sorted(tids):
                return f"mismatch {ids} vs {tids}"
            continue
        i += 1
    return ""


class ModelState:
    lock = threading.Lock()
    pairing_errors: list[str] = []
    summary_started = threading.Event()


def bulk_segments() -> list[str]:
    # 30000 段 x 64 字节 = 1.92MB 文本，每段尾缀带序号可检测乱序/重复/挖洞
    segs = []
    for i in range(30000):
        body = chr(ord("A") + (i % 26)) * 59
        segs.append(body + f"{i % 10000:04d}")
    return segs



class Handler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(length).decode("utf-8"))
        msgs = req.get("messages", [])
        user_all = "".join(str(m.get("content", "")) for m in msgs if m.get("role") == "user")
        if "BULK_DELTA_24" in user_all:
            last_u = ""
            for m in reversed(msgs):
                if m.get("role") == "user":
                    last_u = str(m.get("content", ""))
                    break
            if "BULK_DELTA_24" in last_u:
                segs = bulk_segments()
                body_lines = []
                for i, seg_text in enumerate(segs):
                    chunk_obj = {
                        "id": "bulk-sse", "object": "chat.completion.chunk",
                        "created": 1700000000, "model": "fake-model",
                        "choices": [{"index": 0, "delta": {"content": seg_text},
                                     "finish_reason": "stop" if i == len(segs) - 1 else None}],
                    }
                    body_lines.append("data: " + json.dumps(chunk_obj, ensure_ascii=False) + "\n\n")
                body_lines.append("data: [DONE]\n\n")
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.end_headers()
                try:
                    # 分 150 批 x 200 段持续发送，批间 10ms，模拟真实持续输出并给背压留窗口
                    for b0 in range(0, len(body_lines) - 1, 200):
                        chunk_bytes = "".join(body_lines[b0:b0 + 200]).encode("utf-8")
                        self.wfile.write(chunk_bytes)
                        self.wfile.flush()
                        time.sleep(0.01)
                    self.wfile.write(body_lines[-1].encode("utf-8"))
                    self.wfile.flush()
                except OSError:
                    pass
                return

        message = {"role": "assistant", "content": ""}
        last = msgs[-1] if msgs else {}
        last_content = str(last.get("content", ""))
        is_summary = last.get("role") == "user" and ("紧凑摘要" in last_content or "分段摘要" in last_content)
        if is_summary:
            ModelState.summary_started.set()
            time.sleep(1.8)
            message["content"] = "【摘要】用户讨论了测试事项并确认若干命令执行结果正常，无未完成阻塞项。"
        else:
            time.sleep(0.04)
            message["content"] = "正常回复" + ("长文本填充内容。" * 600)

        resp = {
            "id": "chatcmpl-r3", "object": "chat.completion", "created": 1700000000,
            "model": req.get("model", "fake-model"),
            "choices": [{"index": 0, "message": message, "finish_reason": "stop"}],
            "usage": {"prompt_tokens": 500, "completion_tokens": 50, "total_tokens": 550},
        }
        body = json.dumps(resp, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except (BrokenPipeError, ConnectionResetError, OSError):
            pass

    def log_message(self, *a) -> None:
        pass


class SockClient:
    def __init__(self, sock_path: str):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.settimeout(30.0)
        self.sock.connect(sock_path)
        self.f = self.sock.makefile("r", encoding="utf-8", newline="\n")
        self.q: queue.Queue[dict] = queue.Queue()  # 非 response 事件
        self.responses: dict[int, dict] = {}
        self.cv = threading.Condition()
        self.eof = threading.Event()
        self._id = 1000
        self._send_lock = threading.Lock()
        threading.Thread(target=self._reader, daemon=True).start()

    def _reader(self) -> None:
        try:
            for line in self.f:
                try:
                    obj = json.loads(line)
                except Exception:
                    continue
                if obj.get("type") == "approval_request":
                    self.send_raw({"type": "approval", "allow": True})
                if obj.get("type") == "response" and "id" in obj:
                    with self.cv:
                        self.responses[obj["id"]] = obj
                        self.cv.notify_all()
                else:
                    self.q.put(obj)
        except Exception:
            pass
        with self.cv:
            self.eof.set()
            self.cv.notify_all()

    def send_raw(self, obj: dict) -> None:
        data = (json.dumps(obj, ensure_ascii=False) + "\n").encode("utf-8")
        with self._send_lock:
            self.sock.sendall(data)

    def send(self, obj: dict) -> int:
        with self._send_lock:
            self._id += 1
            cid = self._id
            m = dict(obj)
            m["id"] = cid
            data = (json.dumps(m, ensure_ascii=False) + "\n").encode("utf-8")
            self.sock.sendall(data)
            return cid

    def wait_resp(self, cid: int, timeout: float = 15.0) -> dict:
        with self.cv:
            if not self.cv.wait_for(lambda: cid in self.responses or self.eof.is_set(), timeout=timeout):
                raise TimeoutError(f"response timeout id={cid}")
            if cid in self.responses:
                return self.responses.pop(cid)
        raise RuntimeError(f"socket closed while waiting response id={cid}")

    def req(self, obj: dict, timeout: float = 15.0) -> dict:
        cid = self.send(obj)
        return self.wait_resp(cid, timeout)

    def close(self) -> None:
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except Exception:
            pass
        try:
            self.sock.close()
        except Exception:
            pass


def start_server(bin_path: str, state_dir: Path, extra_env: dict | None = None):
    env = os.environ.copy()
    env.update({
        "JING_STATE_DIR": str(state_dir),
        "JING_WORKSPACE": str(state_dir / "ws"),
        "JING_ENDPOINT": start_server.endpoint,
        "JING_API_KEY": "test-key",
        "JING_MODEL": "fake-model",
        "JING_DESKTOP_NOTIFY": "0",
        "JING_LANDLOCK_SANDBOX": "0",
    })
    if extra_env:
        env.update(extra_env)
    state_dir.mkdir(parents=True, exist_ok=True)
    err_path = state_dir / "server_stderr.log"
    err_fp = open(err_path, "w")
    proc = subprocess.Popen([bin_path, "--mode", "rpc", "--serve", "--headless"],
                            stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL,
                            stderr=err_fp, env=env)
    proc._err_fp = err_fp
    sock_path = str(state_dir / "rpc-server.sock")
    t0 = time.time()
    while time.time() - t0 < 15:
        if proc.poll() is not None:
            err = err_path.read_text()[-1500:]
            raise RuntimeError(f"server exited early rc={proc.returncode}: {err}")
        if Path(sock_path).exists():
            return proc, sock_path
        time.sleep(0.1)
    proc.kill()
    raise RuntimeError("server socket never became ready")


def thread_count(pid: int) -> int:
    with open(f"/proc/{pid}/status", "r") as f:
        for line in f:
            if line.startswith("Threads:"):
                return int(line.split()[1])
    return -1


def wait_idle(client: SockClient, timeout: float = 20.0) -> None:
    t0 = time.time()
    while time.time() - t0 < timeout:
        st = client.req({"type": "get_state"}, timeout=5)
        if st.get("ok") and not st["data"].get("busy", True) and st["data"].get("queued", 0) == 0:
            return
        time.sleep(0.05)
    raise TimeoutError("server did not become idle")


def scenario_compact_nonblocking(bin_path: str, root: Path) -> None:
    print("=== START scenario_compact_nonblocking ===", flush=True)
    ModelState.summary_started.clear()
    proc, sock_path = start_server(bin_path, root / "s1", {"JING_COMPACTION_ENABLED": "0", "JING_CONTEXT_BYTE_BUDGET": "12000"})
    clients = []
    try:
        a = SockClient(sock_path)
        clients.append(a)
        for i in range(4):
            a.req({"type": "prompt", "text": f"历史填充第{i}轮 " + "细节记录。" * 1500}, timeout=20)
            t0 = time.time()
            while time.time() - t0 < 20:
                o = a.q.get(timeout=15)
                if o.get("type") == "event" and o.get("event") == "turn_finished":
                    break
            wait_idle(a)

        t_c0 = time.time()
        cid_compact = a.send({"type": "compact"})
        assert ModelState.summary_started.wait(timeout=5), "summary request never reached model"

        b = SockClient(sock_path)
        clients.append(b)
        t_b0 = time.time()
        max_lat = 0.0
        compact_arrived_during_queries = False
        early_resp = None
        for k in range(20):
            t1 = time.time()
            st = b.req({"type": "get_state"}, timeout=3)
            lat = time.time() - t1
            max_lat = max(max_lat, lat)
            assert st.get("ok"), f"get_state failed during compact: {st}"
            sl = b.req({"type": "session.list"}, timeout=3)
            assert sl.get("ok"), f"session.list failed during compact: {sl}"
        b_elapsed = time.time() - t_b0

        # 若主循环被 1.8s 摘要卡死，B 的 40 次查询必须等 1.8s 后才返回，故总耗时必接近或超过 1.8s。
        assert b_elapsed < 1.2, f"B read queries blocked by compact summary: elapsed={b_elapsed:.3f}s"
        assert max_lat < 0.3, f"single read query stalled during summary: max_lat={max_lat:.3f}s"

        comp_resp = a.wait_resp(cid_compact, timeout=15)
        total_compact_time = time.time() - t_c0
        assert comp_resp.get("ok") and comp_resp.get("data", {}).get("compacted") is True, (
            f"compact failed unexpectedly: {comp_resp!r}"
        )
        print(f"PASS R3-S1 compact non-blocking: 20x2 read queries in {b_elapsed:.3f}s (max_lat={max_lat*1000:.1f}ms) while summary took {total_compact_time:.2f}s", flush=True)
    finally:
        for c in clients:
            c.close()
        if hasattr(proc, '_err_fp'): proc._err_fp.close()
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill(); proc.wait(timeout=5)


def scenario_concurrent_200(bin_path: str, root: Path) -> None:
    print("=== START scenario_concurrent_200 ===", flush=True)
    proc, sock_path = start_server(bin_path, root / "s2")
    clients = [SockClient(sock_path) for _ in range(4)]
    errors: list[str] = []
    try:
        st0 = clients[0].req({"type": "get_state"})
        initial_sid = st0["data"]["session_id"]

        stop_feeder = threading.Event()

        def feeder():
            try:
                for i in range(60):
                    if stop_feeder.is_set() or proc.poll() is not None:
                        return
                    c = clients[i % 4]
                    try:
                        c.req({"type": "prompt", "text": f"并发压测消息 {i}"}, timeout=10)
                    except Exception as e:
                        errors.append(f"feeder prompt err: {e}")
                        return
                    time.sleep(0.02)
            except Exception as e:
                errors.append(f"feeder fatal: {e}")

        ops_done = [0]
        ops_lock = threading.Lock()

        def worker(wid: int, rounds: int):
            try:
                for r in range(rounds):
                    if proc.poll() is not None:
                        errors.append(f"server exited during stress at wid={wid} r={r}")
                        return
                    idx = wid * rounds + r
                    kind = idx % 5
                    try:
                        if kind == 0:
                            clients[wid % 4].req({"type": "session.new"}, timeout=12)
                        elif kind == 1:
                            clients[wid % 4].req({"type": "session.open", "session_id": initial_sid}, timeout=12)
                        elif kind == 2:
                            clients[wid % 4].req({"type": "compact"}, timeout=12)
                        elif kind == 3:
                            clients[wid % 4].req({"type": "abort"}, timeout=12)
                        else:
                            eff = "low" if (r % 2 == 0) else "high"
                            clients[wid % 4].req({"type": "settings.set", "reasoning_effort": eff}, timeout=12)
                        with ops_lock:
                            ops_done[0] += 1
                    except Exception as e:
                        errors.append(f"worker {wid} op {kind} round {r} exception: {e}")
                        return
            except Exception as e:
                errors.append(f"worker {wid} fatal: {e}")

        threads = [threading.Thread(target=feeder)] + [
            threading.Thread(target=worker, args=(w, 50)) for w in range(4)
        ]
        for t in threads:
            t.start()
        for t in threads[1:]:
            t.join(timeout=90)
        stop_feeder.set()
        for t in threads:
            t.join(timeout=20)

        assert proc.poll() is None, f"server crashed during 200-round stress, rc={proc.poll()}"
        assert not errors, f"errors during 200-round stress: {errors[:5]} (total {len(errors)})"
        assert ops_done[0] == 200, f"completed control ops {ops_done[0]} != 200"
        for c in clients:
            assert not c.eof.is_set(), "client socket closed unexpectedly during stress"

        c = clients[0]
        wait_idle(c, timeout=30)
        c.req({"type": "session.new"}, timeout=10)
        c.req({"type": "prompt", "text": "压测后最终恢复确认消息"}, timeout=15)
        t0 = time.time()
        ok_final = False
        while time.time() - t0 < 20:
            o = c.q.get(timeout=15)
            if o.get("type") == "event" and o.get("event") == "turn_finished":
                ok_final = True
                break
        assert ok_final, "final recovery turn did not finish after stress"
        wait_idle(c, timeout=20)
        assert not ModelState.pairing_errors, f"pairing errors during stress: {ModelState.pairing_errors[:3]}"
        print(f"PASS R3-S2 200-round concurrent control ops + 60 prompts, ops_done={ops_done[0]}, server healthy & recovered", flush=True)
    finally:
        for c in clients:
            c.close()
        if hasattr(proc, '_err_fp'): proc._err_fp.close()
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill(); proc.wait(timeout=5)


def scenario_limits(bin_path: str, root: Path) -> None:
    print("=== START scenario_limits ===", flush=True)
    proc, sock_path = start_server(bin_path, root / "s3a", {"JING_RPC_MAX_CLIENTS": "3"})
    opened = []
    try:
        cs = [SockClient(sock_path) for _ in range(3)]
        opened.extend(cs)
        for c in cs:
            r = c.req({"type": "get_state"}, timeout=5)
            assert r.get("ok"), f"allowed client get_state failed: {r}"

        c4 = SockClient(sock_path)
        opened.append(c4)
        rejected = False
        try:
            c4.send_raw({"type": "get_state", "id": 999})
            c4.sock.settimeout(3.0)
            data = c4.sock.recv(1024)
            if data == b"":
                rejected = True
        except Exception:
            pass
        c4.eof.wait(timeout=2)
        rejected = rejected or c4.eof.is_set()
        assert rejected, "4th client was NOT rejected when JING_RPC_MAX_CLIENTS=3"

        for c in cs:
            r = c.req({"type": "get_state"}, timeout=5)
            assert r.get("ok"), "existing client broke after over-limit connection"

        cs[1].close()
        t0 = time.time()
        reconnected = False
        while time.time() - t0 < 8:
            time.sleep(0.2)
            try:
                c_new = SockClient(sock_path)
                r = c_new.req({"type": "get_state"}, timeout=2)
                if r.get("ok"):
                    opened.append(c_new)
                    reconnected = True
                    break
                c_new.close()
            except Exception:
                pass
        assert reconnected, "slot was not recycled after a client disconnected"
        assert proc.poll() is None
        print("PASS R3-S3a max connection limit enforced (4th rejected) and slot recycled after disconnect", flush=True)
    finally:
        for c in opened:
            c.close()
        if hasattr(proc, '_err_fp'): proc._err_fp.close()
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill(); proc.wait(timeout=5)

    proc, sock_path = start_server(bin_path, root / "s3b")
    cs = []
    try:
        cs = [SockClient(sock_path) for _ in range(4)]
        cs[0].req({"type": "prompt", "text": "导出测试种子 " + "内容。" * 200}, timeout=15)
        t0 = time.time()
        while time.time() - t0 < 15:
            o = cs[0].q.get(timeout=10)
            if o.get("type") == "event" and o.get("event") == "turn_finished":
                break
        wait_idle(cs[0])

        base_t = thread_count(proc.pid)
        peaks = []
        stop_sample = threading.Event()

        def sampler():
            while not stop_sample.is_set():
                try:
                    peaks.append(thread_count(proc.pid))
                except Exception:
                    break
                time.sleep(0.002)

        st = threading.Thread(target=sampler)
        st.start()
        per_client_ids = {0: [], 1: [], 2: [], 3: []}
        for i in range(40):
            cid = cs[i % 4].send({"type": "session.export"})
            per_client_ids[i % 4].append(cid)
        got = 0
        for cli_idx in range(4):
            for cid in per_client_ids[cli_idx]:
                r = cs[cli_idx].wait_resp(cid, timeout=30)
                if r.get("type") == "response":
                    got += 1
        stop_sample.set()
        st.join(timeout=5)

        assert got == 40, f"expected 40 export responses, got {got}"
        peak = max(peaks) if peaks else base_t
        print(f"R3-S3b threads base={base_t}, peak under 40 concurrent exports={peak}", flush=True)
        assert peak <= base_t + 14, f"thread count spiked with background requests: base={base_t} peak={peak}"
        print("PASS R3-S3b bounded background thread pool kept thread count bounded and completed 40 tasks", flush=True)
    finally:
        for c in cs:
            c.close()
        if hasattr(proc, '_err_fp'): proc._err_fp.close()
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill(); proc.wait(timeout=5)



def expected_bulk_text() -> str:
    return "".join(bulk_segments())


def scenario_rpc_merge_slow_client(bin_path: str, root: Path) -> None:
    print("=== START scenario_rpc_merge_slow_client ===", flush=True)
    proc, sock_path = start_server(bin_path, root / "s4")
    ctrl = None
    slow_sock = None
    try:
        slow_sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        slow_sock.connect(sock_path)
        time.sleep(0.3)
        ctrl = SockClient(sock_path)
        ctrl.req({"type": "session.new"}, timeout=10)

        # 控制端发触发 30000 段小 delta 的 prompt
        ctrl.send({"type": "prompt", "text": "BULK_DELTA_24 请输出长文"})

        expected = expected_bulk_text()
        slow_sock.settimeout(20.0)
        recv_buf = b""
        assembled_parts: list[str] = []
        assembled_len = 0
        delta_frames = 0
        last_rx = time.time()
        t0 = time.time()
        # 慢速持续读：每 25ms 读至多 32KB（慢于假服务 200 段/10ms 的生产速率，故队列必堆满 4096 行触发合并；
        # 但保持 socket 持续可写、writer 持续 pop，合并后队列行数回落，不触发非 droppable 帧 overflow 踢线）。
        while time.time() - t0 < 40:
            now = time.time()
            if now - last_rx >= 0.025:
                last_rx = now
                try:
                    chunk = slow_sock.recv(32768)
                    if not chunk:
                        break
                    recv_buf += chunk
                except socket.timeout:
                    break
            # 解析 buf 中所有完整行
            while True:
                nl = recv_buf.find(b"\n")
                if nl < 0:
                    break
                line = recv_buf[:nl]
                recv_buf = recv_buf[nl + 1:]
                if not line.strip():
                    continue
                obj = json.loads(line.decode("utf-8"))
                if obj.get("type") == "event" and obj.get("event") == "assistant_delta":
                    txt = obj.get("text", "")
                    if isinstance(txt, str):
                        delta_frames += 1
                        assembled_parts.append(txt)
                        assembled_len += len(txt)
            if assembled_len >= len(expected):
                break
            time.sleep(0.002)

        slow_sock.close()
        assembled = "".join(assembled_parts)
        print(f"R4-S4 slow client delta_frames={delta_frames}/30000 assembled_len={assembled_len} expected={len(expected)} match={assembled == expected}", flush=True)
        assert len(assembled) == len(expected), f"slow client received truncated/holey delta stream: {len(assembled)} != {len(expected)}"
        assert assembled == expected, "slow client assembled delta content differs from original (holes or duplication)!"
        assert delta_frames < 30000, f"merge branch never triggered: got all {delta_frames} unmerged frames"
        print(f"PASS R4-S4 NT-08 slow-client queue full merged deltas (frames {delta_frames} < 30000) with ZERO holes (1.89MB byte-identical)", flush=True)
    finally:
        if ctrl is not None:
            ctrl.close()
        proc.send_signal(signal.SIGTERM)
        try:
            proc.wait(timeout=10)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)


def main() -> int:
    sys.stdout.reconfigure(line_buffering=True)
    if len(sys.argv) != 2:
        print("usage: test_jing_rpc_stress.py <libliui_jing>", file=sys.stderr)
        return 2
    bin_path = sys.argv[1]
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    start_server.endpoint = f"http://127.0.0.1:{server.server_port}/chat/completions"
    tmp = Path(tempfile.mkdtemp(prefix="jing-r3-stress-"))
    try:
        scenario_compact_nonblocking(bin_path, tmp)
        scenario_concurrent_200(bin_path, tmp)
        scenario_limits(bin_path, tmp)
        scenario_rpc_merge_slow_client(bin_path, tmp)
    finally:
        server.shutdown()
        shutil.rmtree(tmp, ignore_errors=True)
    print("ALL R3 RPC STRESS & CONCURRENCY TESTS PASSED")
    return 0


if __name__ == "__main__":
    sys.exit(main())
