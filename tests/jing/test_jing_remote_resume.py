#!/usr/bin/env python3
# 景远端 shell 断线自愈与续传端到端验收（UX-04 客户端侧闭环）。
# 景 --mode rpc --unix-socket proxy.sock 经独立 UDS 转发代理子进程连接真实 libliui_unixd。
# 远端长 shell 输出中途 SIGKILL 代理子进程（所有经它的 socket 连接瞬间 EOF，但 unixd 和远端进程不受影响），
# 断线 3 秒后在同一路径重启代理子进程，验证景自动重连并凭 resume_token+offset 补齐断连期间输出、零丢零重完成回合。

import json
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


def run_proxy_child(listen_path: str, target_path: str) -> None:
    srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    if os.path.exists(listen_path):
        os.unlink(listen_path)
    srv.bind(listen_path)
    srv.listen(64)
    os.chmod(listen_path, 0o600)
    while True:
        try:
            cli, _ = srv.accept()
        except OSError:
            continue
        try:
            up = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            up.connect(target_path)
        except OSError:
            cli.close()
            continue

        def pump(src, dst):
            try:
                while True:
                    b = src.recv(65536)
                    if not b:
                        break
                    dst.sendall(b)
            except OSError:
                pass
            try:
                dst.shutdown(socket.SHUT_WR)
            except OSError:
                pass

        threading.Thread(target=pump, args=(cli, up), daemon=True).start()
        threading.Thread(target=pump, args=(up, cli), daemon=True).start()


def start_proxy(listen_path: str, target_path: str) -> subprocess.Popen:
    p = subprocess.Popen(
        [sys.executable, os.path.abspath(__file__), "--proxy-child", listen_path, target_path],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL, start_new_session=True)
    dl = time.monotonic() + 5
    while time.monotonic() < dl:
        if os.path.exists(listen_path):
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            try:
                s.connect(listen_path)
                s.close()
                return p
            except OSError:
                s.close()
        time.sleep(0.03)
    raise RuntimeError("proxy child failed to listen")


def stop_proxy(p: subprocess.Popen | None):
    if p is None:
        return
    try:
        os.killpg(p.pid, 9)
    except OSError:
        try:
            p.kill()
        except OSError:
            pass
    try:
        p.wait(timeout=3)
    except Exception:
        pass


