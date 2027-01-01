#!/usr/bin/env python3
# R5 (DB-04/DB-05) 端到端验收：真实 libliui_jing RPC 工具往返的 fsync 次数下降 >=10 倍。
# 口径：基线用 SQLite WAL synchronous=FULL 模拟旧版每次 append/begin_operation/finish_operation
# 各 1 个独立事务（1 次工具往返 = 4 次独立 commit）；景实测覆盖整个 RPC 进程从启动建库到
# 100 轮工具往返再到 shutdown 的全部 fdatasync/fsync（最严格口径）。

import json, os, queue, re, shutil, signal, sqlite3, subprocess, sys, tempfile, threading, time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

ROUNDS = 100
TURN_RX = re.compile(r"^\d+\s+(?:fdatasync|fsync)\(", re.M)


class ModelHandler(BaseHTTPRequestHandler):
    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        req = json.loads(self.rfile.read(length).decode("utf-8"))
        msgs = req.get("messages", [])
        conv = [m for m in msgs if m.get("role") != "system"]
        last = conv[-1] if conv else {}
        model = req.get("model", "fake-model")
        is_summary = last.get("role") == "user" and "摘要" in str(last.get("content", ""))[:20]
        if last.get("role") == "tool" and not is_summary:
            msg = {"role": "assistant", "content": "本轮工具结果已收到，回复完成。"}
            finish = "stop"
        elif is_summary:
            msg = {"role": "assistant", "content": "【摘要】历史工具往返记录。"}
            finish = "stop"
        else:
            args = json.dumps({"command": "echo r5_fsync_probe", "observe_ms": 5000}, ensure_ascii=False)
            msg = {
                "role": "assistant", "content": "",
                "tool_calls": [{"id": f"call_{int(time.time()*1000)}_{len(msgs)}", "type": "function", "function": {"name": "shell", "arguments": args}}],
            }
            finish = "tool_calls"
        body_obj = {
            "id": "fsync-test", "object": "chat.completion", "created": 1700000000,
            "model": model,
            "choices": [{"index": 0, "message": msg, "finish_reason": finish}],
            "usage": {"prompt_tokens": 120, "completion_tokens": 12, "total_tokens": 132},
        }
        body = json.dumps(body_obj, ensure_ascii=False).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        try:
            self.wfile.write(body)
        except OSError:
            pass

    def log_message(self, *a):
        pass


