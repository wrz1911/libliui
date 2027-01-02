#!/usr/bin/env python3
"""R2 acceptance: honest wall-clock timeout & determinism surface.
- Fake model fault primitives (first_byte_delay_ms, drop_after_chunks TCP RST, 429+Retry-After);
- Session-level timeout settings (settings.set session overrides + global KV auto-read before turn);
- Repro pack timeout settings snapshot recording, replay injection, timeout_scale scaling.
No virtual clock is injected into sockets/processes; all timeouts happen on real wall clock in milliseconds."""

from __future__ import annotations

import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
import urllib.error
import urllib.request
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit.fake_model import FakeModelServer
from testkit.repro_pack import record_repro, replay_repro

NL = chr(10)
CRLF = chr(13) + chr(10)
PROTO = "libliui-jing-rpc/2"


class RpcClient:
    def __init__(self, path: str):
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        deadline = time.monotonic() + 10.0
        self.sock.settimeout(5.0)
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
                try:
                    self.send_raw({"type": "approval", "request_id": obj.get("request_id", ""), "allow": True})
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
        with self.cv:
            self.sock.sendall((json.dumps(msg, ensure_ascii=False) + NL).encode("utf-8"))

    def call(self, payload: dict, timeout: float = 20.0) -> dict:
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
                    raise TimeoutError(f"rpc timeout {payload.get('type')}")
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


def check_fake_model_fault_primitives() -> dict:
    srv = FakeModelServer(handler=lambda req, idx, ctx: {
        "content": "first byte late hello",
        "first_byte_delay_ms": 350,
    })
    try:
        t0 = time.monotonic()
        with urllib.request.urlopen(srv.endpoint, data=b'{"model":"fake","messages":[],"stream":true}', timeout=5) as resp:
            body = resp.read()
        dt = time.monotonic() - t0
        assert 0.30 <= dt < 2.0 and b"data:" in body and b"late hello" in body, f"first_byte_delay_ms not honored: dt={dt:.3f}"
    finally:
        srv.close()

    srv2 = FakeModelServer(handler=lambda req, idx, ctx: {
        "content": "PART_ALPHA PART_BETA PART_GAMMA PART_DELTA",
        "drop_after_chunks": 1,
    })
    try:
        port = int(srv2.endpoint.split(":")[2].split("/")[0])
        got_bytes = bytearray()
        rst_seen = False
        s = socket.create_connection(("127.0.0.1", port), timeout=5.0)
        req_body = b'{"model":"fake","messages":[],"stream":true}'
        req = (
            b"POST /chat/completions HTTP/1.1" + CRLF.encode()
            + b"Host: 127.0.0.1" + CRLF.encode()
            + f"Content-Length: {len(req_body)}".encode() + CRLF.encode()
            + b"Connection: close" + CRLF.encode() + CRLF.encode()
            + req_body
        )
        s.sendall(req)
        try:
            while True:
                chunk = s.recv(65536)
                if not chunk:
                    break
                got_bytes.extend(chunk)
        except ConnectionResetError:
            rst_seen = True
        finally:
            s.close()
        txt = got_bytes.decode("utf-8", "replace")
        body_part = txt.split(CRLF + CRLF, 1)[-1]
        assert "PART_" in body_part, f"partial body missing: {txt[-300:]}"
        assert "finish_reason" not in body_part and "usage" not in body_part, f"finish/usage leaked in dropped stream: {body_part}"
        assert rst_seen, "expected TCP RST on drop_after_chunks"
        assert len(srv2.completed_requests) == 0, "dropped stream must not count as completed"
    finally:
        srv2.close()

    srv3 = FakeModelServer(handler=lambda req, idx, ctx: {
        "status": 429, "headers": {"Retry-After": "1"}, "error": "rate limited test",
    })
    try:
        code = None
        retry_after = None
        try:
            urllib.request.urlopen(srv3.endpoint, data=b'{"model":"fake","messages":[]}', timeout=5)
        except urllib.error.HTTPError as e:
            code = e.code
            retry_after = e.headers.get("Retry-After")
        assert code == 429 and retry_after == "1", (code, retry_after)
    finally:
        srv3.close()
    return {"first_byte_delay_ms_ok": True, "drop_after_chunks_rst_ok": True, "http_429_retry_after_ok": True}


