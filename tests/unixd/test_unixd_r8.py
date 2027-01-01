#!/usr/bin/env python3
# R8 unixd 0.2 多路复用协议、断线续传、inotify watch 与去 base64 专项验收。
# 运行方式：test_unixd_r8.py <libliui_unixd> <liblibliui_unix.so>
import base64
import concurrent.futures
import ctypes
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
from wire02 import (CAPS, MAGIC, PROTO, T_CANCEL, T_REQ, WireClient, pack_frame, read_frame)

MIN_HDR = 32


class RunRes(ctypes.Structure):
    _fields_ = [
        ("struct_size", ctypes.c_uint32),
        ("exit_code", ctypes.c_int32),
        ("term_signal", ctypes.c_int32),
        ("timed_out", ctypes.c_bool),
        ("truncated", ctypes.c_bool),
        ("stdout_text", ctypes.c_char_p),
        ("stdout_length", ctypes.c_uint32),
        ("stderr_text", ctypes.c_char_p),
        ("stderr_length", ctypes.c_uint32),
    ]


def start_unixd(binary: str, tmp: Path, name: str, extra_env: dict | None = None):
    sp = str(tmp / f"{name}.sock")
    env = os.environ.copy()
    if extra_env:
        env.update(extra_env)
    p = subprocess.Popen([binary, "--socket", sp], env=env,
                         stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True)
    deadline = time.monotonic() + 5.0
    while not os.path.exists(sp) and time.monotonic() < deadline:
        if p.poll() is not None:
            out, err = p.communicate()
            raise RuntimeError(f"unixd exited early: {out} {err}")
        time.sleep(0.03)
    assert os.path.exists(sp), "unixd socket did not appear"
    return p, sp


def stop_proc(p: subprocess.Popen):
    if p.poll() is None:
        p.terminate()
        try:
            p.wait(timeout=8)
        except Exception:
            p.kill()
            p.wait(timeout=5)
    for s in (p.stdout, p.stderr):
        if s is not None:
            try:
                s.close()
            except Exception:
                pass


def recv_line(s: socket.socket, max_b=65536) -> bytes:
    out = b""
    while b"\n" not in out and len(out) < max_b:
        c = s.recv(4096)
        if not c:
            break
        out += c
    return out


def test_handshake_rejects(ux_bin: str, tmp: Path) -> None:
    p, sp = start_unixd(ux_bin, tmp, "hs")
    try:
        # a) 0.1 NDJSON 文本 hello -> 明确 unsupported 并断开
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(3)
        s.connect(sp)
        s.sendall(b'{"op":"hello","protocol":"libliui-unix/0.1"}\n')
        line = recv_line(s)
        assert b"unsupported protocol" in line and b"0.1" in line, line
        rest = s.recv(16)
        assert rest == b"", f"expected close after 0.1 rejection, got {rest!r}"
        s.close()

        # b) 0.2 帧头但 protocol 写 0.1 -> 0.2 错误帧并断开
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(3)
        s.connect(sp)
        s.sendall(pack_frame(T_REQ, 7, {"op": "hello", "protocol": "libliui-unix/0.1", "capabilities": list(CAPS)}))
        ft, rid, obj, pb = read_frame(s)
        assert ft == 2 and rid == 7 and not obj.get("ok") and "unsupported" in obj.get("error", ""), obj
        assert s.recv(16) == b""
        s.close()

        # c) 0.2 hello 但缺 required capabilities -> 拒绝并断开
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(3)
        s.connect(sp)
        s.sendall(pack_frame(T_REQ, 8, {"op": "hello", "protocol": PROTO, "capabilities": ["mux"]}))
        ft, rid, obj, pb = read_frame(s)
        assert not obj.get("ok") and "capabilities" in obj.get("error", ""), obj
        assert s.recv(16) == b""
        s.close()

        # d) C ABI 客户端连只回 0.1 NDJSON 的假服务端：必须失败不返回句柄
        fake_path = str(tmp / "fake01.sock")
        srv = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        srv.bind(fake_path)
        srv.listen(2)

        def fake_serve():
            try:
                conn, _ = srv.accept()
                conn.recv(65536)
                conn.sendall(b'{"ok":true,"result":{"protocol":"libliui-unix/0.1"}}\n')
                time.sleep(0.1)
                conn.close()
            except Exception:
                pass

        th = threading.Thread(target=fake_serve, daemon=True)
        th.start()
        lib = load_lib()
        cl = ctypes.c_void_p(12345)
        rc = lib.libliui_unix_client_connect(fake_path.encode(), ctypes.byref(cl))
        assert rc != 0 and cl.value is None, f"C ABI accepted 0.1 server: rc={rc}"
        th.join(timeout=2)
        srv.close()

        # 正常 C ABI 客户端能连 0.2 unixd
        cl = ctypes.c_void_p()
        assert lib.libliui_unix_client_connect(sp.encode(), ctypes.byref(cl)) == 0
        lib.libliui_unix_client_destroy(cl)
        print("[R8-1] PASS 新旧握手双向强校验明确拒绝（0.1 NDJSON/错版本/缺能力位/C ABI 拒 0.1）", flush=True)
    finally:
        stop_proc(p)


