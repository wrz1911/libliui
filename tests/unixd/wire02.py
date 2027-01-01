"""libliui-unix/0.2 测试客户端（供 unixd 与 jing remote 测试复用）。
真二进制帧：32B 定长小端头 + JSON 控制 + 裸 payload，无 base64。
后台 reader 线程按 req_id 路由，原生支持单连接多线程并发请求。
仅做测试侧便利适配（把裸 payload 切成 *_bytes 字段，不做任何 base64）。"""
import json
import os
import socket
import struct
import threading
import time

MAGIC = 0x324E554A  # 'JUN2'
VER = 2
T_REQ = 1
T_RESP = 2
T_EVENT = 3
T_CANCEL = 4
PROTO = "libliui-unix/0.2"
CAPS = ["mux", "raw_payload", "resume"]


def pack_frame(ftype, rid, obj, payload=b""):
    if isinstance(obj, bytes):
        jb = obj
    elif isinstance(obj, str):
        jb = obj.encode("utf-8")
    else:
        jb = json.dumps(obj, ensure_ascii=False).encode("utf-8")
    h = bytearray(32)
    struct.pack_into("<I", h, 0, MAGIC)
    struct.pack_into("<H", h, 4, VER)
    struct.pack_into("<H", h, 6, ftype)
    struct.pack_into("<I", h, 8, 0)
    struct.pack_into("<Q", h, 12, rid)
    struct.pack_into("<I", h, 20, len(jb))
    struct.pack_into("<Q", h, 24, len(payload))
    return bytes(h) + jb + payload


def _recv_exact(sock, n):
    buf = bytearray()
    while len(buf) < n:
        chunk = sock.recv(n - len(buf))
        if not chunk:
            raise EOFError("unixd socket closed")
        buf.extend(chunk)
    return bytes(buf)


def read_frame(sock):
    ftype, rid, obj, pb, _ = read_frame_exact(sock)
    return ftype, rid, obj, pb


def read_frame_exact(sock):
    h = _recv_exact(sock, 32)
    magic, ver, ftype = struct.unpack_from("<IHH", h, 0)
    rid = struct.unpack_from("<Q", h, 12)[0]
    jl = struct.unpack_from("<I", h, 20)[0]
    bl = struct.unpack_from("<Q", h, 24)[0]
    if magic != MAGIC or ver != VER:
        raise ValueError(f"bad frame header magic={magic:#x} ver={ver}")
    jb = _recv_exact(sock, jl)
    pb = _recv_exact(sock, bl)
    obj = json.loads(jb.decode("utf-8")) if jb else {}
    return ftype, rid, obj, pb, 32 + jl + bl


