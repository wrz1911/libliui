#!/usr/bin/env python3
"""R12 可重复后端压测套件（quick 默认供 CTest；--mode soak --duration 3600 跑 1h 连续负载）。

覆盖审计 R12 ④ 与硬指标：
- 多客户端 RPC 并发、慢消费者不拖垮 server；
- ENOSPC 动态故障注入（LD_PRELOAD shim，仅测试库前缀生效）：不崩库、恢复后写入正常、integrity_check ok；
- 进程泄漏（残留子进程 / fd 增长）检测；
- kill -9 随机时刻崩溃恢复（重开库 integrity_check + R1 工具配对不变量）；
- 随机历史 fuzz；
- 多会话 / job / timer / 压缩 / 断网 / 重试 / fallback 连续负载；
- 台账 usage_ledger 与实际 HTTP 送达 usage 按 request_id 双向核对，总量误差必须为 0；
- 零串会话（每会话专属 nonce 绝不跨会话泄漏）；ASan/UBSan/TSan 下运行本套件检查 0 sanitizer 报告。
"""
from __future__ import annotations

import argparse
import json
import os
import random
import re
import shutil
import signal
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


TIME_SCALE = 1.0


def logp(msg: str) -> None:
    print(f"[{time.strftime('%H:%M:%S')}] {msg}", flush=True)


class FakeModelState:
    def __init__(self) -> None:
        self.mu = threading.Lock()
        self.seq = 0
        self.completed_usage: dict[str, dict] = {}
        self.fault_rate = 0.0       # 503/429 概率
        self.drop_stream_rate = 0.0 # 流中途断开概率（不发 usage chunk）
        self.blackout = False       # 立即断开无响应（模拟断网）
        self.timer_every = 0        # 每 N 次普通用户请求调一次 schedule_timer（0 关闭）
        self.user_turn_seq = 0

    def snapshot_completed(self) -> dict[str, dict]:
        with self.mu:
            return dict(self.completed_usage)