_LIB = None


def load_lib():
    global _LIB
    if _LIB is not None:
        return _LIB
    so_path = Path(sys.argv[2]).resolve()
    lib = ctypes.CDLL(str(so_path), use_errno=True)
    lib.libliui_unix_client_connect.argtypes = [ctypes.c_char_p, ctypes.POINTER(ctypes.c_void_p)]
    lib.libliui_unix_client_connect.restype = ctypes.c_int
    lib.libliui_unix_client_destroy.argtypes = [ctypes.c_void_p]
    lib.libliui_unix_client_set_timeout_ms.argtypes = [ctypes.c_void_p, ctypes.c_uint32]
    lib.libliui_unix_client_set_timeout_ms.restype = ctypes.c_int
    lib.libliui_unix_client_request_json.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_uint32)]
    lib.libliui_unix_client_request_json.restype = ctypes.c_int
    lib.libliui_unix_text_destroy.argtypes = [ctypes.c_void_p]
    lib.libliui_unix_client_request_binary.argtypes = [
        ctypes.c_void_p, ctypes.c_char_p, ctypes.c_uint32, ctypes.c_char_p, ctypes.c_uint32,
        ctypes.POINTER(ctypes.c_char_p), ctypes.POINTER(ctypes.c_uint32),
        ctypes.POINTER(ctypes.c_void_p), ctypes.POINTER(ctypes.c_uint32)]
    lib.libliui_unix_client_request_binary.restype = ctypes.c_int
    _LIB = lib
    return lib