def check_session_timeout_settings(jing_bin: str) -> dict:
    model = FakeModelServer(handler=lambda req, idx, ctx: (
        {"content": "late response after 1.2s", "first_byte_delay_ms": 1200}
        if any("trigger_slow_first_byte" in str(m.get("content", "")) for m in (req.get("messages") or []) if isinstance(m, dict) and m.get("role") == "user")
        else "FAST_OK_DEFAULT"
    ))
    with tempfile.TemporaryDirectory(prefix="jing-r2-timeout-") as tmp:
        state = os.path.join(tmp, "state")
        ws = os.path.join(tmp, "ws")
        os.makedirs(ws, exist_ok=True)
        env = dict(os.environ)
        for k in ("WAYLAND_DISPLAY", "WAYLAND_SOCKET", "DISPLAY", "XAUTHORITY"):
            env.pop(k, None)
        env.update({
            "JING_ENDPOINT": model.endpoint,
            "JING_API_KEY": "k",
            "JING_MODEL": "fake-model",
            "JING_SEARCH_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_STATE_DIR": state,
            "JING_WORKSPACE": ws,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_LANDLOCK_SANDBOX": "0",
        })
        proc = subprocess.Popen(
            [jing_bin, "--mode", "rpc", "--serve", "--headless"],
            env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        )
        sock_path = os.path.join(state, "rpc-server.sock")
        deadline = time.monotonic() + 10.0
        while time.monotonic() < deadline and not os.path.exists(sock_path):
            time.sleep(0.05)
        cl = RpcClient(sock_path)
        try:
            assert cl.call({"type": "hello", "protocol": PROTO}).get("ok") is True
            sa = cl.call({"type": "session.new"})["data"]["id"]
            sb = cl.call({"type": "session.new"})["data"]["id"]

            rs = cl.call({"type": "settings.set", "session_id": sa,
                          "model_first_byte_timeout_ms": 200,
                          "model_retry_backoff_ms": 10,
                          "model_retry_max_backoff_ms": 20})
            assert rs.get("ok") and rs["data"]["model_first_byte_timeout_ms"] == 200 and rs["data"]["model_retry_backoff_ms"] == 10, rs

            def run_slow_and_measure(sid: str) -> tuple[float, str]:
                def base_max_seq() -> int:
                    ents = cl.call({"type": "session.entries", "session_id": sid, "limit": 500})["data"]["entries"]
                    return max((int(e.get("seq", 0)) for e in ents), default=0)
                bseq = base_max_seq()
                t0 = time.monotonic()
                r = cl.call({"type": "prompt", "session_id": sid, "text": "trigger_slow_first_byte"})
                assert r.get("ok") is True, r
                time.sleep(0.03)  # allow slot worker to enter running state
                deadline = t0 + 12.0
                while time.monotonic() < deadline:
                    st = cl.call({"type": "get_state", "session_id": sid})["data"]
                    dt = time.monotonic() - t0
                    if not st.get("busy"):
                        ents = [e for e in cl.call({"type": "session.entries", "session_id": sid, "limit": 500})["data"]["entries"] if int(e.get("seq", 0)) > bseq]
                        # Turn finished when new assistant/error/process terminal entry persisted and busy false:
                        non_user_new = [e for e in ents if e.get("kind") != "user"]
                        if non_user_new:
                            summary = " | ".join(f"{e.get('kind')}:{str(e.get('text',''))[:100]}" for e in non_user_new[-6:])
                            # Ensure slow reply was NOT accepted as success: if 'late response' in an assistant success entry at >1.15s, fail explicitly
                            slow_ok = any(e.get("kind") == "assistant" and "late response after 1.2s" in str(e.get("text", "")) for e in non_user_new)
                            return dt, ("SLOW_ACCEPTED " if slow_ok else "TIMED_OUT ") + summary
                    time.sleep(0.025)
                return time.monotonic() - t0, "TEST_LOOP_TIMEOUT"

            t_a0 = time.monotonic()
            dt_a, st_a = run_slow_and_measure(sa)
            print(f"R2 session A first-byte 200ms dt={dt_a:.3f}s status={st_a}", flush=True)
            assert dt_a < 1.15 and not st_a.startswith("SLOW_ACCEPTED") and "200 ms" in st_a, f"session A 200ms timeout not effective: dt={dt_a:.3f} {st_a}"

            db = os.path.join(state, "jing.sqlite3")
            con = sqlite3.connect(db, timeout=5.0)
            con.execute("PRAGMA busy_timeout=5000")
            con.execute("INSERT OR REPLACE INTO app_settings(key, value, updated_at) VALUES('model_first_byte_timeout_ms', '250', ?)", (int(time.time() * 1000),))
            con.commit()
            con.close()
            try:
                dt_b, st_b = run_slow_and_measure(sb)
                print(f"R2 session B global KV first-byte 250ms dt={dt_b:.3f}s status={st_b}", flush=True)
                assert not st_b.startswith("SLOW_ACCEPTED") and "250 ms" in st_b, f"global KV 250ms timeout not effective: dt={dt_b:.3f} {st_b}"
            finally:
                con = sqlite3.connect(db, timeout=5.0)
                con.execute("DELETE FROM app_settings WHERE key='model_first_byte_timeout_ms'")
                con.commit()
                con.close()

            return {
                "session_a_200ms_timeout_elapsed_s": round(dt_a, 3),
                "global_kv_auto_read_250ms_elapsed_s": round(dt_b, 3),
                "model_delay_configured_s": 1.2,
                "settings_set_timeout_roundtrip_ok": True,
            }
        finally:
            cl.close()
            if proc.poll() is None:
                proc.terminate()
                try:
                    proc.wait(timeout=6)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
            model.close()