def main() -> int:
    if len(sys.argv) == 4 and sys.argv[1] == "--proxy-child":
        run_proxy_child(sys.argv[2], sys.argv[3])
        return 0
    if len(sys.argv) != 3:
        print("usage: test_jing_remote_resume.py <jing> <unixd>", file=sys.stderr)
        return 2
    jing = os.path.abspath(sys.argv[1])
    ux = os.path.abspath(sys.argv[2])
    tmp = Path(tempfile.mkdtemp(prefix="jing-remote-resume-"))
    real_sock = str(tmp / "real.sock")
    proxy_sock = str(tmp / "proxy.sock")

    tool_payloads = []
    answers = []

    class Handler(BaseHTTPRequestHandler):
        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8"))
            msgs = [m for m in body.get("messages", []) if m.get("role") != "system"]
            tool_msgs = [m for m in msgs if m.get("role") == "tool"]
            if not tool_msgs:
                payload = {
                    "id": "fake-resume-1", "object": "chat.completion",
                    "choices": [{"index": 0, "finish_reason": "tool_calls",
                                 "message": {"role": "assistant", "content": "", "tool_calls": [{
                                     "id": "tc-resume-1", "type": "function",
                                     "function": {"name": "shell", "arguments": json.dumps({
                                         "command": "for i in $(seq 1 30); do printf 'CHUNK-%02d\\n' $i; sleep 0.2; done; printf 'REMOTE_RESUME_DONE\\n'",
                                         "timeout_ms": 45000, "observe_ms": 20000})}}]}}],
                }
            else:
                ttxt = str(tool_msgs[-1].get("content", ""))
                tool_payloads.append(ttxt)
                # 只统计纯输出正文（工具结果里可能包一层 JSON 头，直接数 CHUNK 出现次数与顺序）
                cnt_each = [ttxt.count(f"CHUNK-{i:02d}\n") for i in range(1, 31)]
                # 顺序检查：所有 CHUNK 位置单调递增
                positions = [ttxt.find(f"CHUNK-{i:02d}\n") for i in range(1, 31)]
                ordered = all(p >= 0 for p in positions) and positions == sorted(positions)
                intact = (all(c == 1 for c in cnt_each) and ordered and "REMOTE_RESUME_DONE" in ttxt)
                verdict = (f"RESUME_E2E_VERIFIED chunks={sum(1 for c in cnt_each if c == 1)}"
                           if intact else f"RESUME_E2E_BROKEN counts={cnt_each} ordered={ordered} len={len(ttxt)}")
                answers.append(verdict)
                payload = {
                    "id": "fake-resume-2", "object": "chat.completion",
                    "choices": [{"index": 0, "finish_reason": "stop",
                                 "message": {"role": "assistant", "content": verdict}}],
                }
            raw = json.dumps(payload).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(raw)))
            self.end_headers()
            try:
                self.wfile.write(raw)
            except OSError:
                pass

        def log_message(self, *a):
            pass

    httpd = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=httpd.serve_forever, daemon=True).start()
    ux_proc = subprocess.Popen([ux, "--socket", real_sock], stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    proxy = None
    jing_proc = None
    try:
        dl = time.monotonic() + 5
        while not os.path.exists(real_sock) and time.monotonic() < dl:
            time.sleep(0.03)
        proxy = start_proxy(proxy_sock, real_sock)

        state = tmp / "state"
        state.mkdir()
        env = os.environ.copy()
        env.update({
            "JING_STATE_DIR": str(state),
            "JING_ENDPOINT": f"http://127.0.0.1:{httpd.server_port}/v1/chat/completions",
            "JING_API_KEY": "fake-key",
            "JING_DESKTOP_NOTIFY": "0",
            "JING_COMPACTION_ENABLED": "0",
            "JING_LANDLOCK_SANDBOX": "0",
            "JING_REMOTE_RESUME_GRACE_MS": "30000",
        })
        jing_proc = subprocess.Popen(
            [jing, "--mode", "rpc", "--unix-socket", proxy_sock],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            text=True, bufsize=1, env=env, cwd=str(tmp))

        events = []
        ev_lock = threading.Lock()

        def reader():
            for line in jing_proc.stdout:
                try:
                    o = json.loads(line)
                    with ev_lock:
                        events.append(o)
                except Exception:
                    pass

        threading.Thread(target=reader, daemon=True).start()
        # 等景启动期对远端 environment/host.info 探测完成（stdout 出现首帧）后再发 prompt
        time.sleep(1.0)
        jing_proc.stdin.write(json.dumps({"id": 1, "type": "prompt", "text": "run remote resume command"}) + "\n")
        jing_proc.stdin.flush()

        # 等远端 shell 输出一部分（已跑 ~1.2s 约 6 行）后硬杀代理子进程
        time.sleep(1.4)
        stop_proxy(proxy)
        proxy = None
        t_kill = time.monotonic()

        # 断开 3.0 秒（远短于 unixd 60s grace；期间远端 shell 持续产生约 15 行输出存入服务端三级缓冲）
        time.sleep(3.0)
        proxy = start_proxy(proxy_sock, real_sock)
        t_recover = time.monotonic()

        # 等待回合完成
        dl = time.monotonic() + 40
        finished = False
        saw_answers = False
        while time.monotonic() < dl:
            with ev_lock:
                for e in events:
                    if e.get("type") == "approval_request":
                        jing_proc.stdin.write(json.dumps({"id": 99, "type": "approval", "allow": True}) + "\n")
                    if e.get("type") == "event" and e.get("event") == "turn_finished":
                        finished = True
            jing_proc.stdin.flush()
            if finished and answers:
                saw_answers = True
                break
            time.sleep(0.1)
        jing_proc.stdin.write(json.dumps({"id": 9, "type": "shutdown"}) + "\n")
        jing_proc.stdin.flush()

        if not finished or not saw_answers:
            raise AssertionError(f"turn did not finish cleanly after proxy reconnect (finished={finished} answers={answers})")
        verdict = answers[-1]
        reconnect_el = t_recover - t_kill
        if not verdict.startswith("RESUME_E2E_VERIFIED"):
            raise AssertionError(f"resumed output mismatch: {verdict}")
        print(f"[RESUME-E2E] PASS: proxy SIGKILL'd for {reconnect_el:.2f}s mid-command, Jing auto-reconnected and tool output had all 30 chunks exactly once + final marker ({verdict})", flush=True)
        return 0
    finally:
        if jing_proc is not None and jing_proc.poll() is None:
            jing_proc.kill()
            jing_proc.wait(timeout=5)
        stop_proxy(proxy)
        ux_proc.terminate()
        try:
            ux_proc.wait(timeout=5)
        except Exception:
            ux_proc.kill()
            ux_proc.wait(timeout=5)
        httpd.shutdown()
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