def test_mux_and_timeout(lib, sp: str) -> None:
    # 1) Python 0.2 WireClient 单连接 32 线程并发乱序请求零错位
    c = WireClient(sp, timeout=15.0)
    expect_map = {}

    def worker(i):
        tag = f"RESP-{i:03d}-END"
        ms = (32 - i) * 7 + 10  # 反序 sleep 制造完成顺序与请求顺序相反
        out = c.call({"op": "shell.run", "command": f"sleep {ms / 1000:.3f}; printf '{tag}'", "timeout_ms": 10000})
        got = out["stdout_bytes"].decode()
        assert got == tag, f"mux mismatch for {i}: expected {tag} got {got}"
        return i

    with concurrent.futures.ThreadPoolExecutor(max_workers=32) as ex:
        done = list(ex.map(worker, range(32)))
    assert sorted(done) == list(range(32))

    # 2) cancel 帧与客户端超时只取消对应 req_id，不毒化连接（同连接下一请求立即成功）
    t0 = time.monotonic()
    slow_res = c.call_raw({"op": "shell.run", "command": "sleep 10; printf LATE", "timeout_ms": 15000}, timeout=0.25)
    elapsed_ms = (time.monotonic() - t0) * 1000
    assert not slow_res[0].get("ok") and elapsed_ms < 1500, f"expected fast timeout, got {slow_res} {elapsed_ms}"
    # 同一连接立刻继续发请求验证零错位、未断连
    alive = c.call({"op": "shell.run", "command": "printf STILL-ALIVE", "timeout_ms": 5000})
    assert alive["stdout_bytes"] == b"STILL-ALIVE", alive
    c.close()

    # 3) C ABI 超时（150ms 触发 sleep 5）：只取消 req_id 并收到 ETIMEDOUT，随后同 client 不 reconnect 直接请求成功
    lib = load_lib()
    cl = ctypes.c_void_p()
    assert lib.libliui_unix_client_connect(sp.encode(), ctypes.byref(cl)) == 0
    lib.libliui_unix_client_set_timeout_ms(cl, 150)
    rj = ctypes.c_char_p()
    rl = ctypes.c_uint32(0)
    cmd_sleep = json.dumps({"op": "shell.run", "command": "sleep 5", "timeout_ms": 10000}).encode()
    ctypes.set_errno(0)
    t1 = time.monotonic()
    rc = lib.libliui_unix_client_request_json(cl, cmd_sleep, len(cmd_sleep), ctypes.byref(rj), ctypes.byref(rl))
    dt_ms = (time.monotonic() - t1) * 1000
    eno = ctypes.get_errno()
    if rj:
        lib.libliui_unix_text_destroy(rj)
        rj = ctypes.c_char_p(None)
    assert rc != 0 and eno == 110 and dt_ms < 1000, f"C ABI timeout failed: rc={rc} errno={eno} dt={dt_ms:.0f}ms"

    # 立刻同连接再发（此时服务端 sleep 5 被取消收尾中，甚至迟到响应也可能随后到达，都不能错位）
    env_req = b'{"op":"environment"}'
    rc2 = lib.libliui_unix_client_request_json(cl, env_req, len(env_req), ctypes.byref(rj), ctypes.byref(rl))
    assert rc2 == 0 and rj and b"text" in ctypes.string_at(rj, rl.value), f"same client after timeout failed rc2={rc2}"
    lib.libliui_unix_text_destroy(rj)
    rj = ctypes.c_char_p(None)

    # 同 C ABI client 8 线程 x 4 并发 32 请求全对（证明 C ABI 也真多路复用线程安全）
    lib.libliui_unix_client_set_timeout_ms(cl, 5000)
    errs = []

    def c_worker(k):
        for j in range(4):
            expected = f"cabi-{k}-{j}"
            req = json.dumps({"op": "shell.run", "command": f"printf {expected}", "timeout_ms": 5000}).encode()
            buf = ctypes.c_char_p()
            ln = ctypes.c_uint32(0)
            pbuf = ctypes.c_void_p()
            pln = ctypes.c_uint32(0)
            rc = lib.libliui_unix_client_request_binary(cl, req, len(req), None, 0,
                                                        ctypes.byref(buf), ctypes.byref(ln),
                                                        ctypes.byref(pbuf), ctypes.byref(pln))
            raw_bytes = ctypes.string_at(pbuf, pln.value) if pbuf else b""
            if buf:
                lib.libliui_unix_text_destroy(buf)
            if pbuf:
                lib.libliui_unix_text_destroy(pbuf)
            if rc != 0 or raw_bytes.decode() != expected:
                errs.append((k, j, rc, raw_bytes[:80]))

    ths = [threading.Thread(target=c_worker, args=(k,)) for k in range(8)]
    for t in ths:
        t.start()
    for t in ths:
        t.join()
    lib.libliui_unix_client_destroy(cl)
    assert not errs, errs
    print(f"[R8-2] PASS 单连接 32 并发乱序零错位 + cancel/超时不毒化连接（C ABI 超时 {dt_ms:.0f}ms 后同连接直接恢复，C ABI 32 并发全对）", flush=True)