def check_repro_timeout_snapshot(jing_bin: str) -> dict:
    with tempfile.TemporaryDirectory(prefix="jing-r2-repro-") as tmp:
        pack_dir = os.path.join(tmp, "pack")
        tsettings = {"model_stream_idle_timeout_ms": 8000, "model_retry_backoff_ms": 25}
        steps = [
            {"method": "command", "params": {"name": "wish.submit", "args": {"text": "复现包超时配置测试回合"}}, "delay_ms": 200},
        ]
        rec = record_repro(
            jing_bin, steps, pack_dir,
            default_reply="超时快照录制固定回复内容",
            settle_ms=4500,
            session_timeout_settings=tsettings,
        )
        assert rec["ledger"]["row_count"] >= 1, rec
        meta = json.loads((Path(pack_dir) / "meta.json").read_text(encoding="utf-8"))
        assert meta.get("timeout_clock_mode") == "real_wall_clock_ms", meta
        st_saved = meta.get("session_timeouts") or {}
        assert st_saved.get("model_stream_idle_timeout_ms") == 8000 and st_saved.get("model_retry_backoff_ms") == 25, st_saved

        rep1 = replay_repro(pack_dir, jing_bin)
        assert rep1["applied_timeouts"].get("model_stream_idle_timeout_ms") == 8000, rep1["applied_timeouts"]
        assert rep1["ok"] is True and rep1["ledger_ok"] is True, rep1

        rep2 = replay_repro(pack_dir, jing_bin, timeout_scale=2.0)
        assert rep2["applied_timeouts"].get("model_stream_idle_timeout_ms") == 16000 and rep2["applied_timeouts"].get("model_retry_backoff_ms") == 50, rep2["applied_timeouts"]
        assert rep2["ok"] is True and rep2["ledger_ok"] is True, rep2

        return {
            "repro_meta_saved_timeouts": st_saved,
            "repro_replay_auto_injected_ok": True,
            "repro_replay_timeout_scale_2x_ok": True,
            "ledger_exact_match": True,
        }


def main() -> int:
    jing_bin = os.path.abspath(sys.argv[1])
    try:
        out = {}
        out["fault_primitives"] = check_fake_model_fault_primitives()
        out["session_timeouts"] = check_session_timeout_settings(jing_bin)
        out["repro_pack"] = check_repro_timeout_snapshot(jing_bin)
        print("R2_RESULT " + json.dumps(out, ensure_ascii=False), flush=True)
        return 0
    except Exception:
        import traceback
        traceback.print_exc()
        return 1


if __name__ == "__main__":
    raise SystemExit(main())
