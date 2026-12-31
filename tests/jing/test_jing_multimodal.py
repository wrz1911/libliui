#!/usr/bin/env python3
"""End-to-end RPC test for DS-C1 multimodal budgets, offload and byte stability.

Uses a local loopback fake model server (including GET /models) and temporary
JING_STATE_DIR. No external network calls. Run:
  python3 tests/jing/test_jing_multimodal.py ./build-jing-release/libliui_jing
"""

from __future__ import annotations

import json
import os
import shutil
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def make_solid_png(w: int, h: int, rgba: tuple[int, int, int, int]) -> bytes:
    row = b"\x00" + bytes(rgba) * w
    raw = row * h

    def chunk(tag: bytes, data: bytes) -> bytes:
        return (
            struct.pack(">I", len(data))
            + tag
            + data
            + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)
        )

    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw, 9))
        + chunk(b"IEND", b"")
    )


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_multimodal.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    if not os.path.isfile(binary):
        return 2

    state_dir = tempfile.mkdtemp(prefix="jing-mm-test-")
    tmp_imgs = tempfile.mkdtemp(prefix="jing-mm-imgs-")
    proc: subprocess.Popen | None = None
    reqs: list[tuple[int, dict]] = []
    rlock = threading.Lock()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            payload = {
                "object": "list",
                "data": [
                    {"id": "deepseek-flash", "input_modalities": ["text", "image"], "context_window": 1048576},
                    {"id": "deepseek-v4-pro", "input_modalities": ["text"], "context_window": 1048576},
                ],
            }
            body = json.dumps(payload).encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)
            try:
                body = json.loads(raw.decode("utf-8"))
            except Exception:
                body = {}
            with rlock:
                reqs.append((len(raw), body))
            chunk = {
                "choices": [{"index": 0, "delta": {"content": f"第{len(reqs)}轮回复"}, "finish_reason": "stop"}],
                "usage": {"prompt_tokens": 500, "completion_tokens": 5, "total_tokens": 505},
            }
            out = ("data: " + json.dumps(chunk, ensure_ascii=False) + "\n\ndata: [DONE]\n\n").encode("utf-8")
            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream")
            self.send_header("Content-Length", str(len(out)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(out)

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    try:
        img_paths = []
        for i in range(26):
            p = os.path.join(tmp_imgs, f"img_{i}.png")
            with open(p, "wb") as f:
                f.write(make_solid_png(64, 64, (i * 9 % 255, 120, 200 - (i * 5 % 200), 255)))
            img_paths.append(p)

        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env["JING_STATE_DIR"] = state_dir
        env["JING_ENDPOINT"] = f"http://127.0.0.1:{port}/chat/completions"
        env.pop("JING_API_KEY", None)
        env.pop("DEEPSEEK_API_KEY", None)
        env["JING_API_KEY"] = "fake-mm-key"
        env["JING_MODEL"] = "deepseek-flash"
        env.pop("JING_MODEL_IMAGE", None)

        proc = subprocess.Popen(
            [binary, "--mode", "rpc"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env=env, text=True, bufsize=1,
        )
        events: list[dict] = []
        elock = threading.Lock()

        def reader():
            assert proc.stdout is not None
            for line in proc.stdout:
                line = line.strip()
                if line.startswith("{"):
                    try:
                        o = json.loads(line)
                        if isinstance(o, dict) and o.get("type") == "event":
                            with elock:
                                events.append(o)
                    except Exception:
                        pass

        threading.Thread(target=reader, daemon=True).start()
        assert proc.stdin is not None

        def send_prompt_and_wait(idx: int, text: str, image_path: str | None = None) -> bool:
            payload = {"id": idx, "type": "prompt", "text": text}
            if image_path:
                payload["image_path"] = image_path
            proc.stdin.write(json.dumps(payload) + "\n")
            proc.stdin.flush()
            deadline = time.monotonic() + 25.0
            while time.monotonic() < deadline:
                with elock:
                    finished = sum(1 for e in events if e.get("event") in ("turn_finished", "turn_cancelled"))
                    errs = [e for e in events if e.get("event") == "error"]
                if finished >= idx:
                    return len(errs) == 0
                time.sleep(0.05)
            return False

        failures: list[str] = []
        # 连续 25 轮各发一张不同图片
        for turn in range(1, 26):
            ok = send_prompt_and_wait(turn, f"第{turn}轮看图", img_paths[turn - 1])
            if not ok:
                failures.append(f"turn {turn} failed or emitted error event")
                break

        # 通过 settings.set 切到纯文本 v4-pro 再发一张带图 prompt
        proc.stdin.write(json.dumps({"id": 100, "type": "settings.set", "model": "deepseek-v4-pro", "reasoning_effort": "high"}) + "\n")
        proc.stdin.flush()
        time.sleep(0.3)
        ok_pro = send_prompt_and_wait(26, "纯文本模型看图测试", img_paths[25])
        if not ok_pro:
            failures.append("v4-pro image placeholder turn failed")

        try:
            proc.stdin.write(json.dumps({"id": 999, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)

        with rlock:
            model_reqs = [(sz, b) for sz, b in reqs if "messages" in b]
        if len(model_reqs) < 26:
            failures.append(f"expected >=26 model requests, got {len(model_reqs)}")
        else:
            def extract_image_urls(body):
                urls = []
                for m in body.get("messages", []):
                    c = m.get("content")
                    if isinstance(c, list):
                        for p in c:
                            if isinstance(p, dict) and p.get("type") == "image_url":
                                urls.append(p.get("image_url", {}).get("url", ""))
                return urls

            urls_t1 = extract_image_urls(model_reqs[0][1])
            urls_t2 = extract_image_urls(model_reqs[1][1])
            urls_t5 = extract_image_urls(model_reqs[4][1])
            if not urls_t1 or urls_t1[0] != (urls_t2[0] if urls_t2 else None) or urls_t1[0] != (urls_t5[0] if urls_t5 else None):
                failures.append("same historical image url bytes changed across turns before offload")

            urls_t25 = extract_image_urls(model_reqs[24][1])
            # 确认第 25 轮中卸载文本占位存在，且 inline image_url 数量受控（<=20）
            dump_t25 = json.dumps(model_reqs[24][1], ensure_ascii=False)
            if len(urls_t25) > 20:
                failures.append(f"offload did not cap inline images at <=20: got {len(urls_t25)}")
            if "卸载" not in dump_t25:
                failures.append("offloaded placeholder text not found in 25-image turn")

            # 字节上界：第 25 轮虽有更多文本历史，但图片块数量受控，总请求字节不应随图片数无界翻倍
            size_t10 = model_reqs[9][0]
            size_t25 = model_reqs[24][0]
            if size_t25 > size_t10 * 2 + 20000:
                failures.append(f"request byte size not bounded by offload: t10={size_t10}, t25={size_t25}")

            # v4-pro 最后一轮请求不含 image_url，包含带真实尺寸 64x64 的占位文本
            last_body = model_reqs[-1][1]
            last_dump = json.dumps(last_body, ensure_ascii=False)
            if "image_url" in last_dump:
                failures.append("v4-pro request still contains image_url part")
            if "64x64" not in last_dump or "不支持原生图片输入" not in last_dump:
                failures.append(f"v4-pro placeholder missing artifact dimensions 64x64 or reason: {last_dump[-500:]}")

        if failures:
            for f in failures:
                print("FAIL:", f, file=sys.stderr)
            return 1
        print("PASS: multimodal byte stability, quantum offload request bound and v4-pro placeholder with real dims verified")
        return 0
    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
        try:
            srv.shutdown()
            srv.server_close()
        except Exception:
            pass
        shutil.rmtree(state_dir, ignore_errors=True)
        shutil.rmtree(tmp_imgs, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