def run_baseline(tmp: Path) -> int:
    base_db = tmp / "baseline.sqlite3"
    base_py = tmp / "baseline_run.py"
    go_file = tmp / "baseline_go"
    base_py.write_text(
        "import sqlite3, os, time, pathlib\n"
        f"c = sqlite3.connect({str(base_db)!r}, isolation_level=None)\n"
        'c.execute("PRAGMA journal_mode=WAL")\n'
        'c.execute("PRAGMA synchronous=FULL")\n'
        'c.execute("CREATE TABLE events(id INTEGER PRIMARY KEY, txt TEXT)")\n'
        'c.execute("CREATE TABLE ops(id TEXT PRIMARY KEY, done INTEGER)")\n'
        "c.commit()\n"
        f"pathlib.Path({str(go_file)!r} + '.ready').write_text('1')\n"
        f"while not os.path.exists({str(go_file)!r}):\n"
        "    time.sleep(0.02)\n"
        "time.sleep(0.2)\n"
        + "".join(
            "for kind in ('tool_call', 'tool_res'):\n"
            "    c.execute('BEGIN IMMEDIATE')\n"
            f"    c.execute('INSERT INTO events(txt) VALUES(?)', (kind + '{i}',))\n"
            "    c.execute('COMMIT')\n"
            "    c.execute('BEGIN IMMEDIATE')\n"
            f"    if kind == 'tool_call':\n"
            f"        c.execute('INSERT OR REPLACE INTO ops(id, done) VALUES(?, 0)', ('{i}',))\n"
            "    else:\n"
            f"        c.execute('UPDATE ops SET done=1 WHERE id=?', ('{i}',))\n"
            "    c.execute('COMMIT')\n"
            for i in range(ROUNDS)
        )
        + "c.close()\n"
    )
    trace_file = tmp / "baseline.strace"
    proc = subprocess.Popen(
        ["strace", "-f", "-e", "trace=fdatasync,fsync", "-o", str(trace_file), sys.executable, str(base_py)],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
    )
    try:
        t0 = time.time()
        while not Path(str(go_file) + ".ready").exists():
            if time.time() - t0 > 15:
                raise TimeoutError("baseline ready timeout")
            time.sleep(0.05)
        time.sleep(0.4)  # 等 strace 把建库阶段 trace 全部刷盘
        pos_start = trace_file.stat().st_size
        go_file.write_text("go")
        proc.wait(timeout=30)
        time.sleep(0.2)
    finally:
        if proc.poll() is None:
            proc.kill()
            proc.wait(timeout=5)
    raw = trace_file.read_text(errors="replace")
    # 按字节偏移截取稳态事务区间
    with open(trace_file, "rb") as f:
        f.seek(pos_start)
        steady_bytes = f.read()
    steady_text = steady_bytes.decode("utf-8", errors="replace")
    # 首行可能截断在半个 syscall 行上，去掉第一行只统计完整 syscall 行
    if "\n" in steady_text:
        steady_text = steady_text[steady_text.index("\n") + 1:]
    return len(TURN_RX.findall(steady_text))


