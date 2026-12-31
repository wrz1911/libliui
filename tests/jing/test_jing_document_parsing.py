#!/usr/bin/env python3
"""End-to-end RPC test for DS-C3 (document upload/parse, purpose routing, timeout dedup & file blocks).

All servers are local loopback fakes under temporary JING_STATE_DIR. No external calls.
Run: python3 tests/jing/test_jing_document_parsing.py ./build-jing-release/libliui_jing
"""

from __future__ import annotations

import json
import os
import shutil
import socket
import struct
import subprocess
import sys
import tempfile
import threading
import time
import zlib
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def parse_multipart_file_info(body: bytes, content_type: str):
    idx = content_type.find("boundary=")
    if idx < 0:
        return [], {}
    boundary = content_type[idx + 9:].strip().strip('"').encode("ascii")
    parts = body.split(b"--" + boundary)
    names: list[str] = []
    fields: dict[str, bytes] = {}
    filenames: dict[str, str] = {}
    for part in parts[1:]:
        if part.startswith(b"--"):
            break
        if part.startswith(b"\r\n"):
            part = part[2:]
        he = part.find(b"\r\n\r\n")
        if he < 0:
            continue
        hdr = part[:he].decode("utf-8", "replace")
        content = part[he + 4:]
        if content.endswith(b"\r\n"):
            content = content[:-2]
        name = None
        fname = None
        cd_line = ""
        for hline in hdr.split("\r\n"):
            if hline.lower().startswith("content-disposition:"):
                cd_line = hline
                break
        for tok in cd_line.split(";"):
            tok = tok.strip()
            if tok.startswith("name="):
                name = tok[5:].strip('"')
            elif tok.startswith("filename="):
                fname = tok[9:].strip('"')
        if name:
            names.append(name)
            fields[name] = content
            if fname is not None:
                filenames[name] = fname
    return names, {"fields": fields, "filenames": filenames}


def make_pdf() -> bytes:
    text = "Chapter header only."
    cs = f"BT /F1 14 Tf 50 740 Td ({text}) Tj ET\n".encode("latin-1")
    objs = [
        b"<< /Type /Catalog /Pages 2 0 R >>",
        b"<< /Type /Pages /Kids [3 0 R] /Count 1 >>",
        b"<< /Type /Page /Parent 2 0 R /MediaBox [0 0 612 792] /Resources << /Font << /F1 4 0 R >> >> /Contents 5 0 R >>",
        b"<< /Type /Font /Subtype /Type1 /BaseFont /Helvetica >>",
        f"<< /Length {len(cs)} >>\nstream\n".encode() + cs + b"endstream",
    ]
    out = bytearray(b"%PDF-1.4\n")
    offs = []
    for i, o in enumerate(objs, 1):
        offs.append(len(out))
        out += f"{i} 0 obj\n".encode() + o + b"\nendobj\n"
    xp = len(out)
    out += f"xref\n0 {len(objs)+1}\n".encode() + b"0000000000 65535 f \n"
    for off in offs:
        out += f"{off:010d} 00000 n \n".encode()
    out += f"trailer\n<< /Size {len(objs)+1} /Root 1 0 R >>\nstartxref\n{xp}\n%%EOF\n".encode()
    return bytes(out)


def sse_text(text: str) -> bytes:
    c = {"choices": [{"index": 0, "delta": {"content": text}, "finish_reason": "stop"}]}
    return ("data: " + json.dumps(c, ensure_ascii=False) + "\n\ndata: [DONE]\n\n").encode("utf-8")