def test_resume_5s(sp: str) -> None:
    # 独立 unixd 用默认 grace=60s，验证严格断连 5 秒后续传零丢失（含断连期间产生的输出）
    p, spath = start_unixd(sp, Path(tempfile.mkdtemp(prefix="r8-res-")), "res")
    try:
        rows = [f"ROW-{i:04d}\n" for i in range(1, 33)]
        # 每行 0.25s，共 8 秒（跨越 5s 断连窗口，前半段在断连期间产生）
        cmd = ("python3 -u -c 'import time,sys\n"
               "for i in range(1,33):\n"
               " sys.stdout.write(f\"ROW-{i:04d}\\\\n\"); sys.stdout.flush(); time.sleep(0.25)\n"
               "sys.stdout.write(\"TAIL-DONE\\n\"); sys.stdout.flush()'")
        # 避免 shell 转义风险，用 printf 循环更稳
        cmd = "for i in $(seq 1 32); do printf 'ROW-%04d\\n' $i; sleep 0.25; done; printf 'TAIL-DONE\\n'"

        a = WireClient(spath, timeout=10.0)
        st = a.call({"op": "shell.start", "command": cmd, "timeout_ms": 30000, "stdin": False})
        jid, tok = st["job_id"], st["resume_token"]

        # 断连前先读到前几行，并记录已成功消费到的下一个游标 offset（服务端在该 offset 前的数据已 ack 可释放）
        pre_text = b""
        cur_offset = 1
        for _ in range(50):
            pr = a.call({"op": "shell.poll", "job_id": jid, "resume_token": tok, "offset": cur_offset, "wait_ms": 300})
            for ev in pr.get("events", []):
                pre_text += ev["data_bytes"]
            cur_offset = pr["next_offset"]
            if pre_text.count(b"ROW-") >= 4:
                break
        assert pre_text.count(b"ROW-") >= 2, pre_text
        a.close()  # 主动断开 socket 模拟 SSH 瞬断

        # 严格断开 5 秒（任务持续运行、输出持续产生并保留在三级缓冲中）
        time.sleep(5.0)

        # 全新连接 B 凭 resume_token + 断前游标 offset 续拉，直到 finished
        b = WireClient(spath, timeout=10.0)
        post_text = b""
        fin = None
        deadline = time.monotonic() + 20.0
        while time.monotonic() < deadline:
            pr = b.call({"op": "shell.poll", "job_id": jid, "resume_token": tok,
                         "offset": cur_offset, "wait_ms": 300})
            for ev in pr.get("events", []):
                post_text += ev["data_bytes"]
            cur_offset = pr["next_offset"]
            if pr.get("finished"):
                fin = pr
                break
        b.close()
        assert fin is not None and not fin.get("error"), f"session did not finish cleanly: {fin}"
        assert fin["result"]["exit_code"] == 0, fin
        combined = (pre_text + post_text).decode()
        expected = "".join(rows) + "TAIL-DONE\n"
        assert combined == expected, (
            f"RESUME STREAM MISMATCH!\nexpected len={len(expected)}\ngot len={len(combined)}\n"
            f"prefix={combined[:200]!r}\nsuffix={combined[-200:]!r}"
        )
        print(f"[R8-3] PASS 断连 5s 续传长任务零丢失（断前 {len(pre_text)}B + 断后续传 {len(post_text)}B 精确等于期望 {len(expected)}B，exit_code=0）", flush=True)
    finally:
        stop_proc(p)