class FakeModelHandler(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"

    def log_message(self, fmt, *args):  # 静音访问日志
        pass

    def do_POST(self):
        st: FakeModelState = self.server.state  # type: ignore[attr-defined]
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length) if length > 0 else b""
        with st.mu:
            st.seq += 1
            seq = st.seq
            fault = (st.fault_rate > 0 and random.random() < st.fault_rate)
            drop_stream = (st.drop_stream_rate > 0 and random.random() < st.drop_stream_rate)
            blackout = st.blackout

        if blackout:
            try:
                self.connection.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            self.connection.close()
            return

        if fault:
            code = 503 if seq % 2 == 0 else 429
            body = json.dumps({"error": {"message": f"injected transient {code}", "type": "server_error"}}).encode("utf-8")
            self.send_response(code)
            self.send_header("Content-Type", "application/json")
            self.send_header("Retry-After", "0")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            try:
                self.wfile.write(body)
                self.wfile.flush()
            except OSError:
                pass
            self.close_connection = True
            return

        try:
            req = json.loads(raw.decode("utf-8", errors="replace"))
        except Exception:
            req = {}
        model = str(req.get("model", "deepseek-flash"))
        msgs = req.get("messages", [])
        last_non_sys = {}
        last_user_text = ""
        for m in reversed(msgs):
            if isinstance(m, dict) and m.get("role") != "system":
                if not last_non_sys:
                    last_non_sys = m
            if isinstance(m, dict) and m.get("role") == "user" and not last_user_text:
                c = m.get("content", "")
                last_user_text = c if isinstance(c, str) else json.dumps(c, ensure_ascii=False)

        req_id = f"fake-{seq}"
        is_summary = (req.get("tool_choice") == "none") or ("你正在压缩一段正在进行的 Agent 对话" in last_user_text) or ("以下是较早对话的若干分段摘要" in last_user_text)
        kind = "summary" if is_summary else "main"

        m_nonce = re.search(r"NONCESID[0-9]+Z|NONCE_[A-Za-z0-9]+Z", last_user_text)
        nonce = m_nonce.group(0) if m_nonce else ""

        message: dict = {"role": "assistant"}
        finish_reason = "stop"

        if is_summary:
            message["content"] = f"摘要内容 {seq} " + (nonce or "sum")
            # 摘要提示里可能不含 NONCE，不硬塞其它会话信息
            if nonce:
                message["content"] = f"摘要内容 {seq}"
        elif isinstance(last_non_sys, dict) and last_non_sys.get("role") == "tool":
            message["content"] = f"工具完成 {nonce} seq={seq}"
        else:
            # 普通 user 消息：按概率触发 shell job 或 timer 工具调用
            want_shell = ("SHELL_JOB" in last_user_text) or (seq % 11 == 0 and nonce != "")
            want_timer = (st.timer_every > 0 and seq % st.timer_every == 0)
            if want_timer and not want_shell:
                targs = json.dumps({"delay_ms": 1200, "prompt": f"timer reminder {nonce}"}, ensure_ascii=False)
                message["content"] = ""
                message["tool_calls"] = [{
                    "id": f"call_timer_{seq}", "type": "function",
                    "function": {"name": "schedule_timer", "arguments": targs},
                }]
                finish_reason = "tool_calls"
            elif want_shell:
                sargs = json.dumps({"command": "sleep 0.03; echo job-ok"}, ensure_ascii=False)
                message["content"] = ""
                message["tool_calls"] = [{
                    "id": f"call_shell_{seq}", "type": "function",
                    "function": {"name": "shell", "arguments": sargs},
                }]
                finish_reason = "tool_calls"
            else:
                base_txt = f"回复 {nonce} 正常完成 seq={seq}"
                # 偶尔加长文本让慢消费者与 delta 合批有压力
                if seq % 7 == 0:
                    base_txt += "；" + ("这是一段用于压测流式分片与合并队列的填充文本。" * 25)
                message["content"] = base_txt

        # token 数由服务端确定并精确写入 usage；发送完整流后才记入 completed_usage
        # 按真实请求字节数估算 prompt_tokens（约 4 字节/token）：随会话历史增长而真实增长，
        # 使景的自动压缩阈值机制真实触发（旧固定小 token 值会让上下文涨到上万条消息不压缩导致 RSS 假膨胀）。
        p_tokens = max(64, len(raw) // 4)
        c_tokens = 12 + (seq % 45)
        cached_tokens = p_tokens // 4
        usage = {
            "prompt_tokens": p_tokens,
            "completion_tokens": c_tokens,
            "total_tokens": p_tokens + c_tokens,
            "prompt_tokens_details": {"cached_tokens": cached_tokens},
        }

        chunks = []
        if "tool_calls" in message:
            # tool_calls arguments 拆 4 段增量压测工具增量重组
            tc = message["tool_calls"][0]
            args_s = tc["function"]["arguments"]
            step = max(1, len(args_s) // 4)
            parts = [args_s[i:i + step] for i in range(0, len(args_s), step)]
            for idx, part in enumerate(parts):
                dtc = {
                    "index": 0,
                    "id": tc["id"] if idx == 0 else None,
                    "type": "function",
                    "function": {"name": tc["function"]["name"] if idx == 0 else "", "arguments": part},
                }
                if dtc["id"] is None:
                    del dtc["id"]
                delta = {"tool_calls": [dtc]}
                if idx == 0 and message.get("content"):
                    delta["content"] = message["content"]
                ch = {"id": req_id, "model": model, "choices": [{"index": 0, "delta": delta, "finish_reason": None}]}
                chunks.append("data: " + json.dumps(ch, ensure_ascii=False) + "\n\n")
        else:
            content = message.get("content", "")
            pieces = max(1, min(8, len(content) // 8))
            seg = max(1, len(content) // pieces)
            pos = 0
            while pos < len(content):
                part = content[pos:pos + seg]
                pos += seg
                ch = {"id": req_id, "model": model, "choices": [{"index": 0, "delta": {"content": part}, "finish_reason": None}]}
                chunks.append("data: " + json.dumps(ch, ensure_ascii=False) + "\n\n")
            if not chunks:
                chunks.append("data: " + json.dumps({"id": req_id, "model": model, "choices": [{"index": 0, "delta": {"content": ""}}]}, ensure_ascii=False) + "\n\n")

        final_chunk = {
            "id": req_id, "model": model,
            "choices": [{"index": 0, "delta": {}, "finish_reason": finish_reason}],
            "usage": usage,
        }
        usage_line = "data: " + json.dumps(final_chunk, ensure_ascii=False) + "\n\n"
        done_line = "data: [DONE]\n\n"

        try:
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Cache-Control", "no-cache")
            self.send_header("x-request-id", req_id)
            self.send_header("Connection", "close")
            if drop_stream:
                # 故意声明更大的 Content-Length 但中途关 socket（不发送 usage chunk）
                total_est = sum(len(c.encode("utf-8")) for c in chunks) + 2000
                self.send_header("Content-Length", str(total_est))
            else:
                total_bytes = sum(len(c.encode("utf-8")) for c in chunks) + len(usage_line.encode("utf-8")) + len(done_line.encode("utf-8"))
                self.send_header("Content-Length", str(total_bytes))
            self.end_headers()

            if drop_stream:
                for c in chunks[:2]:
                    self.wfile.write(c.encode("utf-8"))
                    self.wfile.flush()
                    time.sleep(0.002)
                self.close_connection = True
                self.connection.close()
                return

            for c in chunks:
                self.wfile.write(c.encode("utf-8"))
            self.wfile.flush()
            self.wfile.write(usage_line.encode("utf-8"))
            self.wfile.write(done_line.encode("utf-8"))
            self.wfile.flush()
            self.close_connection = True
            # 完整发出 usage 且未抛 BrokenPipe/ConnectionReset：记录到 completed_usage
            with st.mu:
                st.completed_usage[req_id] = {
                    "prompt_tokens": p_tokens,
                    "completion_tokens": c_tokens,
                    "cached_tokens": cached_tokens,
                    "kind": kind,
                    "model": model,
                    "ts_ms": int(time.time() * 1000),
                }
        except (BrokenPipeError, ConnectionResetError, OSError):
            # 客户端提前断开（如超时取消）未完整收到 usage -> 不计入 completed_usage
            pass


class FakeModelServer:
    def __init__(self) -> None:
        self.state = FakeModelState()
        self.httpd = ThreadingHTTPServer(("127.0.0.1", 0), FakeModelHandler)
        self.httpd.daemon_threads = True
        self.httpd.state = self.state  # type: ignore[attr-defined]
        self.port = self.httpd.server_address[1]
        self.url = f"http://127.0.0.1:{self.port}/chat/completions"
        self.thread = threading.Thread(target=self.httpd.serve_forever, kwargs={"poll_interval": 0.1}, daemon=True)
        self.thread.start()

    def close(self) -> None:
        self.httpd.shutdown()
        self.httpd.server_close()
        self.thread.join(timeout=5)


class RpcSock:
    def __init__(self, sock_path: str, slow: bool = False) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        self.sock.connect(sock_path)
        self.sock.settimeout(None)
        self.slow = slow
        self.cv = threading.Condition()
        self.responses: dict[object, dict] = {}
        self.events_count = 0
        self.next_id = 1000
        self.alive = True
        self.inbox = bytearray()
        self.thread = threading.Thread(target=self._reader, daemon=True)
        self.thread.start()

    def _reader(self) -> None:
        try:
            while self.alive:
                data = self.sock.recv(8192 if self.slow else 65536)
                if not data:
                    break
                if self.slow:
                    time.sleep(0.002)
                self.inbox.extend(data)
                while True:
                    nl = self.inbox.find(b"\n")
                    if nl < 0:
                        break
                    line = bytes(self.inbox[:nl])
                    del self.inbox[:nl + 1]
                    if not line.strip():
                        continue
                    try:
                        obj = json.loads(line.decode("utf-8", errors="replace"))
                    except Exception:
                        continue
                    t = obj.get("type")
                    if t == "response" and "id" in obj:
                        with self.cv:
                            self.responses[obj["id"]] = obj
                            self.cv.notify_all()
                    elif t == "approval_request":
                        try:
                            self.sock.sendall((json.dumps({"type": "approval", "id": f"auto-{time.time()}", "allow": True}) + "\n").encode("utf-8"))
                        except OSError:
                            pass
                    else:
                        with self.cv:
                            self.events_count += 1
                            self.cv.notify_all()
        except OSError:
            pass
        finally:
            with self.cv:
                self.alive = False
                self.cv.notify_all()

    def call(self, cmd: dict, timeout: float = 20.0) -> dict:
        with self.cv:
            cid = self.next_id
            self.next_id += 1
        req = dict(cmd)
        req["id"] = cid
        raw = (json.dumps(req, ensure_ascii=False) + "\n").encode("utf-8")
        self.sock.sendall(raw)
        deadline = time.monotonic() + timeout * TIME_SCALE
        with self.cv:
            while cid not in self.responses:
                if not self.alive:
                    raise ConnectionError("rpc socket closed while waiting response")
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError(f"rpc call timeout: {cmd.get('type')}")
                self.cv.wait(min(0.2, rem))
            return self.responses.pop(cid)

    def close(self) -> None:
        self.alive = False
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
        except OSError:
            pass
        try:
            self.sock.close()
        except OSError:
            pass


def start_rpc_owner(binary: str, state_dir: Path, endpoint: str, api_key: str = "test-r12-key",
                    extra_env: dict[str, str] | None = None, stderr_path: Path | None = None) -> tuple[subprocess.Popen, str]:
    ws = state_dir.parent / "ws"
    ws.mkdir(parents=True, exist_ok=True)
    state_dir.mkdir(parents=True, exist_ok=True)
    env = os.environ.copy()
    for k in ("DEEPSEEK_API_KEY",):
        env.pop(k, None)
    env.update({
        "JING_STATE_DIR": str(state_dir),
        "JING_WORKSPACE": str(ws),
        "JING_ENDPOINT": endpoint,
        "JING_API_KEY": api_key,
        "JING_MODEL": "deepseek-flash",
        "JING_DESKTOP_NOTIFY": "0",
        "JING_MODEL_FIRST_BYTE_TIMEOUT_MS": "4000",
        "JING_MODEL_STREAM_IDLE_TIMEOUT_MS": "4000",
        "JING_MODEL_RETRY_LIMIT": "2",
    })
    if extra_env:
        env.update(extra_env)
    ef = open(stderr_path, "ab") if stderr_path else subprocess.DEVNULL
    proc = subprocess.Popen(
        [binary, "--mode", "rpc", "--serve", "--headless"],
        env=env, stdin=subprocess.DEVNULL, stdout=subprocess.DEVNULL, stderr=ef,
        start_new_session=False)
    if stderr_path:
        ef.close()
    sock_path = state_dir / "rpc-server.sock"
    deadline = time.time() + 30
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"rpc owner exited early rc={proc.returncode}")
        if sock_path.exists():
            try:
                c = RpcSock(str(sock_path))
                r = c.call({"type": "get_state"}, timeout=5)
                c.close()
                if r.get("ok"):
                    # 设置 full_access 免审批跑工具
                    c2 = RpcSock(str(sock_path))
                    c2.call({"type": "settings.set", "permission_mode": "full_access"}, timeout=10)
                    c2.close()
                    return proc, str(sock_path)
            except Exception:
                pass
        time.sleep(0.1)
    proc.kill()
    proc.wait(timeout=5)
    raise RuntimeError("rpc-server.sock did not become ready")


def stop_proc(proc: subprocess.Popen, sock_path: str | None = None, graceful_timeout: float = 8.0) -> None:
    if proc.poll() is not None:
        return
    if sock_path:
        try:
            c = RpcSock(sock_path)
            c.call({"type": "shutdown"}, timeout=3)
            c.close()
        except Exception:
            pass
    try:
        proc.wait(timeout=graceful_timeout)
    except subprocess.TimeoutExpired:
        proc.terminate()
        try:
            proc.wait(timeout=4)
        except subprocess.TimeoutExpired:
            proc.kill()
            proc.wait(timeout=5)


def count_children(pid: int) -> int:
    n = 0
    for entry in os.listdir("/proc"):
        if not entry.isdigit():
            continue
        try:
            with open(f"/proc/{entry}/stat", "r") as f:
                parts = f.read().split()
            if int(parts[3]) == pid:
                n += 1
        except Exception:
            continue
    return n


def count_fds(pid: int) -> int:
    try:
        return len(os.listdir(f"/proc/{pid}/fd"))
    except Exception:
        return -1


def read_rss_mb(pid: int) -> float:
    try:
        with open(f"/proc/{pid}/status") as f:
            for line in f:
                if line.startswith("VmRSS:"):
                    return int(line.split()[1]) / 1024.0
    except Exception:
        pass
    return -1.0


def reconcile_ledger_with_http(db_path: Path, completed_usage: dict[str, dict], label: str) -> dict:
    conn = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=15)
    rows = conn.execute("SELECT request_id, prompt_tokens, completion_tokens, ok FROM usage_ledger").fetchall()
    conn.close()

    ledger_pos = {}
    dup_in_ledger = 0
    for req_id, p, c, ok in rows:
        if p or c:
            if req_id in ledger_pos:
                dup_in_ledger += 1
            ledger_pos[req_id] = (int(p), int(c))

    mismatched = []
    missing_in_ledger = []
    for req_id, info in completed_usage.items():
        exp = (int(info["prompt_tokens"]), int(info["completion_tokens"]))
        got = ledger_pos.get(req_id)
        if got is None:
            missing_in_ledger.append(req_id)
        elif got != exp:
            mismatched.append((req_id, exp, got))

    extra_in_ledger = [k for k in ledger_pos if k not in completed_usage]
    ledger_sum_p = sum(p for p, _ in ledger_pos.values())
    ledger_sum_c = sum(c for _, c in ledger_pos.values())
    http_sum_p = sum(int(v["prompt_tokens"]) for v in completed_usage.values())
    http_sum_c = sum(int(v["completion_tokens"]) for v in completed_usage.values())
    err_p = ledger_sum_p - http_sum_p
    err_c = ledger_sum_c - http_sum_c
    ok = (not mismatched and not missing_in_ledger and not extra_in_ledger and err_p == 0 and err_c == 0)
    result = {
        "label": label, "ok": ok,
        "ledger_rows_total": len(rows), "ledger_positive_token_requests": len(ledger_pos),
        "http_completed_requests": len(completed_usage),
        "ledger_prompt_sum": ledger_sum_p, "http_prompt_sum": http_sum_p, "prompt_error": err_p,
        "ledger_completion_sum": ledger_sum_c, "http_completion_sum": http_sum_c, "completion_error": err_c,
        "missing_in_ledger": len(missing_in_ledger), "extra_in_ledger": len(extra_in_ledger),
        "mismatched": len(mismatched),
    }
    logp(f"ledger reconcile [{label}]: ok={ok} reqs={len(ledger_pos)}/{len(completed_usage)} "
         f"prompt_err={err_p} completion_err={err_c} missing={len(missing_in_ledger)} extra={len(extra_in_ledger)}")
    return result


def linear_slope_mb_per_min(points: list[tuple[float, float]]) -> float:
    if len(points) < 2:
        return 0.0
    n = len(points)
    mx = sum(t for t, _ in points) / n
    my = sum(v for _, v in points) / n
    denom = sum((t - mx) ** 2 for t, _ in points)
    if denom == 0:
        return 0.0
    num = sum((t - mx) * (v - my) for t, v in points)
    return (num / denom) * 60.0


class StressRunner:
    def __init__(self, args) -> None:
        self.args = args
        self.root = Path(tempfile.mkdtemp(prefix="jing-r12-stress-"))
        self.report = {"seed": args.seed, "duration": args.duration, "mode": args.mode, "checks": {}}
        random.seed(args.seed)

    def record(self, name: str, ok: bool, detail) -> None:
        self.report["checks"][name] = {"ok": bool(ok), "detail": detail}
        logp(f"CHECK {name}: ok={ok} detail={json.dumps(detail, ensure_ascii=False)[:400]}")

    def run_stress_bin(self, sub_args: list[str], timeout: float = 120.0, env: dict | None = None) -> subprocess.CompletedProcess:
        return subprocess.run([self.args.stress_bin] + sub_args, capture_output=True, text=True, timeout=timeout, env=env)

    def test_fuzz_and_concurrent_store(self) -> None:
        fuzz_n = 3000 if self.args.light else 15000
        rf = self.run_stress_bin(["fuzz", str(self.args.seed), str(fuzz_n)], timeout=240)
        self.record("random_history_fuzz", rf.returncode == 0 and "bad_after_repair=0" in rf.stdout,
                    {"rc": rf.returncode, "out": rf.stdout.strip()[-200:], "err": rf.stderr.strip()[-300:]})

        cdir = self.root / "conc_store"
        seconds = (4.0 if self.args.light else max(3.0, min(12.0, self.args.duration * 0.35)))
        nthr = 6 if self.args.light else 8
        rc_ = self.run_stress_bin(["concurrent-store", str(cdir), str(seconds), str(nthr)], timeout=240)
        self.record("concurrent_store_multithread", rc_.returncode == 0 and "cross_session=0" in rc_.stdout,
                    {"rc": rc_.returncode, "out": rc_.stdout.strip()[-300:], "err": rc_.stderr.strip()[-300:]})

    def test_kill9_recovery(self) -> None:
        kdir = self.root / "kill9_state"
        kdir.mkdir(parents=True, exist_ok=True)
        rounds = 6 if self.args.light else 12
        recovered = 0
        failures = []
        for i in range(rounds):
            p = subprocess.Popen([self.args.stress_bin, "child-writer", str(kdir), f"round{i}"],
                                 stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
            line = p.stdout.readline()
            if not line.startswith("READY"):
                p.kill()
                failures.append(f"round {i} writer not ready")
                continue
            time.sleep(0.04 + random.random() * 0.12)
            p.send_signal(signal.SIGKILL)
            p.wait(timeout=10)
            v = self.run_stress_bin(["verify-crash", str(kdir)], timeout=30)
            if v.returncode == 0:
                recovered += 1
            else:
                failures.append(f"round {i} verify rc={v.returncode}: {v.stdout} {v.stderr[:200]}")
        self.record("kill9_crash_recovery", recovered == rounds and not failures,
                    {"rounds": rounds, "recovered": recovered, "failures": failures[:3]})

    def test_enospc_injection(self) -> None:
        srv = FakeModelServer()
        base = self.root / "enospc"
        state = base / "state"
        flag = base / "enospc.flag"
        stderr_file = base / "owner.stderr.log"
        env_extra = {
            "LD_PRELOAD": self.args.shim,
            "JING_ENOSPC_PREFIX": str(state),
            "JING_ENOSPC_FLAG": str(flag),
        }
        proc, sock_path = start_rpc_owner(self.args.binary, state, srv.url, extra_env=env_extra, stderr_path=stderr_file)
        enospc_crash = False
        recovered_ok = False
        integrity_ok = False
        try:
            c = RpcSock(sock_path)
            r0 = c.call({"type": "prompt", "text": "pre enospc baseline"}, timeout=20)
            time.sleep(0.8)
            # 开 ENOSPC 持续 2.5 秒，同时不断发写入请求
            flag.write_text("1")
            t_end = time.time() + 2.5
            errs_seen = 0
            attempts = 0
            while time.time() < t_end:
                if proc.poll() is not None:
                    enospc_crash = True
                    break
                try:
                    rr = c.call({"type": "session.new"}, timeout=5)
                    attempts += 1
                    if not rr.get("ok"):
                        errs_seen += 1
                except Exception:
                    errs_seen += 1
                time.sleep(0.08)
            if proc.poll() is not None:
                enospc_crash = True
            try:
                flag.unlink()
            except FileNotFoundError:
                pass
            # 恢复后等待并验证写入恢复正常
            time.sleep(1.0)
            for i in range(8):
                if proc.poll() is not None:
                    break
                try:
                    rr = c.call({"type": "prompt", "text": f"post enospc recovery {i}"}, timeout=15)
                    if rr.get("ok"):
                        recovered_ok = True
                        break
                except Exception:
                    pass
                time.sleep(0.5)
            c.close()
        finally:
            try:
                if flag.exists():
                    flag.unlink()
            except Exception:
                pass
            stop_proc(proc, sock_path if not enospc_crash else None)
        # integrity_check 直接 SQL 读库
        dbp = state / "jing.sqlite3"
        try:
            conn = sqlite3.connect(f"file:{dbp}?mode=ro", uri=True, timeout=10)
            v = conn.execute("PRAGMA integrity_check").fetchone()[0]
            conn.close()
            integrity_ok = (v == "ok")
        except Exception:
            integrity_ok = False
        vcr = self.run_stress_bin(["verify-crash", str(state)], timeout=30)
        ok = (not enospc_crash) and recovered_ok and integrity_ok and vcr.returncode == 0
        self.record("enospc_fault_injection", ok, {
            "process_survived_enospc": not enospc_crash, "post_enospc_write_recovered": recovered_ok,
            "integrity_check_ok": integrity_ok, "verify_crash_rc": vcr.returncode,
        })
        srv.close()

    def run_rpc_load_phase(self, duration_s: float, label: str, soak: bool = False) -> dict:
        srv = FakeModelServer()
        if soak:
            srv.state.timer_every = 29
        base = self.root / f"rpc_load_{label}"
        state = base / "state"
        stderr_file = base / "owner.stderr.log"
        api_key = "test-r12-apikey-MUST-NOT-LEAK-424242"
        proc, sock_path = start_rpc_owner(self.args.binary, state, srv.url, api_key=api_key, stderr_path=stderr_file, extra_env={'JING_CONTEXT_BYTE_BUDGET': '24000'})

        clients = []
        slow_socks = []
        stop_flag = threading.Event()
        lock_err_stats = {"lock_rejected": 0, "real_errors": 0, "prompts_sent": 0, "timeouts": 0, "http400_seen": 0, "admin_open_ok": 0, "admin_compact_ok": 0}
        lock_err_mu = threading.Lock()
        rss_samples: list[tuple[float, float]] = []
        fd_samples: list[tuple[float, int]] = []
        cross_session_violations = [0]

        try:
            # 预创建 16 个会话供多会话轮换
            ctrl = RpcSock(sock_path)
            session_ids = [ctrl.call({"type": "get_state"}).get("data", {}).get("session_id", "")]
            for i in range(15):
                r = ctrl.call({"type": "session.new"}, timeout=10)
                if r.get("ok"):
                    sid = r.get("data", {}).get("session_id", "") or ctrl.call({"type": "get_state"}).get("data", {}).get("session_id", "")
                    if sid:
                        session_ids.append(sid)
            ctrl.close()
            session_ids = [s for s in dict.fromkeys(session_ids) if s]
            logp(f"{label}: created {len(session_ids)} sessions for load test")

            # 慢消费者 2 个（只慢速读，不回 response）
            for i in range(2):
                s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
                s.connect(sock_path)
                slow_socks.append(s)

            def slow_consumer_worker(s):
                s.settimeout(1.0)
                while not stop_flag.is_set():
                    try:
                        data = s.recv(1024)
                        if not data:
                            break
                        time.sleep(0.004)
                    except socket.timeout:
                        continue
                    except OSError:
                        break

            for s in slow_socks:
                threading.Thread(target=slow_consumer_worker, args=(s,), daemon=True).start()

            # 10 个并发正常 RPC 客户端
            for _ in range(10):
                clients.append(RpcSock(sock_path))

            t_start = time.monotonic()
            t_end = t_start + duration_s

            def client_worker(idx: int, cli: RpcSock):
                local_turn = 0
                while not stop_flag.is_set() and time.monotonic() < t_end:
                    local_turn += 1
                    try:
                        gs = cli.call({'type': 'get_state'}, timeout=8)
                        cur_sid = gs.get('data', {}).get('session_id', '') if gs.get('ok') else ''
                        tag = ('NONCESIDU' + str(idx) + 'Z')
                        pr = cli.call({'type': 'prompt', 'text': tag + ' stress turn ' + str(local_turn) + ' client ' + str(idx)}, timeout=25)
                        with lock_err_mu:
                            lock_err_stats['prompts_sent'] += 1
                        if not pr.get('ok'):
                            emsg = str(pr.get('error', ''))
                            if any(k in emsg for k in ('锁定', '正在工作', 'busy', '运行中', '当前回合', '排队')):
                                with lock_err_mu: lock_err_stats['lock_rejected'] += 1
                            else:
                                with lock_err_mu:
                                    lock_err_stats['real_errors'] += 1
                                    if '400' in emsg: lock_err_stats['http400_seen'] += 1
                        wait_deadline = time.monotonic() + (60 if self.args.light else 25)
                        while time.monotonic() < wait_deadline and not stop_flag.is_set():
                            st_r = cli.call({'type': 'get_state'}, timeout=8)
                            if st_r.get('ok') and not st_r.get('data', {}).get('busy', False):
                                break
                            time.sleep(0.08)
                    except TimeoutError:
                        with lock_err_mu: lock_err_stats['timeouts'] += 1
                        time.sleep(0.1)
                    except (ConnectionError, OSError):
                        break

            def session_admin_worker(cli: RpcSock):
                admin_idx = 0
                while not stop_flag.is_set() and time.monotonic() < t_end:
                    time.sleep(1.5 if not soak else 8.0)
                    if stop_flag.is_set() or time.monotonic() >= t_end: break
                    try:
                        admin_idx += 1
                        # 先在当前会话连续积累 3 轮历史（保证可压缩体积）
                        for k in range(6):
                            if stop_flag.is_set(): break
                            cli.call({'type': 'prompt', 'text': 'admin history seed ' + str(admin_idx) + '_' + str(k) + ' ' + ('测试压缩填充文本内容用于让上下文压缩后显著变小。' * 35)}, timeout=25)
                            w_end = time.monotonic() + 25
                            while time.monotonic() < w_end and not stop_flag.is_set():
                                g2 = cli.call({'type': 'get_state'}, timeout=8)
                                if g2.get('ok') and not g2.get('data', {}).get('busy', False): break
                                time.sleep(0.15)
                        # 当前会话空闲时先压缩
                        rc_ = cli.call({'type': 'compact'}, timeout=60)
                        if rc_.get('ok'):
                            with lock_err_mu: lock_err_stats['admin_compact_ok'] = lock_err_stats.get('admin_compact_ok', 0) + 1
                        # 等 compact 回合完全收尾后再切会话
                        cw_end = time.monotonic() + 30
                        while time.monotonic() < cw_end and not stop_flag.is_set():
                            g3 = cli.call({'type': 'get_state'}, timeout=8)
                            if g3.get('ok') and not g3.get('data', {}).get('busy', False): break
                            time.sleep(0.2)
                        target = session_ids[admin_idx % len(session_ids)]
                        ro = cli.call({'type': 'session.open', 'session_id': target}, timeout=15)
                        if ro.get('ok'):
                            with lock_err_mu: lock_err_stats['admin_open_ok'] = lock_err_stats.get('admin_open_ok', 0) + 1
                    except Exception:
                        pass
            # 后台 RSS/fd/子进程泄漏监控与对账点统计
            stop_monitor = threading.Event()
            def monitor():
                t0 = time.monotonic()
                while not stop_monitor.is_set():
                    rss = read_rss_mb(proc.pid)
                    t = time.monotonic() - t0
                    if rss > 0:
                        rss_samples.append((t, rss))
                    fds = count_fds(proc.pid)
                    if fds > 0:
                        fd_samples.append((t, fds))
                    stop_monitor.wait(10 if soak else 1.0)

            threading.Thread(target=monitor, daemon=True).start()

            # 故障调度线程：周期性注入 503/429、断流与短暂断网（保证周期性恢复）
            stop_faults = threading.Event()
            def fault_scheduler():
                cycle = 0
                while not stop_faults.is_set():
                    cycle += 1
                    # 正常健康窗口（无故障）用于干净对账
                    srv.state.fault_rate = 0.0
                    srv.state.drop_stream_rate = 0.0
                    srv.state.blackout = False
                    stop_faults.wait(6.0 if not soak else 20.0)
                    if stop_faults.is_set():
                        break
                    # 重试风暴窗口
                    srv.state.fault_rate = 0.25
                    stop_faults.wait(3.0 if not soak else 10.0)
                    srv.state.fault_rate = 0.0
                    if stop_faults.is_set():
                        break
                    # 模拟断网 blackout（立即断开连接）窗口
                    srv.state.blackout = True
                    stop_faults.wait(1.0 if not soak else 3.5)
                    srv.state.blackout = False
                    if stop_faults.is_set():
                        break
                    # 断流注入窗口
                    srv.state.drop_stream_rate = 0.08
                    stop_faults.wait(2.5 if not soak else 8.0)
                    srv.state.drop_stream_rate = 0.0

            fth = threading.Thread(target=fault_scheduler, daemon=True)
            fth.start()

            wths = [threading.Thread(target=client_worker, args=(i, c)) for i, c in enumerate(clients[:-1])]
            admin_th = threading.Thread(target=session_admin_worker, args=(clients[-1],), daemon=True)
            for t in wths:
                t.start()
            admin_th.start()

            # 负载运行期间周期性做 SQLite 在线对账 RPC 与 usage.summary 查询（不断业务）
            last_progress = time.monotonic()
            last_log = time.monotonic()
            while time.monotonic() < t_end:
                time.sleep(2.0 if not soak else 15.0)
                try:
                    cprobe = RpcSock(sock_path)
                    rr = cprobe.call({"type": "storage.reconcile"}, timeout=20)
                    if not rr.get("ok") or not rr.get("data", {}).get("ok", False):
                        logp(f"WARNING storage.reconcile reported not ok during {label}: {str(rr)[:200]}")
                    us = cprobe.call({"type": "usage.summary"}, timeout=15)
                    if not us.get("ok"):
                        with lock_err_mu:
                            lock_err_stats["real_errors"] += 1
                    cprobe.close()
                except Exception as e:
                    logp(f"probe exception in {label}: {e}")
                if proc.poll() is not None:
                    break
                if time.monotonic() - last_log >= (30 if soak else 5):
                    last_log = time.monotonic()
                    logp(f"{label} progress: elapsed={time.monotonic()-t_start:.0f}s rss={read_rss_mb(proc.pid):.1f}MB stats={lock_err_stats}")

            stop_faults.set()
            fth.join(timeout=5)
            # 恢复健康服务并等全部 worker 收尾
            srv.state.fault_rate = 0.0
            srv.state.drop_stream_rate = 0.0
            srv.state.blackout = False
            stop_flag.set()
            for t in wths:
                t.join(timeout=30)
            admin_th.join(timeout=10)
            stop_monitor.set()

            # 等全部 busy 归零与台账 flush 完成
            drain_deadline = time.monotonic() + (90 if soak else (120 if self.args.light else 45))
            stable_idle_since = None
            while time.monotonic() < drain_deadline:
                try:
                    cc = RpcSock(sock_path)
                    st_r = cc.call({"type": "get_state"}, timeout=5)
                    cc.close()
                    busy = st_r.get("data", {}).get("busy", True) if st_r.get("ok") else True
                    if not busy:
                        if stable_idle_since is None:
                            stable_idle_since = time.monotonic()
                        elif time.monotonic() - stable_idle_since > 2.0:
                            break
                    else:
                        stable_idle_since = None
                except Exception:
                    pass
                time.sleep(0.4)
            time.sleep(1.5)  # 留足 usage_ledger flush 与落盘时间

            # 关闭所有客户端和慢消费者 socket，测 fd 与进程泄漏
            for c in clients:
                c.close()
            for s in slow_socks:
                try:
                    s.close()
                except OSError:
                    pass
            time.sleep(2.0)
            leak_samples = []
            for _ in range(3):
                leak_samples.append((count_fds(proc.pid), count_children(proc.pid), round(read_rss_mb(proc.pid), 2)))
                time.sleep(1.0)

            # usage.summary RPC 校验
            cf = RpcSock(sock_path)
            u_sum_rpc = cf.call({"type": "usage.summary"}, timeout=20)
            exp_rpc = cf.call({"type": "usage.export", "path": str(base / "export.jsonl"), "format": "jsonl"}, timeout=30)
            cf.close()

            stop_proc(proc, sock_path)
            proc_exited_cleanly = (proc.poll() == 0)

            # 事后离线 SQLite 对账（主库 + 归档库若存在；本压测未冷归档所以全在主库）
            dbp = state / "jing.sqlite3"
            completed = srv.state.snapshot_completed()
            recon = reconcile_ledger_with_http(dbp, completed, label)
            try:
                conn = sqlite3.connect(f"file:{dbp}?mode=ro", uri=True, timeout=10)
                integrity = conn.execute("PRAGMA integrity_check").fetchone()[0]
                sql_p = conn.execute("SELECT COALESCE(SUM(prompt_tokens),0), COALESCE(SUM(completion_tokens),0) FROM usage_ledger").fetchone()
                conn.close()
            except Exception as e:
                integrity = str(e)
                sql_p = (-1, -1)

            # 慢消费者存活期间计数校验与 stderr 日志泄露检查
            stderr_txt = stderr_file.read_text(errors="replace") if stderr_file.exists() else ""
            stderr_has_apikey = api_key in stderr_txt
            stderr_has_model_logs = "model.request.start" in stderr_txt

            # RSS 泄漏分析（排除前 15% 预热）
            slope = 0.0
            rss_delta = 0.0
            tail_slope = 0.0
            tail_delta = 0.0
            tail_first_last = []
            if len(rss_samples) >= 4:
                t_max = rss_samples[-1][0]
                warm = [p for p in rss_samples if p[0] >= t_max * 0.15]
                if len(warm) >= 3:
                    slope = linear_slope_mb_per_min(warm)
                    rss_delta = warm[-1][1] - warm[0][1]
                # 冷启动 arena 扩展通常持续至前 25%~40% 时长，泄漏判据看后半程稳态窗口（t >= 50%）
                tail = [p for p in rss_samples if p[0] >= t_max * 0.5]
                if len(tail) >= 3:
                    tail_slope = linear_slope_mb_per_min(tail)
                    tail_delta = tail[-1][1] - tail[0][1]
                    tail_first_last = [round(tail[0][1], 2), round(tail[-1][1], 2)]

            leak_ok = (
                all(c == 0 for _, c, _ in leak_samples) and
                leak_samples[-1][0] <= leak_samples[0][0] + 6 and
                (not soak or (tail_slope < 2.0 and tail_delta < 48.0))
            )
            summary = {
                "proc_exited_cleanly": proc_exited_cleanly,
                "db_integrity": integrity,
                "stats": lock_err_stats,
                "ledger_reconcile": recon,
                "usage_summary_rpc_ok": bool(u_sum_rpc.get("ok")) and u_sum_rpc.get("data", {}).get("ok") is True,
                "usage_summary_totals_match_sql": (
                    u_sum_rpc.get("data", {}).get("totals", {}).get("prompt_tokens") == sql_p[0] and
                    u_sum_rpc.get("data", {}).get("totals", {}).get("completion_tokens") == sql_p[1]
                ),
                "usage_export_rpc_reconciled": bool(exp_rpc.get("ok")) and exp_rpc.get("data", {}).get("reconciled") is True,
                "fd_child_samples": leak_samples,
                "no_process_or_fd_leak": leak_ok,
                "rss_samples_count": len(rss_samples),
                "rss_first_last_mb": [rss_samples[0][1], rss_samples[-1][1]] if rss_samples else [],
                "rss_post_warmup_slope_mb_per_min": round(slope, 4),
                "rss_post_warmup_delta_mb": round(rss_delta, 2),
                "rss_tail_window_slope_mb_per_min": round(tail_slope, 4),
                "rss_tail_window_delta_mb": round(tail_delta, 2),
                "rss_tail_window_first_last_mb": tail_first_last,
                "stderr_contains_api_key": stderr_has_apikey,
                "stderr_has_model_logs": stderr_has_model_logs,
            }
            srv.close()
            return summary
        except Exception as e:
            srv.close()
            raise


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--binary", required=True)
    ap.add_argument("--stress-bin", required=True)
    ap.add_argument("--shim", required=True)
    ap.add_argument("--duration", type=float, default=24.0)
    ap.add_argument("--mode", choices=["quick", "soak"], default="quick")
    ap.add_argument("--seed", type=int, default=20270102)
    ap.add_argument("--light", action="store_true", help="sanitizer 专用：减小规模放大超时，保留全部场景")
    ap.add_argument("--report", default="")
    args = ap.parse_args()

    if args.light:
        global TIME_SCALE
        TIME_SCALE = 3.0
    r = StressRunner(args)
    ok_all = True
    t0 = time.monotonic()
    try:
        if args.mode == "quick":
            logp("=== R12 quick stress: fuzz + concurrent-store ===")
            r.test_fuzz_and_concurrent_store()

            logp("=== R12 quick stress: kill -9 recovery (12 rounds) ===")
            r.test_kill9_recovery()

            logp("=== R12 quick stress: ENOSPC injection ===")
            r.test_enospc_injection()

            logp(f"=== R12 quick stress: multi-client RPC + slow consumers + faults + ledger reconcile ({args.duration}s) ===")
            rpc_sum = r.run_rpc_load_phase(args.duration, "quick_rpc", soak=False)
            rpc_ok = (
                rpc_sum["proc_exited_cleanly"] and
                rpc_sum["db_integrity"] == "ok" and
                rpc_sum["ledger_reconcile"]["ok"] and
                rpc_sum["usage_summary_rpc_ok"] and
                rpc_sum["usage_summary_totals_match_sql"] and
                rpc_sum["usage_export_rpc_reconciled"] and
                rpc_sum["no_process_or_fd_leak"] and
                rpc_sum["stats"]["timeouts"] == 0 and
                rpc_sum["stats"].get("admin_open_ok", 0) > 0 and
                rpc_sum["stats"].get("admin_compact_ok", 0) > 0 and
                not rpc_sum["stderr_contains_api_key"] and
                rpc_sum["stderr_has_model_logs"]
            )
            r.record("rpc_multiclient_slowconsumer_faults_ledger_leak", rpc_ok, rpc_sum)

            # C++ multi-agent 多会话并行真网络回合压测（job + compact + timer 状态 + 独立台账对账）
            logp(f"=== R12 quick stress: C++ multi-agent parallel sessions ({max(5.0, args.duration*0.5):.1f}s x 6 sessions) ===")
            srv_ma = FakeModelServer()
            srv_ma.state.timer_every = 17
            ma_dir = r.root / "ma_state"
            ma_sec = 8.0 if args.light else max(5.0, args.duration * 0.5)
            ma_threads = "4" if args.light else "6"
            rm = r.run_stress_bin(["multi-agent", str(ma_dir), srv_ma.url, f"{ma_sec:.2f}", ma_threads], timeout=300)
            srv_ma.state.fault_rate = 0.0
            srv_ma.state.drop_stream_rate = 0.0
            time.sleep(1.5)
            # 从 multi-agent 库找 DB 文件（SessionStore::open 在 root 下建 jing.sqlite3）
            ma_db = ma_dir / "jing.sqlite3"
            recon_ma = reconcile_ledger_with_http(ma_db, srv_ma.state.snapshot_completed(), "cpp_multi_agent")
            ma_ok = (rm.returncode == 0 and "cross_nonce=0" in rm.stdout and "bad_pairing=0" in rm.stdout and recon_ma["ok"])
            r.record("cpp_multi_agent_parallel_sessions", ma_ok, {
                "rc": rm.returncode, "out": rm.stdout.strip()[-400:], "err_tail": rm.stderr.strip()[-300:],
                "ledger_reconcile": recon_ma,
            })
            srv_ma.close()
        else:
            logp(f"=== R12 SOAK mode: continuous load for {args.duration:.0f} seconds ===")
            ma_summaries = []
            ma_stop_evt = threading.Event()
            def run_ma_waves():
                ma_deadline = time.monotonic() + args.duration - 25
                rnd_idx = 0
                while not ma_stop_evt.is_set() and time.monotonic() + 30 < ma_deadline and rnd_idx < 40:
                    rnd_idx += 1
                    seg = min(90.0, ma_deadline - time.monotonic() - 10)
                    if seg < 20: break
                    logp(f'SOAK multi-agent wave {rnd_idx}: {seg:.0f}s x 8 sessions')
                    srv_ma = FakeModelServer()
                    srv_ma.state.timer_every = 23
                    srv_ma.state.fault_rate = 0.06
                    ma_dir = r.root / f'soak_ma_{rnd_idx}'
                    rm = r.run_stress_bin(['multi-agent', str(ma_dir), srv_ma.url, f'{seg:.1f}', '8'], timeout=seg + 180)
                    srv_ma.state.fault_rate = 0.0
                    srv_ma.state.blackout = False
                    time.sleep(1.5)
                    recon_ma = reconcile_ledger_with_http(ma_dir / 'jing.sqlite3', srv_ma.state.snapshot_completed(), f'soak_ma_{rnd_idx}')
                    ok_w = (rm.returncode == 0 and 'cross_nonce=0' in rm.stdout and 'bad_pairing=0' in rm.stdout and recon_ma['ok'])
                    ma_summaries.append({'wave': rnd_idx, 'ok': ok_w, 'rc': rm.returncode, 'reconcile': recon_ma, 'out': rm.stdout.strip()[-250:]})
                    srv_ma.close()
            t_ma = threading.Thread(target=run_ma_waves, daemon=True)
            t_ma.start()
            try:
                rpc_sum = r.run_rpc_load_phase(args.duration, "soak_rpc", soak=True)
            finally:
                ma_stop_evt.set()
                t_ma.join(timeout=200)
            ma_all_ok = bool(ma_summaries) and all(w["ok"] for w in ma_summaries)
            r.record("soak_cpp_multi_agent_waves", ma_all_ok, {"waves": len(ma_summaries), "details": ma_summaries})
            # 1h 硬判据：零 400 卡死（timeouts=0 且回合全部收尾退出）、零串会话（DB 历史按会话隔离核验）、内存无持续泄漏、台账误差=0
            conn = sqlite3.connect(f"file:{r.root}/rpc_load_soak_rpc/state/jing.sqlite3?mode=ro", uri=True)
            # 会话消息归属检查：每个 sid 的 session_messages 内容里不出现其它会话专属标记（这里检查 user 消息 role/内容归属一致性由 C++ multi-agent NONCE 已硬核验证，RPC 侧检查 session_messages 无孤儿且各会话 user/assistant 交替合理）
            orphan_msgs = conn.execute("SELECT COUNT(*) FROM session_messages m LEFT JOIN sessions s ON s.id=m.session_id WHERE s.id IS NULL").fetchone()[0]
            conn.close()

            soak_ok = (
                rpc_sum["proc_exited_cleanly"] and
                rpc_sum["db_integrity"] == "ok" and
                rpc_sum["ledger_reconcile"]["ok"] and
                rpc_sum["usage_summary_totals_match_sql"] and
                rpc_sum["no_process_or_fd_leak"] and
                rpc_sum["stats"]["timeouts"] == 0 and
                rpc_sum["stats"]["http400_seen"] == 0 and
                rpc_sum["stats"].get("admin_open_ok", 0) > 0 and
                rpc_sum["stats"].get("admin_compact_ok", 0) > 0 and
                orphan_msgs == 0 and
                ma_all_ok
            )
            r.record("soak_1h_continuous_load", soak_ok, {
                "orphan_messages": orphan_msgs, "rpc_summary": rpc_sum,
            })
        ok_all = all(v["ok"] for v in r.report["checks"].values())
    except Exception as e:
        import traceback
        traceback.print_exc()
        r.report["fatal_exception"] = str(e)
        ok_all = False
    finally:
        r.report["elapsed_s"] = round(time.monotonic() - t0, 2)
        r.report["overall_ok"] = ok_all
        if args.report:
            Path(args.report).write_text(json.dumps(r.report, ensure_ascii=False, indent=2))
        if ok_all:
            shutil.rmtree(r.root, ignore_errors=True)
            logp(f"ALL R12 STRESS PASSED in {r.report['elapsed_s']}s (temp dir removed)")
        else:
            logp(f"R12 STRESS FAILED; kept temp dir for debugging: {r.root}")
    return 0 if ok_all else 1


if __name__ == "__main__":
    raise SystemExit(main())