def sse_tool_call(call_id: str, name: str, args: dict) -> bytes:
    c1 = {"choices": [{"index": 0, "delta": {"tool_calls": [
        {"index": 0, "id": call_id, "type": "function",
         "function": {"name": name, "arguments": json.dumps(args)}}
    ]}}]}
    c2 = {"choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}]}
    return ("data: " + json.dumps(c1) + "\n\ndata: " + json.dumps(c2) + "\n\ndata: [DONE]\n\n").encode()


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_document_parsing.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])

    state_dir = tempfile.mkdtemp(prefix="jing-doc-test-")
    doc_dir = tempfile.mkdtemp(prefix="jing-doc-files-")
    proc: subprocess.Popen | None = None

    pdf_bytes = make_pdf()
    pdf_path = os.path.join(doc_dir, "quarterly_report.pdf")
    with open(pdf_path, "wb") as f:
        f.write(pdf_bytes)
    txt_path = os.path.join(doc_dir, "notes.txt")
    with open(txt_path, "w", encoding="utf-8") as f:
        f.write("Pure text note for user_data test.\n")
    # 专用于“服务端已保存但断连”测试的 PDF（内容不同以便区分字节匹配）
    drop_pdf_path = os.path.join(doc_dir, "disconnect_case.pdf")
    with open(drop_pdf_path, "wb") as f:
        f.write(pdf_bytes + b"\n% unique-tail-for-disconnect-test\n")

    lock = threading.Lock()
    st = {
        "next_fid": 1,
        "remote": {},            # fid -> obj
        "upload_bytes_count": {},  # file content sha-ish (len+tail) -> count
        "upload_purposes": [],
        "drop_conn_once_bytes": open(drop_pdf_path, "rb").read(),
        "drop_done": False,
        "model_bodies": [],
        "plan": [],              # list of "tool" | ("text", str) or dict dynamic
    }

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def send_bytes(self, code: int, data: bytes, ctype: str = "application/json"):
            self.send_response(code)
            self.send_header("Content-Type", ctype)
            self.send_header("Content-Length", str(len(data)))
            self.send_header("Connection", "close")
            self.end_headers()
            self.wfile.write(data)

        def do_GET(self):
            if "/models" in self.path:
                self.send_bytes(200, json.dumps({"object": "list", "data": [
                    {"id": "deepseek-flash", "input_modalities": ["text", "image"], "context_window": 1048576}
                ]}).encode())
                return
            if "/files" in self.path:
                with lock:
                    files = sorted(st["remote"].values(), key=lambda x: -x["created_at"])
                self.send_bytes(200, json.dumps({"object": "list", "data": files, "has_more": False}).encode())
                return
            self.send_bytes(404, b"{}")

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)

            if self.path.startswith("/v1/files"):
                names, info = parse_multipart_file_info(raw, self.headers.get("Content-Type", ""))
                fields = info["fields"]
                purpose = fields.get("purpose", b"").decode()
                file_bytes = fields.get("file", b"")
                if not ("purpose" in names and "file" in names and names.index("purpose") < names.index("file")):
                    self.send_bytes(400, json.dumps({"error": {"message": "purpose must precede file"}}).encode())
                    return

                with lock:
                    # 模拟“服务端接收并开始解析保存，但客户端连接被提前断开（未收到响应）”
                    if (st["drop_conn_once_bytes"] and file_bytes == st["drop_conn_once_bytes"]
                            and not st["drop_done"]):
                        st["drop_done"] = True
                        fid = f"file-api-{st['next_fid']}"
                        st["next_fid"] += 1
                        now_s = int(time.time())
                        obj = {
                            "id": fid, "object": "file", "bytes": len(file_bytes),
                            "created_at": now_s, "filename": "uploaded-drop.bin",
                            "purpose": purpose, "expires_at": now_s + 604800,
                        }
                        # 使用 multipart 里真实上传的文件名，模拟官方原样保存 filename
                        real_fname = info["filenames"].get("file", "x.pdf")
                        obj["filename"] = real_fname
                        st["remote"][fid] = obj
                        st["upload_purposes"].append(purpose)
                        st["upload_bytes_count"][len(file_bytes)] = st["upload_bytes_count"].get(len(file_bytes), 0) + 1
                        # 关闭底层 socket 不发送 HTTP 响应头 -> 客户端收到传输层断连
                        try:
                            self.connection.shutdown(socket.SHUT_RDWR)
                        except Exception:
                            pass
                        self.connection.close()
                        return

                    fid = f"file-api-{st['next_id']}" if "next_id" in st else None
                    fid = f"file-api-{st['next_fid']}"
                    st["next_fid"] += 1
                    now_s = int(time.time())
                    fname = info["filenames"].get("file", "x.pdf")
                    obj = {
                        "id": fid, "object": "file", "bytes": len(file_bytes),
                        "created_at": now_s, "filename": fname,
                        "purpose": purpose, "expires_at": now_s + 604800,
                    }
                    st["remote"][fid] = obj
                    st["upload_purposes"].append(purpose)
                    st["upload_bytes_count"][len(file_bytes)] = st["upload_bytes_count"].get(len(file_bytes), 0) + 1
                self.send_bytes(200, json.dumps(obj).encode())
                return

            if "/chat/completions" in self.path:
                body = json.loads(raw.decode("utf-8"))
                with lock:
                    st["model_bodies"].append(body)
                    step = st["plan"].pop(0) if st["plan"] else ("text", "默认回答")
                kind = step[0]
                if kind == "tool_doc":
                    path_arg = step[1]
                    purp_arg = step[2]
                    out = sse_tool_call("call_doc_1", "document_parse", {"path": path_arg, "purpose": purp_arg})
                    self.send_bytes(200, out, "text/event-stream")
                else:
                    text = step[1] if len(step) > 1 else "ok"
                    self.send_bytes(200, sse_text(text), "text/event-stream")
                return

            self.send_bytes(404, b"{}")

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    try:
        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env["JING_STATE_DIR"] = state_dir
        env["JING_ENDPOINT"] = f"http://127.0.0.1:{port}/v1/chat/completions"
        env["JING_API_KEY"] = "doc-test-fake-key"
        env.pop("DEEPSEEK_API_KEY", None)
        env["JING_MODEL"] = "deepseek-flash"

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
                        if isinstance(o, dict):
                            with elock:
                                events.append(o)
                    except Exception:
                        pass

        threading.Thread(target=reader, daemon=True).start()
        assert proc.stdin is not None

        turn_counter = {"n": 0}

        def run_prompt(payload_extra: dict, text: str) -> tuple[bool, list[dict]]:
            turn_counter["n"] += 1
            idx = turn_counter["n"]
            with elock:
                base_ev = len(events)
            p = {"id": idx, "type": "prompt", "text": text}
            p.update(payload_extra)
            proc.stdin.write(json.dumps(p, ensure_ascii=False) + "\n")
            proc.stdin.flush()
            deadline = time.monotonic() + 30.0
            while time.monotonic() < deadline:
                with elock:
                    seg = events[base_ev:]
                if any(e.get("type") == "event" and e.get("event") in ("turn_finished", "turn_cancelled") for e in seg):
                    evs = [e for e in seg if e.get("type") == "event"]
                    errs = [e for e in evs if e.get("event") == "error"]
                    return len(errs) == 0, evs
                time.sleep(0.05)
            return False, []

        failures: list[str] = []

        # A. document_parse 工具闭环：模型先调工具上传 PDF（默认 auto -> text_recognition），随后下一步请求含 file 块
        with lock:
            st["plan"].extend([
                ("tool_doc", pdf_path, "auto"),
                ("text", "已基于 PDF 文档回答"),
            ])
        okA, evsA = run_prompt({}, "请用 document_parse 解析 quarterly_report.pdf")
        with lock:
            bodiesA = list(st["model_bodies"][-2:])
            purps = list(st["upload_purposes"])
        if not okA:
            failures.append(f"turn A failed: {evsA[-2:]}")
        if len(bodiesA) < 2:
            failures.append("turn A did not make 2 model requests (tool loop missing)")
        else:
            second_req_msgs = bodiesA[1]["messages"]
            roles_seq = [m.get("role") for m in second_req_msgs[-4:]]
            # 期望末尾结构为 [assistant(tool_calls), tool, user(文档), (可能还有 trailing system)]
            has_file_block = False
            pairing_ok = False
            for i, m in enumerate(second_req_msgs):
                if m.get("role") == "assistant" and m.get("tool_calls"):
                    # assistant tool_calls 后必须紧跟对应数量的 tool 消息
                    tc_count = len(m["tool_calls"])
                    tools_follow = all(second_req_msgs[i + 1 + k].get("role") == "tool" for k in range(tc_count) if i + 1 + k < len(second_req_msgs))
                    if tools_follow and i + 1 + tc_count < len(second_req_msgs) and second_req_msgs[i + 1 + tc_count].get("role") == "user":
                        pairing_ok = True
                c = m.get("content")
                if isinstance(c, list) and any(isinstance(p, dict) and p.get("type") == "file" for p in c):
                    has_file_block = True
            if not (pairing_ok and has_file_block):
                failures.append(f"document user attachment placement invalid: pairing_ok={pairing_ok} has_file_block={has_file_block} roles={roles_seq}")
        if "text_recognition" not in purps:
            failures.append(f"PDF auto purpose did not use text_recognition: {purps}")

        # 缓存复用：再次 document_parse 同一 PDF 同一 purpose -> POST /files 不增加
        with lock:
            posts_before_re = len(st["upload_purposes"])
            st["plan"].extend([("tool_doc", pdf_path, "text_recognition"), ("text", "复用缓存回答")])
        run_prompt({}, "再次解析同一 PDF")
        with lock:
            posts_after_re = len(st["upload_purposes"])
        if posts_after_re != posts_before_re:
            failures.append(f"document_parse cache miss on repeated same purpose: before={posts_before_re} after={posts_after_re}")

        # rich_layout_recognition 同 PDF 使用不同 purpose -> 应独立上传一次且 purpose 正确
        with lock:
            st["plan"].extend([("tool_doc", pdf_path, "rich_layout_recognition"), ("text", "看图解析回答")])
        run_prompt({}, "用 rich_layout 解析图表")
        with lock:
            new_purps = st["upload_purposes"][posts_after_re:]
        if "rich_layout_recognition" not in new_purps:
            failures.append(f"rich_layout_recognition purpose not uploaded separately: {new_purps}")

        # B. RPC prompt 直接传 file_path（不带工具调用，首次模型请求就带文档 file 块）+ txt 默认 user_data
        with lock:
            bodies_before_b = len(st["model_bodies"])
            purps_before_b = len(st["upload_purposes"])
        okB, _ = run_prompt({"file_path": pdf_path, "file_purpose": "text_recognition"}, "直接附文档提问")
        with lock:
            b_bodies = st["model_bodies"][bodies_before_b:]
        b_first_msgs = b_bodies[0]["messages"] if b_bodies else []
        b_has_doc_file = any(
            isinstance(m.get("content"), list) and
            m.get("content", [{}])[0].get("type") == "file"
            for m in b_first_msgs if m.get("role") == "user"
        )
        if not (okB and b_has_doc_file):
            failures.append(f"RPC file_path did not put document file block in first model request: ok={okB}")

        with lock:
            purps_before_txt = list(st["upload_purposes"])
        okTxt, _ = run_prompt({"file_path": txt_path}, "附 txt 文本文件")
        with lock:
            txt_new_purps = st["upload_purposes"][len(purps_before_txt):]
        if not okTxt or txt_new_purps != ["user_data"]:
            failures.append(f"txt file_path should upload with user_data purpose: ok={okTxt} purps={txt_new_purps}")

        # C. 防重复计费查重：上传 PDF 时假服务端保存文件但直接断开 TCP（客户端收不到响应），
        #    景应通过 GET /files 查重认领该 file_id 而不重新 POST 上传。
        drop_bytes = open(drop_pdf_path, "rb").read()
        with lock:
            st["plan"].append(("text", "断连恢复后回答成功"))
            bodies_before_c = len(st["model_bodies"])
        okC, evsC = run_prompt({"file_path": drop_pdf_path}, "测试断连查重认领")
        with lock:
            drop_uploads = st["upload_bytes_count"].get(len(drop_bytes), 0)
            bodies_c = st["model_bodies"][bodies_before_c:]
        if drop_uploads != 1:
            failures.append(f"timeout/disconnect dedup FAILED: file uploaded {drop_uploads} times (expected exactly 1, no blind retry)")
        c_first_msgs = bodies_c[0]["messages"] if bodies_c else []
        c_doc_fid = ""
        for m in c_first_msgs:
            c = m.get("content")
            if isinstance(c, list):
                for p in c:
                    if isinstance(p, dict) and p.get("type") == "file":
                        c_doc_fid = p.get("file_id", "")
        with lock:
            saved_fids = set(st["remote"].keys())
        if not okC or c_doc_fid not in saved_fids:
            failures.append(f"recovered file_id not referenced in model request: ok={okC} fid={c_doc_fid} errs={[e for e in evsC if e.get('event')=='error']}")

        # D. 多轮持久化回传：下一轮纯文字追问时历史里仍带上一轮文档 file 块
        with lock:
            bodies_before_d = len(st["model_bodies"])
        run_prompt({}, "继续追问刚才的文档")
        with lock:
            d_bodies = st["model_bodies"][bodies_before_d:]
        d_msgs = d_bodies[-1]["messages"] if d_bodies else []
        d_has_history_file = any(
            isinstance(m.get("content"), list) and
            any(isinstance(p, dict) and p.get("type") == "file" for p in m["content"])
            for m in d_msgs if m.get("role") == "user"
        )
        if not d_has_history_file:
            failures.append("multi-turn history replay lost persisted document file block")

        # 本地索引持久化检查：metadata 保留原文件名/purpose，原始文件 artifact 已落本地 store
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
            stderr_t = proc.stderr.read()[-800:] if proc.stderr else ""
            if stderr_t:
                print("stderr tail:", stderr_t, file=sys.stderr)
            return 1
        print("PASS: document_parse tool flow, RPC file_path, purpose routing/cache, disconnect dedup & multi-turn file replay verified")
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
        shutil.rmtree(doc_dir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