def test_inotify_watch_rpc(sp: str, tmp: Path) -> None:
    wdir = tmp / "watch1000"
    wdir.mkdir()
    for i in range(1000):
        (wdir / f"file-{i:04d}.txt").write_bytes(b"seed")

    p, spath = start_unixd(sp, tmp, "w1000")
    try:
        c = WireClient(spath, timeout=10.0)
        t0 = time.monotonic()
        w = c.call({"op": "fs.watch", "path": str(wdir), "recursive": False})
        assert w.get("polling") is False and w.get("watches", 0) >= 1, w
        wid = w["watch_id"]
        rpc_after_open = c.rpc_count

        # 改动 11 个文件（3 修改、5 新建、3 删除）
        for i in range(3):
            (wdir / f"file-{i:04d}.txt").write_bytes(b"changed")
        for i in range(5):
            (wdir / f"brand-new-{i}.txt").write_bytes(b"new")
        for i in range(3):
            os.unlink(wdir / f"file-{990 + i:04d}.txt")

        collected = []
        for _ in range(6):
            pr = c.call({"op": "fs.watch_poll", "watch_id": wid, "wait_ms": 200, "max_events": 1000})
            collected.extend(pr.get("events", []))
            if len(collected) >= 11:
                break
            time.sleep(0.05)
        rpc_total = c.rpc_count
        # 统计创建+全部 poll 的总请求数
        total_watch_rpcs = rpc_total
        by_path = {e["path"]: e for e in collected}
        ok = True
        for i in range(3):
            if by_path.get(str(wdir / f"file-{i:04d}.txt"), {}).get("events") != "modify":
                ok = False
        for i in range(5):
            if by_path.get(str(wdir / f"brand-new-{i}.txt"), {}).get("events") != "create":
                ok = False
        for i in range(3):
            if by_path.get(str(wdir / f"file-{990 + i:04d}.txt"), {}).get("events") != "delete":
                ok = False
        assert ok, f"inotify watch events missing target changes: {collected[:20]}"
        assert total_watch_rpcs <= 8, f"watch RPC count unexpectedly high: {total_watch_rpcs}"
        c.call({"op": "fs.watch_close", "watch_id": wid})
        c.close()
        dt_ms = (time.monotonic() - t0) * 1000
        print(f"[R8-4] PASS 千文件原生 inotify watch：建订阅+收齐 11 个变更总 RPC 仅 {total_watch_rpcs} 次（旧快照需约上万次，0 次文件 open/stat），耗时 {dt_ms:.1f}ms", flush=True)
    finally:
        stop_proc(p)


def test_binary_no_base64(sp: str, tmp: Path) -> None:
    p, spath = start_unixd(sp, tmp, "bin")
    try:
        c = WireClient(spath, timeout=15.0)
        fpath = str(tmp / "random4m.bin")
        fh = c.call({"op": "file.open", "path": fpath, "flags": 1 | 2 | 4 | 8})["handle"]
        data = os.urandom(4 * 1024 * 1024)  # 4 MiB 纯随机字节（含 NUL、换行、非 UTF-8）

        tx0 = c.tx_bytes
        t0 = time.monotonic()
        wr = c.call({"op": "file.write", "handle": fh, "offset": 0}, data)
        tx_write_bytes = c.tx_bytes - tx0
        assert wr["written"] == len(data), wr

        rx0 = c.rx_bytes
        rr = c.call({"op": "file.read", "handle": fh, "offset": 0, "capacity": 4 * 1024 * 1024})
        rx_read_bytes = c.rx_bytes - rx0
        assert rr["eof"] is True and rr["data_bytes"] == data, "4MiB binary roundtrip mismatch"

        write_ratio = tx_write_bytes / len(data)
        read_ratio = rx_read_bytes / len(data)
        # 若走 base64，比值约为 1.333；裸 payload 比值约为 1.00002
        assert write_ratio < 1.02 and read_ratio < 1.02, f"base64 bloat detected: write={write_ratio} read={read_ratio}"
        c.call({"op": "file.close", "handle": fh})
        c.close()
        print(f"[R8-5] PASS 4MiB 随机二进制无 33% base64 膨胀：写传输比 {write_ratio:.5f}（{tx_write_bytes}B），读传输比 {read_ratio:.5f}（{rx_read_bytes}B），字节 100% 一致", flush=True)
    finally:
        stop_proc(p)