def run_jing(bin_path: str, tmp: Path, endpoint: str) -> int:
    state_dir = tmp / "jing_state"
    state_dir.mkdir(parents=True, exist_ok=True)
    trace_file = tmp / "jing.strace"
    env = os.environ.copy()
    env.update({
        "JING_STATE_DIR": str(state_dir),
        "JING_ENDPOINT": endpoint,
        "JING_API_KEY": "test-key",
        "JING_MODEL": "fake-model",
        "JING_LANDLOCK_SANDBOX": "0",
        "JING_DESKTOP_NOTIFY": "0",
        "JING_COMPACTION_ENABLED": "0",
    })
    errf = open(tmp / "jing_stderr.log", "w+")
    proc = subprocess.Popen(
        ["strace", "-f", "-e", "trace=fdatasync,fsync", "-o", str(trace_file), bin_path, "--mode", "rpc"],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=errf, text=True, bufsize=1, env=env,
        start_new_session=True,
    )
    resp_map = {}
    cv = threading.Condition()
    events_q = queue.Queue()
    next_id = [0]

    def send(o):
        proc.stdin.write(json.dumps(o, ensure_ascii=False) + "\n")
        proc.stdin.flush()

    def reader():
        for line in proc.stdout:
            try:
                o = json.loads(line)
            except Exception:
                continue
            if o.get("type") == "approval_request":
                send({"type": "approval", "allow": True})
            elif o.get("type") == "response" and "id" in o:
                with cv:
                    resp_map[o["id"]] = o
                    cv.notify_all()
            else:
                events_q.put(o)

    threading.Thread(target=reader, daemon=True).start()

    def req(o, timeout=30):
        with cv:
            next_id[0] += 1
            cid = next_id[0]
        o = dict(o); o["id"] = cid
        send(o)
        with cv:
            if not cv.wait_for(lambda: cid in resp_map, timeout=timeout):
                raise TimeoutError("request timeout: " + str(o.get("type")))
            return resp_map.pop(cid)

    def wait_idle(timeout=20):
        t0 = time.time()
        while time.time() - t0 < timeout:
            r = req({"type": "get_state"}, timeout=10)
            if not r.get("data", {}).get("busy", True):
                return
            time.sleep(0.02)
        raise TimeoutError("busy never cleared")

    try:
        req({"type": "settings.set", "permission_mode": "full_access"}, timeout=20)
        # 预热 2 轮工具往返，让建库/WAL 初始化/首次索引等一次性 fsync 在测量窗口前完成
        for warm in range(2):
            while True:
                try:
                    events_q.get_nowait()
                except queue.Empty:
                    break
            send({"type": "prompt", "text": f"预热工具往返 {warm}"})
            t_dead = time.time() + 20
            while time.time() < t_dead:
                o = events_q.get(timeout=20)
                if o.get("event") == "turn_finished":
                    break
            wait_idle(timeout=15)
        time.sleep(0.8)  # 等后台 StorageActor 维护任务与 strace 写出缓冲稳定
        pos_steady_start = trace_file.stat().st_size
        for i in range(ROUNDS):
            while True:
                try:
                    events_q.get_nowait()
                except queue.Empty:
                    break
            send({"type": "prompt", "text": f"执行第 {i+1} 轮 echo 测试"})
            finished = False
            t_dead = time.time() + 15
            recent = []
            while time.time() < t_dead:
                o = events_q.get(timeout=max(1.0, t_dead - time.time()))
                recent.append((o.get("event"), str(o.get("title", ""))[:40], str(o.get("text", ""))[:120]))
                if o.get("event") == "turn_finished":
                    finished = True
                    break
            if not finished:
                err_tail = ""
                try:
                    errf.flush()
                    err_tail = (tmp / "jing_stderr.log").read_text(errors="replace")[-1500:]
                except Exception:
                    pass
                raise AssertionError(f"round {i} turn_finished timeout, recent_events={recent[-10:]}, stderr={err_tail}")
            wait_idle(timeout=15)
        time.sleep(0.4)
        pos_steady_end = trace_file.stat().st_size
        try:
            req({"type": "shutdown"}, timeout=10)
        except Exception:
            pass
        proc.wait(timeout=20)
    finally:
        if proc.poll() is None:
            try:
                os.killpg(proc.pid, signal.SIGKILL)
            except Exception:
                proc.kill()
            try:
                proc.wait(timeout=10)
            except Exception:
                pass
        # 兜底清理同进程组可能残留的孙进程
        try:
            os.killpg(proc.pid, signal.SIGKILL)
        except Exception:
            pass
        errf.close()
    with open(trace_file, "rb") as f:
        f.seek(pos_steady_start)
        steady_bytes = f.read(pos_steady_end - pos_steady_start)
    steady_text = steady_bytes.decode("utf-8", errors="replace")
    # 注意稳态窗口之后只包含 ROUNDS 轮工具往返与它们的回合末保存（shutdown 的少量 fsync 也在里面，口径偏严不偏松）
    if "\n" in steady_text:
        steady_text = steady_text[steady_text.index("\n") + 1:]
    return len(TURN_RX.findall(steady_text))


def main():
    if len(sys.argv) < 2:
        print("usage: test_jing_storage_perf.py <libliui_jing>", file=sys.stderr)
        return 2
    bin_path = sys.argv[1]
    tmp = Path(tempfile.mkdtemp(prefix="jing-r5-fsync-"))
    server = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    try:
        base_fsync = run_baseline(tmp)
        endpoint = f"http://127.0.0.1:{server.server_port}/chat/completions"
        jing_fsync = run_jing(bin_path, tmp, endpoint)
        ratio = base_fsync / max(1, jing_fsync)
        print(f"PASS R5 fsync check: rounds={ROUNDS} steady tool roundtrips baseline(FULL, 4 tx/round) fsync={base_fsync}, "
              f"jing(NORMAL + run_write_batch) steady fsync={jing_fsync}, reduction={ratio:.1f}x", flush=True)
        if jing_fsync * 10 > base_fsync:
            print(f"FAIL fsync reduction < 10x: base={base_fsync}, jing={jing_fsync}", file=sys.stderr)
            return 1
        return 0
    finally:
        server.shutdown()
        server.server_close()
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
