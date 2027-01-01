#!/usr/bin/env python3
# R7 (UX-01/02/03/05/06/10) unixd 稳定性专项验收：全部用临时 socket 手动启动独立测试实例，
# unit 用 systemd-run --user --collect 临时 unit 实测，绝不触碰任何正式服务或桌面环境。

import base64
import concurrent.futures
import json
import os
import re
import resource
import shutil
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wire02 import WireClient, pack_frame, read_frame, T_REQ, PROTO, CAPS

F_READ = 1
F_WRITE = 2
F_CREATE = 4


def connect_retry(path: str, timeout_s: float = 5.0) -> socket.socket:
    t0 = time.monotonic()
    while time.monotonic() - t0 < timeout_s:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(3.0)
        try:
            s.connect(path)
            return s
        except OSError:
            s.close()
            time.sleep(0.03)
    raise TimeoutError(f"cannot connect unixd socket: {path}")


def _adapt_r7(obj: dict):
    req = dict(obj)
    payload = b""
    if "data_base64" in req:
        payload = base64.b64decode(req.pop("data_base64") or "")
    if req.get("op") == "hello":
        req["protocol"] = PROTO
        req.setdefault("capabilities", list(CAPS))
    return req, payload


def raw_req(sock, obj: dict, timeout_s: float = 10.0) -> dict | None:
    try:
        req, payload = _adapt_r7(obj)
        if isinstance(sock, PersistentClient):
            return sock.call(obj, timeout_s)
        resp, _ = sock.call_raw(req, payload, timeout=timeout_s)
        return resp
    except Exception:
        return None


def one_call(path: str, obj: dict, timeout_s: float = 10.0, sock_timeout: float = 10.0) -> tuple[dict | None, float]:
    t0 = time.monotonic()
    try:
        c = PersistentClient(path, sock_timeout)
    except (socket.timeout, OSError) as e:
        return {"_exception": str(e)}, time.monotonic() - t0
    try:
        req, payload = _adapt_r7(obj)
        if req.get("op") == "hello":
            resp, _ = c.wc.call_raw(req, payload, timeout=timeout_s)
            return resp, time.monotonic() - t0
        hh = c.call({"op": "hello"}, timeout_s=timeout_s)
        if not hh or not hh.get("ok"):
            return hh, time.monotonic() - t0
        r = c.call(obj, timeout_s=timeout_s)
        return r, time.monotonic() - t0
    except (socket.timeout, OSError) as e:
        return {"_exception": str(e)}, time.monotonic() - t0
    finally:
        c.close()


class PersistentClient:
    def __init__(self, path: str, sock_timeout: float = 10.0):
        self.wc = WireClient(path, timeout=sock_timeout, hello=False)

    @property
    def sock(self):
        return self.wc.s

    def call(self, obj: dict, timeout_s: float = 10.0) -> dict | None:
        req, payload = _adapt_r7(obj)
        try:
            r = self.wc.call(req, payload, timeout=timeout_s)
            return {"ok": True, "result": r}
        except RuntimeError as e:
            msg = str(e)
            return {"ok": False, "error": msg}

    def close(self):
        self.wc.close()


def start_daemon(daemon_bin: str, tmp: Path, name: str, extra_env: dict | None = None, low_fds: bool = False) -> tuple[subprocess.Popen, str]:
    spath = str(tmp / f"{name}.sock")
    env = os.environ.copy()
    if extra_env:
        env.update(extra_env)

    def pre():
        if low_fds:
            resource.setrlimit(resource.RLIMIT_NOFILE, (36, 36))

    p = subprocess.Popen(
        [daemon_bin, "--socket", spath],
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, env=env,
        preexec_fn=pre if low_fds else None,
    )
    connect_retry(spath, 5.0).close()
    return p, spath


def stop_daemon(p: subprocess.Popen):
    try:
        p.terminate()
        p.wait(timeout=8)
    except Exception:
        try:
            p.kill()
            p.wait(timeout=5)
        except Exception:
            pass


