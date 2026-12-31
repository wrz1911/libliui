#!/usr/bin/env python3
"""End-to-end RPC test for DS-C2 (DeepSeek Files API upload, cache reuse, stale-id and quota recovery).

Uses a local loopback fake server for /files and /chat/completions with an isolated
temporary JING_STATE_DIR. No external network calls. Run:
  python3 tests/jing/test_jing_files_api.py ./build-jing-release/libliui_jing
"""

from __future__ import annotations

import json
import os
import shutil
import stat
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

FAKE_KEY = "files-e2e-fake-api-key-7788"


def make_png(w: int, h: int, rgba: tuple[int, int, int, int]) -> bytes:
    raw = (b"\x00" + bytes(rgba) * w) * h

    def chunk(tag: bytes, data: bytes) -> bytes:
        return struct.pack(">I", len(data)) + tag + data + struct.pack(">I", zlib.crc32(tag + data) & 0xFFFFFFFF)

    return (
        b"\x89PNG\r\n\x1a\n"
        + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 6, 0, 0, 0))
        + chunk(b"IDAT", zlib.compress(raw))
        + chunk(b"IEND", b"")
    )


def parse_multipart(body: bytes, content_type: str) -> tuple[list[str], dict[str, bytes], bool]:
    """Parse multipart body strictly; returns (ordered field names, fields, purpose_before_file)."""
    marker = "boundary="
    idx = content_type.find(marker)
    if idx < 0:
        return [], {}, False
    boundary = content_type[idx + len(marker):].strip().strip('"').encode("ascii")
    delim = b"--" + boundary
    parts = body.split(delim)
    names: list[str] = []
    fields: dict[str, bytes] = {}
    for part in parts[1:]:
        if part.startswith(b"--"):
            break
        if part.startswith(b"\r\n"):
            part = part[2:]
        hdr_end = part.find(b"\r\n\r\n")
        if hdr_end < 0:
            continue
        header_text = part[:hdr_end].decode("utf-8", "replace")
        content = part[hdr_end + 4:]
        if content.endswith(b"\r\n"):
            content = content[:-2]
        name = None
        for token in header_text.split(";"):
            token = token.strip()
            if token.startswith("name="):
                name = token[5:].strip('"')
        if name:
            names.append(name)
            fields[name] = content
    order_ok = ("purpose" in names and "file" in names and names.index("purpose") < names.index("file"))
    return names, fields, order_ok


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_files_api.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    if not os.path.isfile(binary):
        return 2

    state_dir = tempfile.mkdtemp(prefix="jing-files-test-")
    img_dir = tempfile.mkdtemp(prefix="jing-files-imgs-")
    proc: subprocess.Popen | None = None

    lock = threading.Lock()
    st = {
        "next_id": 1,
        "remote_files": {},          # file_id -> {filename, bytes, created_at}
        "post_files_count": 0,
        "deleted_ids": [],
        "quota_reject_once_for": b"",  # 对指定文件内容第一次上传报配额错误
        "model_file_ids_seen": [],    # 每次模型请求收到的 file_id 列表（空列表表示内联或纯文本）
        "reject_file_id_once": "",    # 下一次模型请求若看到该 file_id 则返回 400 文件不存在
    }

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def send_json(self, status: int, obj: dict):
            body = json.dumps(obj, ensure_ascii=False).encode("utf-8")
            self.send_response(status)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(body)

        def do_GET(self):
            if self.path.startswith("/v1/models") or self.path.startswith("/models"):
                self.send_json(200, {"object": "list", "data": [
                    {"id": "deepseek-flash", "input_modalities": ["text", "image"], "context_window": 1048576}
                ]})
                return
            if self.path.startswith("/v1/files"):
                with lock:
                    files = list(st["remote_files"].values())
                self.send_json(200, {"object": "list", "data": files, "has_more": False})
                return
            self.send_json(404, {"error": "not found"})

        def do_DELETE(self):
            if self.path.startswith("/v1/files/"):
                fid = self.path.rsplit("/", 1)[-1]
                with lock:
                    existed = fid in st["remote_files"]
                    st["remote_files"].pop(fid, None)
                    st["deleted_ids"].append(fid)
                self.send_json(200 if existed else 404, {"id": fid, "object": "file", "deleted": existed})
                return
            self.send_json(404, {"error": "not found"})

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)

            if self.path.startswith("/v1/files"):
                with lock:
                    st["post_files_count"] += 1
                names, fields, order_ok = parse_multipart(raw, self.headers.get("Content-Type", ""))
                purpose = fields.get("purpose", b"").decode("utf-8", "replace")
                # 官方硬约束：purpose 在 file 前，且 expires_after 参数齐全
                if not order_ok or purpose != "user_data" or fields.get("expires_after[anchor]") != b"created_at":
                    self.send_json(400, {"error": {"message": "invalid multipart order or purpose"}})
                    return
                exp_sec = int(fields.get("expires_after[seconds]", b"0") or b"0")
                if not (3600 <= exp_sec <= 2592000):
                    self.send_json(400, {"error": {"message": "invalid expires_after[seconds]"}})
                    return
                file_bytes = fields.get("file", b"")
                with lock:
                    if st["quota_reject_once_for"] and st["quota_reject_once_for"] == file_bytes:
                        st["quota_reject_once_for"] = b""  # 只拒绝一次
                        self.send_json(400, {"error": {"message": "storage quota exceeded: too many stored files", "type": "invalid_request_error"}})
                        return
                    fid = f"file-api-{st['next_id']}"
                    st["next_id"] += 1
                    now_s = int(time.time())
                    obj = {
                        "id": fid, "object": "file", "bytes": len(file_bytes),
                        "created_at": now_s, "filename": f"jing-upload-{fid}.png",
                        "purpose": purpose, "expires_at": now_s + exp_sec,
                    }
                    st["remote_files"][fid] = obj
                self.send_json(200, obj)
                return

            if self.path.startswith("/v1/chat/completions") or self.path.endswith("/chat/completions"):
                req = json.loads(raw.decode("utf-8"))
                seen_fids: list[str] = []
                for m in req.get("messages", []):
                    c = m.get("content")
                    if isinstance(c, list):
                        for p in c:
                            if isinstance(p, dict) and p.get("type") == "file" and p.get("file_id"):
                                seen_fids.append(p["file_id"])
                with lock:
                    st["model_file_ids_seen"].append(seen_fids)
                    reject_target = st["reject_file_id_once"]
                    if reject_target and reject_target in seen_fids:
                        st["reject_file_id_once"] = ""  # 只拒绝一次，重试应成功
                        self.send_json(400, {"error": {"message": f"The file_id {reject_target} does not exist on server", "type": "invalid_request_error"}})
                        return

                chunk = {
                    "choices": [{"index": 0, "delta": {"content": "收到文件引用"}, "finish_reason": "stop"}],
                    "usage": {"prompt_tokens": 50, "completion_tokens": 5, "total_tokens": 55},
                }
                out = ("data: " + json.dumps(chunk, ensure_ascii=False) + "\n\ndata: [DONE]\n\n").encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Content-Length", str(len(out)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(out)
                return

            self.send_json(404, {"error": "not found"})

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    try:
        img_paths = []
        for i in range(4):
            p = os.path.join(img_dir, f"pic_{i}.png")
            with open(p, "wb") as f:
                f.write(make_png(48 + i * 8, 48, (200, 50 + i * 40, 30, 255)))
            img_paths.append(p)

        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env["JING_STATE_DIR"] = state_dir
        env["JING_ENDPOINT"] = f"http://127.0.0.1:{port}/v1/chat/completions"
        env["JING_API_KEY"] = FAKE_KEY
        env.pop("DEEPSEEK_API_KEY", None)
        env["JING_MODEL"] = "deepseek-flash"
        env.pop("JING_IMAGE_FILE_MODE", None)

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

        def prompt_turn(idx: int, text: str, image: str) -> tuple[bool, bool]:
            payload = {"id": idx, "type": "prompt", "text": text, "image_path": image}
            proc.stdin.write(json.dumps(payload) + "\n")
            proc.stdin.flush()
            deadline = time.monotonic() + 25.0
            while time.monotonic() < deadline:
                with elock:
                    fin = sum(1 for e in events if e.get("event") in ("turn_finished", "turn_cancelled"))
                    # 注意重试过程中的模型 400 可能也发 model_retry 而不是最终 error；只统计回合结束时仍在的 error
                    errs = [e for e in events if e.get("event") == "error"]
                if fin >= idx:
                    return True, len(errs) == 0
                time.sleep(0.05)
            return False, False

        failures: list[str] = []

        # 1. 首轮上传走 Files API，模型收到 {"type":"file","file_id":...}，purpose 在 file 前（假服务强校验通过即证明）
        ok1, clean1 = prompt_turn(1, "第一张图", img_paths[0])
        with lock:
            posts_after_1 = st["post_files_count"]
            fids_seen_1 = st["model_file_ids_seen"][-1] if st["model_file_ids_seen"] else []
            first_fid = fids_seen_1[0] if fids_seen_1 else ""
        if not (ok1 and clean1 and posts_after_1 == 1 and len(fids_seen_1) == 1 and first_fid.startswith("file-api-")):
            failures.append(f"turn1 Files upload/model ref unexpected: ok={ok1} clean={clean1} posts={posts_after_1} seen={fids_seen_1}")

        # 2. 同一张图再发一轮：缓存命中不重复上传（POST /files 仍 ==1），模型复用同一 file_id
        ok2, clean2 = prompt_turn(2, "再看同一张图", img_paths[0])
        with lock:
            posts_after_2 = st["post_files_count"]
            fids_seen_2 = st["model_file_ids_seen"][-1] if st["model_file_ids_seen"] else []
        if not (ok2 and clean2 and posts_after_2 == 1 and fids_seen_2 == [first_fid, first_fid]):
            failures.append(f"turn2 cache reuse failed: posts={posts_after_2} seen={fids_seen_2}")

        # 3. 伪造模型报“文件不存在”触发本地缓存失效 + 自动重传一次（新 POST /files）+ 重试成功
        with lock:
            st["reject_file_id_once"] = first_fid
        ok3, clean3 = prompt_turn(3, "触发旧 file_id 失效测试", img_paths[0])
        with lock:
            posts_after_3 = st["post_files_count"]
            last_seen_3 = st["model_file_ids_seen"][-1] if st["model_file_ids_seen"] else []
            new_fid = last_seen_3[0] if last_seen_3 else ""
        if not (ok3 and clean3 and posts_after_3 == 2 and new_fid.startswith("file-api-") and new_fid != first_fid):
            failures.append(
                f"stale file_id self-heal failed: ok={ok3} clean={clean3} posts={posts_after_3} new_fid={new_fid} old={first_fid}"
            )

        # 4. 配额恢复：先准备另外两张自有记录图片（pic_1, pic_2），再放一个外部未托管文件，随后触发 pic_3 配额错误
        prompt_turn(4, "准备自有文件B", img_paths[1])
        prompt_turn(5, "准备自有文件C", img_paths[2])
        # 让缓存索引文件落盘后读取其中记录的 file_id 作为白名单依据
        idx_file = os.path.join(state_dir, "deepseek_files_index.json")
        if not os.path.isfile(idx_file):
            failures.append("deepseek_files_index.json not persisted")
            managed_ids = set()
        else:
            mode_bits = stat.S_IMODE(os.stat(idx_file).st_mode)
            if mode_bits != 0o600:
                failures.append(f"files index permission expected 0600 got {oct(mode_bits)}")
            raw_idx = open(idx_file, encoding="utf-8").read()
            if FAKE_KEY in raw_idx:
                failures.append("files index contains plaintext API key")
            idx_data = json.loads(raw_idx)
            managed_ids = {r["file_id"] for r in idx_data.get("records", [])}

        with lock:
            st["remote_files"]["file-api-external-user"] = {
                "id": "file-api-external-user", "object": "file", "bytes": 1234,
                "created_at": 1000, "filename": "user-personal-doc.png", "purpose": "user_data",
            }
            # 读取 pic_3 的原始文件字节（注意景上传的是缩放/原样编码后的 wire bytes；
            # 48x48 小 PNG 未超预算原样直传，因此 wire bytes == 原文件字节！）
            st["quota_reject_once_for"] = open(img_paths[3], "rb").read()
            del_before = list(st["deleted_ids"])
            posts_before_q = st["post_files_count"]

        ok6, clean6 = prompt_turn(6, "触发配额自动清理重试", img_paths[3])
        with lock:
            deleted_now = st["deleted_ids"][len(del_before):]
            posts_after_q = st["post_files_count"]

        if not (ok6 and clean6 and posts_after_q > posts_before_q):
            failures.append(f"quota recovery did not retry upload to success: ok={ok6} clean={clean6} posts={posts_after_q - posts_before_q}")
        if not deleted_now:
            failures.append("quota error did not delete any owned old files to reclaim space")
        for did in deleted_now:
            if did not in managed_ids:
                failures.append(f"quota cleanup deleted a file NOT recorded in local index: {did}")
            if did == "file-api-external-user":
                failures.append("quota cleanup wrongly deleted external unmanaged user file!")
        with lock:
            external_still_exists = "file-api-external-user" in st["remote_files"]
        if not external_still_exists:
            failures.append("external unmanaged file missing from remote store after cleanup")

        try:
            proc.stdin.write(json.dumps({"id": 999, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)

        if failures:
            for f in failures:
                print("FAIL:", f, file=sys.stderr)
            return 1
        print("PASS: Files API multipart order, cache reuse, stale-id reupload self-heal and owned-only quota cleanup verified")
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
        shutil.rmtree(img_dir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