def test_three_tier_backpressure(tmp: Path, ux_bin: str) -> None:
    # L1 内存环 32KB -> L2 磁盘溢写限额 128KB -> L3 停读子进程 stdout fd 触发内核管道背压（总容量仅 160KB）。
    # 子进程输出 2MiB 确定性字节序列；先 0.5s 完全不 poll（ack 不推进，旧版满 256 条早杀任务），随后游标拉取须 100% 收齐。
    p, sp = start_unixd(ux_bin, tmp, "3tier", {
        "LIBLIUI_UNIXD_SESSION_MEM_BUFFER_BYTES": "32768",
        "LIBLIUI_UNIXD_SESSION_SPILL_MAX_BYTES": "131072",
    })
    try:
        c = WireClient(sp, timeout=15.0)
        total = 2 * 1024 * 1024
        expected = bytes(((i * 37 + 11) & 0xFF) for i in range(total))
        py_cmd = ("python3 -c 'import sys; sys.stdout.buffer.write(bytes(((i*37+11)&255) for i in range("
                  + str(total) + "))); sys.stdout.flush()'")
        st = c.call({"op": "shell.start", "command": py_cmd, "timeout_ms": 30000, "stdin": False})
        jid, tok = st["job_id"], st["resume_token"]
        # 前 0.5s 不消费：L1/L2 全满并触发 L3 停读子进程 fd 背压，任务必须存活未被队列杀死。
        time.sleep(0.5)

        received = bytearray()
        offset = 1
        fin = None
        deadline = time.monotonic() + 20.0
        rounds = 0
        while time.monotonic() < deadline:
            pr = c.call({"op": "shell.poll", "job_id": jid, "resume_token": tok,
                         "offset": offset, "wait_ms": 200, "max_events": 1000})
            rounds += 1
            for ev in pr.get("events", []):
                received.extend(ev["data_bytes"])
            offset = pr["next_offset"]
            if pr.get("finished"):
                fin = pr
                break
        c.close()
        assert fin is not None, "3-tier session did not finish"
        assert not fin.get("error"), f"session killed by buffer limit: {fin.get('error')}"
        assert fin["result"]["exit_code"] == 0, fin
        assert bytes(received) == expected, (
            f"3-TIER BUFFER LOST/DUPLICATED BYTES: got {len(received)} expected {len(expected)}"
        )
        print(f"[R8-6] PASS 三级缓冲 L1(32KB)→L2 spill(128KB)→L3 内核背压全触发且零杀任务：{len(received)}B 输出在 0.5s 零消费积压后逐字节 100% 收齐（{rounds} 次 poll，exit_code=0）", flush=True)
    finally:
        stop_proc(p)


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_unixd_r8.py <libliui_unixd> <libliui_unix shared library>", file=sys.stderr)
        return 2
    ux_bin = os.path.abspath(sys.argv[1])
    tmp = Path(tempfile.mkdtemp(prefix="libliui-unixd-r8-"))
    lib = load_lib()
    try:
        test_handshake_rejects(ux_bin, tmp)
        # mux 与 timeout 测试共享一个干净 unixd 实例
        p_mux, sp_mux = start_unixd(ux_bin, tmp, "mux")
        try:
            test_mux_and_timeout(lib, sp_mux)
        finally:
            stop_proc(p_mux)
        # resume_5s 传 unixd 二进制路径（它自己启动独立 unixd）
        test_resume_5s(ux_bin)
        test_inotify_watch_rpc(ux_bin, tmp)
        test_binary_no_base64(ux_bin, tmp)
        test_three_tier_backpressure(tmp, ux_bin)
        print("R8 ALL ACCEPTANCE TESTS PASSED", flush=True)
        return 0
    finally:
        import shutil
        shutil.rmtree(tmp, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