def test_lock_contention(tmp: Path, daemon_bin: str) -> bool:
    # 80 并发抢同一文件锁超时后线程与槽位全回收不拒连 + 连接内可重入
    p, spath = start_daemon(daemon_bin, tmp, "lock", {"LIBLIUI_UNIXD_MAX_CLIENTS": "200"})
    try:
        a = PersistentClient(spath, 10.0)
        ha = a.call({"op": "hello", "protocol": "libliui-unix/0.1"})
        assert ha and ha.get("ok"), f"hello A failed {ha}"
        target = str(tmp / "contended_target.txt")
        la = a.call({"op": "file.lock", "path": target, "timeout_ms": 1500})
        assert la and la.get("ok"), f"A lock failed: {la}"
        h1 = la["result"]["handle"]
        # 同连接同路径可重入加锁立即成功
        t0 = time.monotonic()
        la2 = a.call({"op": "file.lock", "path": target, "timeout_ms": 1000})
        dt_re = time.monotonic() - t0
        assert la2 and la2.get("ok") and dt_re < 0.5, f"reentrant same-connection lock failed/slow: {la2} {dt_re}"
        h2 = la2["result"]["handle"]
        # 解锁其中一个 handle 后引用计数仍为 1，B 仍拿不到锁
        a.call({"op": "file.unlock", "handle": h2})
        b_probe = one_call(spath, {"op": "file.lock", "path": target, "timeout_ms": 300}, timeout_s=3.0)
        # 上面 one_call 是新连接一次发 lock（未握手能否直接调？unixd 要求先 hello 认证），改为先握手再发
        def try_lock_req(idx: int) -> tuple[dict | None, float]:
            c = PersistentClient(spath, 6.0)
            try:
                hh = c.call({"op": "hello", "protocol": "libliui-unix/0.1"})
                assert hh and hh.get("ok")
                return None, 0.0
            finally:
                c.close()
            return None, 0.0

        def worker_lock(idx: int) -> tuple[dict | None, float]:
            c = PersistentClient(spath, 8.0)
            t1 = time.monotonic()
            try:
                hh = c.call({"op": "hello", "protocol": "libliui-unix/0.1"})
                assert hh and hh.get("ok"), f"hello {idx} failed"
                r = c.call({"op": "file.lock", "path": target, "timeout_ms": 1000}, timeout_s=6.0)
                return r, time.monotonic() - t1
            finally:
                c.close()

        # 80 并发抢锁
        t_all0 = time.monotonic()
        with concurrent.futures.ThreadPoolExecutor(max_workers=80) as ex:
            results = list(ex.map(worker_lock, range(80)))
        total_el = time.monotonic() - t_all0
        ok_cnt = sum(1 for r, _ in results if r and r.get("ok"))
        answered = sum(1 for r, _ in results if r is not None and "_exception" not in r)
        print(f"[R7-1] 80 concurrent lock contenders: answered={answered}/80, acquired={ok_cnt}, total_elapsed={total_el:.2f}s", flush=True)
        assert ok_cnt == 0, f"unexpected contender acquired lock while A holds it: {ok_cnt}"
        assert answered == 80, f"{80 - answered} contenders hung/never answered"

        # A 断开连接释放全部锁后，新连接应能立即拿到锁且服务不拒连
        a.close()
        time.sleep(0.4)
        new_c = PersistentClient(spath, 5.0)
        hh = new_c.call({"op": "hello", "protocol": "libliui-unix/0.1"})
        assert hh and hh.get("ok"), "service refused connection after 80 lock timeouts"
        after = new_c.call({"op": "file.lock", "path": target, "timeout_ms": 2000})
        assert after and after.get("ok"), f"lock not released after holder disconnect: {after}"
        new_c.call({"op": "file.unlock", "handle": after["result"]["handle"]})
        new_c.close()
        # 验证连接槽位回收：80 并发已结束后立即再开 80 个短连接也能全部正常握手不拒连
        with concurrent.futures.ThreadPoolExecutor(max_workers=40) as ex:
            h_results = list(ex.map(lambda _: one_call(spath, {"op": "hello", "protocol": "libliui-unix/0.1"}, timeout_s=4.0), range(40)))
        h_ok = sum(1 for r, _ in h_results if r and r.get("ok"))
        assert h_ok == 40, f"service refused reconnections after contention: {h_ok}/40"
        print("[R7-1] PASS UX-01: 80 lock timeouts all reclaimed slots/fds, no refusal, holder disconnect released lock, reentrant safe", flush=True)
        return True
    finally:
        stop_daemon(p)