class WireClient:
    """线程安全的 0.2 多路复用客户端。自动管理 shell 的 resume_token 与游标 offset。"""

    def __init__(self, path, timeout=15.0, token=None, connect_timeout=5.0, hello=True):
        self.path = path
        self.timeout = timeout
        self.token = token
        self.s = None
        self._wlock = threading.Lock()
        self._plock = threading.Lock()
        self._pending = {}
        self._rid = 10
        self._stop = False
        self._reader = None
        self._sess = {}
        self._sess_lock = threading.Lock()
        self.rpc_count = 0
        self.tx_bytes = 0
        self.rx_bytes = 0
        self._connect_once(connect_timeout)
        self.hello_result = self.hello(token) if hello else {}

    def _connect_once(self, connect_timeout):
        deadline = time.monotonic() + connect_timeout
        last_err = None
        while time.monotonic() < deadline:
            s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            s.settimeout(15.0)
            try:
                s.connect(self.path)
                self.s = s
                self._stop = False
                self._reader = threading.Thread(target=self._read_loop, daemon=True)
                self._reader.start()
                return
            except OSError as e:
                s.close()
                last_err = e
                time.sleep(0.03)
        raise TimeoutError(f"connect {self.path} failed: {last_err}")

    def _read_loop(self):
        sock = self.s
        try:
            while not self._stop:
                ftype, rid, obj, pb, wlen = read_frame_exact(sock)
                self.rx_bytes += wlen
                with self._plock:
                    slot = self._pending.get(rid)
                if slot is None:
                    continue  # 已超时/取消请求的迟到帧：安全丢弃
                if ftype == T_EVENT:
                    with slot["cv"]:
                        slot["events"].append((obj, pb))
                        slot["cv"].notify_all()
                else:
                    with slot["cv"]:
                        slot["resp"] = (obj, pb)
                        slot["done"] = True
                        slot["cv"].notify_all()
        except Exception as e:
            with self._plock:
                pending = list(self._pending.values())
                self._pending.clear()
            for slot in pending:
                with slot["cv"]:
                    slot["done"] = True
                    slot["resp"] = ({"ok": False, "code": 5, "error": f"connection error: {e}"}, b"")
                    slot["cv"].notify_all()

    def hello(self, token=None):
        tok = token if token is not None else self.token
        req = {"op": "hello", "protocol": PROTO, "capabilities": list(CAPS)}
        if tok is not None:
            req["token"] = tok
        resp, _ = self.call_raw(req)
        if not resp.get("ok"):
            raise RuntimeError(f"hello failed: {resp}")
        return resp["result"]

    def reconnect(self):
        self.close_socket_only()
        self._connect_once(5.0)
        return self.hello()

    def close_socket_only(self):
        self._stop = True
        s = self.s
        if s is not None:
            try:
                s.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass
            try:
                s.close()
            except OSError:
                pass
        with self._plock:
            for slot in self._pending.values():
                with slot["cv"]:
                    slot["done"] = True
                    slot["resp"] = ({"ok": False, "code": 5, "error": "closed locally"}, b"")
                    slot["cv"].notify_all()
            self._pending.clear()

    def close(self):
        self.close_socket_only()

    def __enter__(self):
        return self

    def __exit__(self, *a):
        self.close()

    def cancel(self, rid):
        with self._wlock:
            self.s.sendall(pack_frame(T_CANCEL, rid, {}))

    def call_raw(self, obj, payload=b"", timeout=None, on_event=None):
        rid = None
        with self._plock:
            self._rid += 1
            rid = self._rid
            slot = {"cv": threading.Condition(), "done": False, "resp": None, "events": []}
            self._pending[rid] = slot
        frame = pack_frame(T_REQ, rid, obj, payload)
        try:
            with self._wlock:
                self.s.sendall(frame)
            self.rpc_count += 1
            self.tx_bytes += len(frame)
        except Exception as e:
            with self._plock:
                self._pending.pop(rid, None)
            return {"ok": False, "code": 5, "error": f"send error: {e}"}, b""
        deadline = time.monotonic() + (self.timeout if timeout is None else timeout)
        emitted = 0
        with slot["cv"]:
            while True:
                while emitted < len(slot["events"]):
                    ev = slot["events"][emitted]
                    emitted += 1
                    if on_event is not None:
                        slot["cv"].release()
                        try:
                            on_event(ev[0], ev[1])
                        finally:
                            slot["cv"].acquire()
                if slot["done"]:
                    break
                rem = deadline - time.monotonic()
                if rem <= 0:
                    self.cancel(rid)
                    with self._plock:
                        self._pending.pop(rid, None)
                    return {"ok": False, "code": 5, "error": "client call timed out"}, b""
                slot["cv"].wait(min(rem, 0.5))
        with self._plock:
            self._pending.pop(rid, None)
        resp, pb = slot["resp"]
        # 把残留 events 塞进返回信封外供 stream 提取
        self._last_events = slot["events"]
        return resp, pb

    def call_stream(self, obj, payload=b"", timeout=20.0):
        """跑 shell.run.stream，返回 (resp_envelope, events列表[{event,stream,data_bytes}])"""
        evs = []
        def cb(meta, data):
            evs.append({"event": meta.get("event", "shell.output"),
                        "stream": meta.get("stream", "stdout"),
                        "data_bytes": data})
        resp, pb = self.call_raw(obj, payload, timeout=timeout, on_event=cb)
        out = {}
        if resp.get("ok"):
            r = dict(resp["result"])
            self._fill_run_bytes(r, pb)
            out = {"ok": True, "result": r}
        else:
            out = resp
        return out, evs

    @staticmethod
    def _fill_run_bytes(r, pb):
        ol = r.get("stdout_length", 0)
        el = r.get("stderr_length", 0)
        if isinstance(ol, int) and isinstance(el, int) and ol + el <= len(pb):
            r["stdout_bytes"] = pb[:ol]
            r["stderr_bytes"] = pb[ol:ol + el]

    def call(self, obj, payload=b"", timeout=None):
        """发送 0.2 请求，ok=False 抛 RuntimeError，ok=True 返回带便利 bytes 字段的 result dict。"""
        op = obj.get("op")
        explicit_offset = "offset" in obj
        explicit_tok = "resume_token" in obj
        req = dict(obj)
        if op in ("shell.poll", "shell.input", "shell.signal", "shell.stop", "shell.resize"):
            jid = req.get("job_id")
            with self._sess_lock:
                info = self._sess.get(jid)
            if info:
                if not explicit_tok:
                    req["resume_token"] = info["token"]
                if op == "shell.poll" and not explicit_offset:
                    req["offset"] = info["offset"]
        resp, pb = self.call_raw(req, payload, timeout=timeout)
        if not resp.get("ok"):
            raise RuntimeError(str(resp.get("error", resp)))
        r = resp.get("result", {})
        if op == "shell.start" and isinstance(r, dict) and "job_id" in r:
            with self._sess_lock:
                self._sess[r["job_id"]] = {"token": r.get("resume_token", ""), "offset": 1}
        elif op == "shell.poll" and isinstance(r, dict):
            for ev in r.get("events", []):
                off = ev.get("offset", 0)
                ln = ev.get("length", 0)
                ev["data_bytes"] = pb[off:off + ln]
            if "result" in r and isinstance(r["result"], dict):
                fr = r["result"]
                ol = fr.get("stdout_length", 0)
                el = fr.get("stderr_length", 0)
                so = fr.get("stdout_offset", 0)
                se = fr.get("stderr_offset", 0)
                fr["stdout_bytes"] = pb[so:so + ol]
                fr["stderr_bytes"] = pb[se:se + el]
            if not explicit_offset:
                with self._sess_lock:
                    if req.get("job_id") in self._sess and "next_offset" in r:
                        self._sess[req["job_id"]]["offset"] = r["next_offset"]
        elif "eof" in r and "length" in r:
            r["data_bytes"] = pb
        elif "done" in r and not r.get("done"):
            r["name_bytes"] = pb
        elif "exit_code" in r and "stdout_length" in r:
            self._fill_run_bytes(r, pb)
        return r
