#!/usr/bin/env python3
"""M3 RPC end-to-end: server-side client_msg_id idempotency and multi-client inbox 0 loss/0 dup."""
from __future__ import annotations

import json
import os
import queue
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
    calls_lock = threading.Lock()
    completed_calls = 0

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        _ = self.rfile.read(length)
        body_text = "M3-OK"
        # Simulate small model latency so concurrent prompts queue inside SessionInbox:
        time.sleep(0.01)
        sse = (
            "data: " + json.dumps({"choices": [{"index": 0, "delta": {"content": body_text}}]}) + "\n\n"
            + "data: " + json.dumps({"choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}], "usage": {"prompt_tokens": 30, "completion_tokens": 4, "total_tokens": 34}}) + "\n\n"
            + "data: [DONE]\n\n"
        ).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        self.wfile.write(sse)
        self.wfile.flush()
        with type(self).calls_lock:
            type(self).completed_calls += 1

    def log_message(self, *args) -> None:
        pass


class Client:
    def __init__(self, sock_path: str) -> None:
        self.sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        deadline = time.monotonic() + 10
        while True:
            try:
                self.sock.connect(sock_path)
                break
            except OSError:
                if time.monotonic() > deadline:
                    raise
                time.sleep(0.03)
        self.f = self.sock.makefile("rb")
        self.cv = threading.Condition()
        self.resp: dict[int, dict] = {}
        self.next_id = 0
        self.alive = True
        threading.Thread(target=self._read, daemon=True).start()

    def _read(self) -> None:
        for line in self.f:
            try:
                m = json.loads(line.decode("utf-8"))
            except Exception:
                continue
            with self.cv:
                if m.get("type") == "response":
                    self.resp[m.get("id")] = m
                self.cv.notify_all()

    def call(self, payload: dict, timeout: float = 15.0) -> dict:
        with self.cv:
            self.next_id += 1
            cid = self.next_id
            self.sock.sendall((json.dumps(dict(payload, id=cid), ensure_ascii=False) + "\n").encode("utf-8"))
            deadline = time.monotonic() + timeout
            while cid not in self.resp:
                if not self.alive:
                    raise RuntimeError("closed")
                rem = deadline - time.monotonic()
                if rem <= 0:
                    raise TimeoutError(f"timeout {payload}")
                self.cv.wait(min(rem, 0.2))
            return self.resp.pop(cid)

    def close(self) -> None:
        try:
            self.sock.shutdown(socket.SHUT_RDWR)
            self.sock.close()
        except OSError:
            pass


def main() -> int:
    binary = os.path.abspath(sys.argv[1])
    ModelHandler.completed_calls = 0
    srv = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    try:
        with tempfile.TemporaryDirectory(prefix="jing-m3-e2e-") as root:
            state = os.path.join(root, "state")
            ws = os.path.join(root, "ws")
            os.makedirs(ws, exist_ok=True)
            env = os.environ.copy()
            env.update({
                "JING_STATE_DIR": state,
                "JING_WORKSPACE": ws,
                "JING_ENDPOINT": f"http://127.0.0.1:{srv.server_port}/chat/completions",
                "JING_API_KEY": "k",
                "JING_MODEL": "fake-model",
                "JING_DESKTOP_NOTIFY": "0",
                "JING_LANDLOCK_SANDBOX": "0",
            })
            proc = subprocess.Popen(
                [binary, "--mode", "rpc", "--serve", "--headless"],
                env=env, stdin=subprocess.DEVNULL, stdout=subprocess.PIPE, stderr=subprocess.PIPE, text=True,
            )
            sock_path = os.path.join(state, "rpc-server.sock")
            c1 = c2 = c3 = None
            try:
                c1 = Client(sock_path)
                c2 = Client(sock_path)
                c3 = Client(sock_path)
                assert c1.call({"type": "hello", "protocol": "libliui-jing-rpc/2"})["ok"] is True

                # 1. Idempotency AFTER completion: send once, wait turn complete, resend 10x.
                r1 = c1.call({"type": "prompt", "text": "unique-idem-body-M3", "client_msg_id": "dup-key-after-done"})
                assert r1.get("ok") is True, r1
                db_path = os.path.join(state, "jing.sqlite3")
                deadline = time.monotonic() + 15
                done_first = False
                while time.monotonic() < deadline:
                    st = c1.call({"type": "get_state"})
                    db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=5)
                    n = db.execute("SELECT COUNT(*) FROM events WHERE text LIKE '%unique-idem-body-M3%' AND kind='user'").fetchone()[0]
                    db.close()
                    if n == 1 and not st["data"].get("busy", True):
                        done_first = True
                        break
                    time.sleep(0.05)
                assert done_first, "first idem turn did not finish"

                for _ in range(10):
                    rr = c1.call({"type": "prompt", "text": "unique-idem-body-M3", "client_msg_id": "dup-key-after-done"})
                    assert rr.get("ok") is True and rr["data"].get("deduplicated") is True, rr
                time.sleep(0.3)

                db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
                idem_rows = db.execute(
                    "SELECT COUNT(*) FROM events WHERE text LIKE '%unique-idem-body-M3%' AND kind='user'"
                ).fetchone()[0]
                db.close()
                assert idem_rows == 1, f"idempotent resend after completion inserted {idem_rows} user rows (expected 1)!"
                calls_after_idem = ModelHandler.completed_calls
                assert calls_after_idem == 1, f"model completed_calls after idem={calls_after_idem} (expected 1)"

                # 2. 3 clients concurrently push 20 unique messages each (60 total), each with client_msg_id.
                # Allow non-owner queueing. Resend each twice from client side (aggressive retry on lock_queue ok:false)
                # and prove server-side client_msg_id dedup means ZERO duplicate execution!
                errors = []
                N_PER = 25
                TOTAL = 3 * N_PER
                def producer(client, tag, idx_base):
                    try:
                        for i in range(N_PER):
                            token = f"TOK-{tag}-{idx_base + i}"
                            # Send twice initially + retry on explicit backpressure (排队已满).
                            accepted_once = False
                            for attempt in range(60):
                                r = client.call({
                                    "type": "prompt", "text": f"{token} body",
                                    "client_msg_id": f"cmid-{tag}-{idx_base + i}",
                                }, timeout=20)
                                err_txt = str(r.get("error", ""))
                                is_queued_receipt = (not r.get("ok")) and ("已排队（第" in err_txt)
                                if r.get("ok") is True or is_queued_receipt:
                                    accepted_once = True
                                    if attempt >= 1:
                                        break  # sent at least twice to verify idempotency on retries
                                    continue
                                # Backpressure (排队已满): sleep briefly and retry SAME client_msg_id.
                                time.sleep(0.06)
                            if not accepted_once:
                                raise RuntimeError(f"message {token} never accepted after backpressure retries")
                    except Exception as e:
                        errors.append(str(e))

                threads = [
                    threading.Thread(target=producer, args=(c1, "A", 1000)),
                    threading.Thread(target=producer, args=(c2, "B", 2000)),
                    threading.Thread(target=producer, args=(c3, "C", 3000)),
                ]
                for t in threads:
                    t.start()
                for t in threads:
                    t.join()
                assert not errors, f"producer errors: {errors}"

                # Wait until all 60 tokens have landed in events as user kind (or timeout).
                deadline = time.monotonic() + 120
                final_ok = False
                while time.monotonic() < deadline:
                    st = c1.call({"type": "get_state"})
                    busy = st["data"].get("busy", True)
                    queued = st["data"].get("queued", 0)
                    db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=5)
                    total_rows = db.execute(
                        "SELECT COUNT(*) FROM events WHERE kind='user' AND text LIKE 'TOK-%'"
                    ).fetchone()[0]
                    db.close()
                    if total_rows >= TOTAL and not busy and queued == 0:
                        # grace to ensure nothing else pops:
                        time.sleep(0.6)
                        db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True, timeout=5)
                        final_rows = db.execute(
                            "SELECT text FROM events WHERE kind='user' AND text LIKE 'TOK-%'"
                        ).fetchall()
                        db.close()
                        if len(final_rows) == TOTAL:
                            final_ok = True
                            break
                    time.sleep(0.15)

                db = sqlite3.connect(f"file:{db_path}?mode=ro", uri=True)
                rows = db.execute("SELECT text FROM events WHERE kind='user' AND text LIKE 'TOK-%'").fetchall()
                db.close()
                prefixes = [r[0].split(" ")[0] for r in rows]
                uniq = set(prefixes)
                assert not errors
                assert len(prefixes) == TOTAL and len(uniq) == TOTAL and final_ok, (
                    f"concurrent {TOTAL} messages (with backpressure retries & repeats) produced {len(prefixes)} rows, {len(uniq)} unique; expected {TOTAL}/{TOTAL} (0 loss 0 dup)"
                )
                print(f"PASS M3 RPC e2e: idem resend 10x after completion -> 1 row/1 model call; 3 clients x 25 msgs w/ backpressure+repeat -> 75 unique rows (0 loss 0 dup)", flush=True)
                return 0
            finally:
                for c in (c1, c2, c3):
                    if c:
                        c.close()
                proc.terminate()
                try:
                    proc.wait(timeout=6)
                except subprocess.TimeoutExpired:
                    proc.kill()
                    proc.wait(timeout=5)
    finally:
        srv.shutdown()
        srv.server_close()


if __name__ == "__main__":
    raise SystemExit(main())