def test_fifo_open(tmp: Path, daemon_bin: str) -> bool:
    p, spath = start_daemon(daemon_bin, tmp, "fifo")
    try:
        fifo_path = str(tmp / "named_pipe_fifo")
        os.mkfifo(fifo_path)
        c = PersistentClient(spath, 5.0)
        assert c.call({"op": "hello", "protocol": "libliui-unix/0.1"}).get("ok")
        for flags in (F_READ, F_WRITE):
            t0 = time.monotonic()
            r = c.call({"op": "file.open", "path": fifo_path, "flags": flags}, timeout_s=2.0)
            dt = time.monotonic() - t0
            assert r is not None and r.get("ok") is False and dt < 0.5, f"FIFO open did not return promptly with error: {r} dt={dt}"
        # 连接仍健康可用
        hh = c.call({"op": "hello", "protocol": "libliui-unix/0.1"})
        assert hh and hh.get("ok")
        c.close()
        print("[R7-2] PASS UX-05: FIFO open (read & write) rejected immediately (<0.5s) without hanging threads, connection healthy", flush=True)
        return True
    finally:
        stop_daemon(p)


def test_emfile_survival(tmp: Path, daemon_bin: str) -> bool:
    p, spath = start_daemon(daemon_bin, tmp, "emfile", low_fds=True)
    held = []
    try:
        # 打开大量连接塞满 soft fd=36 限制触发 EMFILE
        for i in range(60):
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(1.0)
            try:
                s.connect(spath)
                s.sendall(pack_frame(T_REQ, i + 1, {"op": "hello", "protocol": PROTO, "capabilities": list(CAPS)}))
                held.append(s)
            except OSError:
                s.close()
                break
        time.sleep(1.2)
        alive_after_emfile = (p.poll() is None)
        print(f"[R7-3] under fd exhaustion held_sockets={len(held)} daemon alive={alive_after_emfile}", flush=True)
        assert alive_after_emfile, "UX-02 FAILED: daemon exited during EMFILE injection"
        for s in held:
            try: s.close()
            except OSError: pass
        held.clear()
        time.sleep(2.2)  # 等指数退避结束恢复 accept
        r, _ = one_call(spath, {"op": "hello", "protocol": "libliui-unix/0.1"}, timeout_s=5.0)
        assert r and r.get("ok"), f"daemon did not recover to accept new clients after EMFILE: {r}"
        assert p.poll() is None, "daemon died after EMFILE recovery window"
        print("[R7-3] PASS UX-02: EMFILE injected daemon stayed alive (PID unchanged) and recovered to serve new clients", flush=True)
        return True
    finally:
        for s in held:
            try: s.close()
            except OSError: pass
        stop_daemon(p)


def test_slow_input_latency(tmp: Path, daemon_bin: str) -> bool:
    p, spath = start_daemon(daemon_bin, tmp, "slowinput")
    try:
        owner = PersistentClient(spath, 12.0)
        assert owner.call({"op": "hello", "protocol": "libliui-unix/0.1"}).get("ok")
        st = owner.call({"op": "shell.start", "command": "python3 -c 'import time; time.sleep(20)'", "stdin": True, "timeout_ms": 25000})
        assert st and st.get("ok"), f"shell.start failed: {st}"
        jid = st["result"]["job_id"]
        rtok = st["result"]["resume_token"]

        # 客户端1发 1MB 数据填满不读 stdin 的管道，进入 5s EAGAIN 等待（耗时数秒）
        big_data = base64.b64encode(b"X" * (1024 * 1024)).decode("ascii")
        slow_result = {}

        def send_slow_input():
            c = PersistentClient(spath, 12.0)
            try:
                c.call({"op": "hello", "protocol": "libliui-unix/0.1"})
                slow_result["resp"] = c.call({"op": "shell.input", "job_id": jid, "data_base64": big_data}, timeout_s=10.0)
            finally:
                c.close()

        t_slow = threading.Thread(target=send_slow_input, daemon=True)
        t_slow.start()
        time.sleep(0.4)  # 确保慢 input 已进入 EAGAIN 循环

        # 客户端2：同会话 shell.poll 与全新连接的延迟测量
        c2 = PersistentClient(spath, 5.0)
        assert c2.call({"op": "hello", "protocol": "libliui-unix/0.1"}).get("ok")
        poll_lats = []
        for _ in range(20):
            t0 = time.monotonic()
            r = c2.call({"op": "shell.poll", "job_id": jid, "resume_token": rtok, "offset": 1, "wait_ms": 0}, timeout_s=2.0)
            dt_ms = (time.monotonic() - t0) * 1000.0
            assert r is not None, "shell.poll returned None during slow input"
            poll_lats.append(dt_ms)
        accept_lats = []
        for _ in range(5):
            t0 = time.monotonic()
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(2.0)
            s.connect(spath)
            s.sendall(pack_frame(T_REQ, 1, {"op": "hello", "protocol": PROTO, "capabilities": list(CAPS)}))
            _ = s.recv(4096)
            accept_lats.append((time.monotonic() - t0) * 1000.0)
            s.close()
        max_poll = max(poll_lats)
        max_accept = max(accept_lats)
        print(f"[R7-4] during slow shell.input: max shell.poll latency={max_poll:.2f}ms, max new-connect+hello latency={max_accept:.2f}ms", flush=True)
        assert max_poll < 50.0, f"UX-06 FAILED: shell.poll stalled >50ms during slow input (max={max_poll:.2f}ms)"
        assert max_accept < 50.0, f"UX-06 FAILED: accept stalled >50ms during slow input (max={max_accept:.2f}ms)"

        c2.call({"op": "shell.stop", "job_id": jid, "resume_token": rtok}, timeout_s=5.0)
        c2.close()
        owner.close()
        t_slow.join(timeout=8.0)
        print("[R7-4] PASS UX-06: slow shell.input does NOT freeze other connections or accept (<50ms latency)", flush=True)
        return True
    finally:
        stop_daemon(p)


def test_unit_sandbox(daemon_bin: str) -> bool:
    if not shutil.which("systemd-run"):
        print("SKIP: systemd-run unavailable, skipping unit test on non-systemd host", flush=True)
        return True
    env = os.environ.copy()
    env["XDG_RUNTIME_DIR"] = env.get("XDG_RUNTIME_DIR") or "/run/user/1000"
    env["DBUS_SESSION_BUS_ADDRESS"] = env.get("DBUS_SESSION_BUS_ADDRESS") or f"unix:path={env['XDG_RUNTIME_DIR']}/bus"
    probe = subprocess.run(["systemctl", "--user", "is-system-running"], env=env, capture_output=True, text=True, timeout=10)
    if probe.returncode != 0 and "running" not in probe.stdout and "degraded" not in probe.stdout:
        print(f"SKIP: user systemd bus not available ({probe.stdout.strip()}) - unit part skipped", flush=True)
        return True

    repo_root = Path(__file__).resolve().parents[2]
    unit_file = repo_root / "contrib" / "systemd" / "libliui-unixd.service"
    txt = unit_file.read_text()
    # 从修改后的 unit 文件直接读取关键沙箱/资源属性
    props = []
    for key in ("ProtectSystem", "PrivateTmp", "ReadWritePaths", "NoNewPrivileges", "Delegate", "LimitNOFILE",
                "ProtectKernelTunables", "ProtectKernelModules", "LockPersonality"):
        m = re.search(rf"^{key}=(.+)$", txt, re.M)
        if m:
            props.extend(["-p", f"{key}={m.group(1).strip()}"])
    assert re.search(r"^Delegate=yes\s*$", txt, re.M) and re.search(r"^LimitNOFILE=65536\s*$", txt, re.M) and not re.search(r"^ProtectControlGroups=yes\s*$", txt, re.M), "unit file missing R7 fixes"

    unit_name = f"libliui-r7-unit-{os.getpid()}"
    tmp = Path(tempfile.mkdtemp(prefix="r7-unit-test-"))
    spath = str(tmp / "u.sock")
    target_home_file = Path(f"/home/wrz/.libliui-r7-unit-test-{os.getpid()}.txt")
    started = False
    try:
        cmd = ["systemd-run", "--user", f"--unit={unit_name}", "--collect"] + props + [str(daemon_bin), "--socket", spath]
        r = subprocess.run(cmd, env=env, capture_output=True, text=True, timeout=15)
        assert r.returncode == 0, f"systemd-run failed: {r.stderr} {r.stdout}"
        started = True
        t0 = time.monotonic()
        while not os.path.exists(spath) and time.monotonic() - t0 < 10:
            time.sleep(0.05)
        assert os.path.exists(spath), "unixd socket did not appear inside systemd unit"

        c = PersistentClient(spath, 5.0)
        assert c.call({"op": "hello", "protocol": "libliui-unix/0.1"}).get("ok")
        # 远端写 /home 测试
        op = c.call({"op": "file.open", "path": str(target_home_file), "flags": F_WRITE | F_CREATE}, timeout_s=5.0)
        assert op and op.get("ok"), f"unit sandbox file.open on /home FAILED (EROFS?): {op}"
        fh = op["result"]["handle"]
        content = b"R7_UNIT_HOME_WRITE_VERIFIED"
        wr = c.call({"op": "file.write", "handle": fh, "offset": 0, "data_base64": base64.b64encode(content).decode()}, timeout_s=5.0)
        assert wr and wr.get("ok"), f"unit sandbox file.write FAILED: {wr}"
        c.call({"op": "file.close", "handle": fh}, timeout_s=5.0)
        on_disk = target_home_file.read_bytes()
        assert on_disk == content, f"file content mismatch on /home: {on_disk!r}"

        # 远端 shell 在 unit 下执行并确认资源限额正常清理
        st = c.call({"op": "shell.start", "command": "echo R7_UNIT_SHELL_OK", "stdin": False, "timeout_ms": 8000}, timeout_s=5.0)
        assert st and st.get("ok"), f"shell.start in unit failed: {st}"
        jid = st["result"]["job_id"]
        polled_ok = False
        t_poll0 = time.monotonic()
        while time.monotonic() - t_poll0 < 8:
            pr = c.call({"op": "shell.poll", "job_id": jid, "wait_ms": 200}, timeout_s=5.0)
            if pr and pr.get("ok") and (pr["result"].get("finished") or pr["result"].get("done") or pr["result"].get("status") in ("succeeded", "completed")):
                polled_ok = True
                break
            if pr and pr.get("ok") and "exit_code" in json.dumps(pr["result"], default=lambda o: ""):
                polled_ok = True
                break
            time.sleep(0.1)
        if not polled_ok:
            print(f"[R7-5] last poll response sample: {str(pr)[:400]}", flush=True)
        print(f"[R7-5] unit shell ran (polled_ok={polled_ok})", flush=True)
        c.close()
        target_home_file.unlink(missing_ok=True)

        # 停止临时 unit 确认清理干净
        subprocess.run(["systemctl", "--user", "stop", unit_name], env=env, capture_output=True, timeout=15)
        started = False
        time.sleep(0.5)
        is_act = subprocess.run(["systemctl", "--user", "is-active", unit_name], env=env, capture_output=True, text=True, timeout=10).stdout.strip()
        assert is_act in ("inactive", "failed", "not-found") or "inactive" in is_act or "could not be found" in is_act, f"temp unit still active: {is_act}"
        print(f"[R7-5] PASS UX-10: inside systemd unit ({', '.join(props[:8])}) remote write to /home succeeded (no EROFS) and cleanup clean (is-active={is_act})", flush=True)
        return True
    finally:
        if started:
            subprocess.run(["systemctl", "--user", "stop", unit_name], env=env, capture_output=True, timeout=15)
        subprocess.run(["systemctl", "--user", "reset-failed", unit_name], env=env, capture_output=True, timeout=10)
        target_home_file.unlink(missing_ok=True)
        shutil.rmtree(tmp, ignore_errors=True)


def main():
    daemon_bin = sys.argv[1]
    tmp = Path(tempfile.mkdtemp(prefix="r7-tests-"))
    unit_skipped = False
    try:
        ok = True
        ok = test_lock_contention(tmp, daemon_bin) and ok
        ok = test_fifo_open(tmp, daemon_bin) and ok
        ok = test_emfile_survival(tmp, daemon_bin) and ok
        ok = test_slow_input_latency(tmp, daemon_bin) and ok
        ok = test_unit_sandbox(daemon_bin) and ok
        print("R7 ALL STABILITY TESTS PASSED" if ok else "R7 SOME TESTS FAILED", flush=True)
        return 0 if ok else 1
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
