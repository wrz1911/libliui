#!/usr/bin/env python3
"""End-to-end RPC test for DS-C4 (independent DeepSeek server-tool web chat mode).

Uses a local loopback fake SSE server and temporary JING_STATE_DIR. No external calls.
Run: python3 tests/jing/test_jing_web_chat.py ./build-jing-release/libliui_jing
"""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_web_chat.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])

    state_dir = tempfile.mkdtemp(prefix="jing-webchat-test-")
    proc: subprocess.Popen | None = None
    bodies: list[dict] = []
    lock = threading.Lock()

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_GET(self):
            body = b'{"object":"list","data":[{"id":"deepseek-flash","input_modalities":["text","image"]}]}'
            self.send_response(200)
            self.send_header("Content-Type", "application/json")
            self.send_header("Content-Length", str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            body = json.loads(self.rfile.read(length).decode("utf-8"))
            with lock:
                bodies.append(body)

            # 若模型为 v4-pro（不应走到这里因为本地守卫拦截）或普通模式返回普通 SSE
            tools = body.get("tools", [])
            is_web_tools = (
                len(tools) == 2
                and all(isinstance(t, dict) and str(t.get("type", "")).startswith("deepseek_") for t in tools)
            )
            if not is_web_tools:
                chunk = {"choices": [{"index": 0, "delta": {"content": "普通模式回答"}, "finish_reason": "stop"}]}
                out = ("data: " + json.dumps(chunk, ensure_ascii=False) + "\n\ndata: [DONE]\n\n").encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "text/event-stream")
                self.send_header("Content-Length", str(len(out)))
                self.send_header("Connection", "close")
                self.end_headers()
                self.wfile.write(out)
                return

            # 构造官方格式的服务端联网流式帧
            frames = []
            frames.append({"choices": [{"index": 0, "delta": {"reasoning_content": "需要查询资料"}, "finish_reason": None}]})
            frames.append({
                "choices": [{"index": 0, "delta": {}, "finish_reason": None}],
            })
            frames[-1]["choices"][0]["server_tool_event"] = {
                "type": "call_started", "step": 0,
                "call": {"index": 0, "id": "srvtoolu_t1", "type": "deepseek_web_search", "kind": "search",
                         "action": {"type": "search", "queries": ["雷克雅未克 冰岛 首都"]}, "status": "running"},
            }
            frames.append({
                "choices": [{"index": 0, "delta": {}, "finish_reason": None}],
            })
            frames[-1]["choices"][0]["server_tool_event"] = {
                "type": "call_completed", "step": 0,
                "call": {"index": 0, "id": "srvtoolu_t1", "type": "deepseek_web_search", "kind": "search",
                         "status": "completed"},
            }
            frames.append({"choices": [{"index": 0, "delta": {"content": "冰岛的首都是雷克雅未克。"}, "finish_reason": None}]})
            last = {
                "choices": [
                    {
                        "index": 0,
                        "delta": {
                            "content": "",
                            "server_tool_calls": [
                                {
                                    "index": 0,
                                    "calls": [
                                        {
                                            "index": 0, "id": "srvtoolu_t1",
                                            "type": "deepseek_web_search", "kind": "search",
                                            "action": {"type": "search", "queries": ["雷克雅未克 冰岛 首都"]},
                                            "status": "completed",
                                            "signature": "encrypted-signature-web-xyz",
                                        }
                                    ],
                                }
                            ],
                            "annotations": [
                                {"type": "url_citation", "url_citation": {
                                    "url": "https://iceland.example/capital", "title": "雷克雅未克介绍",
                                    "start_index": 0, "end_index": 10,
                                }}
                            ],
                        },
                        "finish_reason": "stop",
                    }
                ],
                "usage": {"prompt_tokens": 200, "completion_tokens": 20, "total_tokens": 220},
            }
            frames.append(last)
            out = "".join("data: " + json.dumps(f, ensure_ascii=False) + "\n\n" for f in frames).encode("utf-8") + b"data: [DONE]\n\n"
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
        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env["JING_STATE_DIR"] = state_dir
        env["JING_ENDPOINT"] = f"http://127.0.0.1:{port}/v1/chat/completions"
        env["JING_API_KEY"] = "fake-webchat-key"
        env.pop("DEEPSEEK_API_KEY", None)
        env["JING_MODEL"] = "deepseek-flash"
        env.pop("JING_WEB_CHAT_MODE", None)

        proc = subprocess.Popen(
            [binary, "--mode", "rpc"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env=env, text=True, bufsize=1,
        )
        items: list[dict] = []
        ilock = threading.Lock()

        def reader():
            assert proc.stdout is not None
            for line in proc.stdout:
                line = line.strip()
                if line.startswith("{"):
                    try:
                        o = json.loads(line)
                        if isinstance(o, dict):
                            with ilock:
                                items.append(o)
                    except Exception:
                        pass

        threading.Thread(target=reader, daemon=True).start()
        assert proc.stdin is not None

        req_id = {"n": 100}

        def send_and_wait(payload: dict, wait_turn: bool = True) -> list[dict]:
            req_id["n"] += 1
            rid = req_id["n"]
            payload = dict(payload)
            payload["id"] = rid
            with ilock:
                base_n = len(items)
            proc.stdin.write(json.dumps(payload, ensure_ascii=False) + "\n")
            proc.stdin.flush()
            deadline = time.monotonic() + 20.0
            while time.monotonic() < deadline:
                with ilock:
                    seg = items[base_n:]
                done = (any(m.get("type") == "event" and m.get("event") in ("turn_finished", "turn_cancelled") for m in seg)
                        if wait_turn else any(m.get("type") == "response" and m.get("id") == rid for m in seg))
                if done:
                    time.sleep(0.15)
                    with ilock:
                        return [m for m in items[base_n:] if m.get("type") == "event"]
                time.sleep(0.05)
            return []

        failures: list[str] = []

        # 1. 开启联网模式
        send_and_wait({"type": "settings.set", "web_chat_mode": True}, wait_turn=False)

        # 2. 联网第 1 轮
        evs1 = send_and_wait({"type": "prompt", "text": "冰岛首都是哪里？"})
        with ilock:
            st_items = list(items)
        has_st_progress = any(e.get("event") == "server_tool" and "正在联网搜索" in e.get("text", "") for e in evs1)
        amsgs1 = [e.get("text", "") for e in evs1 if e.get("event") == "assistant_message"]
        has_citation_link = any("参考来源" in t and "https://iceland.example/capital" in t for t in amsgs1)
        errs1 = [e.get("text", "") for e in evs1 if e.get("event") == "error"]
        if not (has_st_progress and has_citation_link and not errs1):
            failures.append(f"web chat turn1 events missing progress or citations: st_progress={has_st_progress} citations={has_citation_link} errs={errs1}")

        # 3. 联网第 2 轮（验证历史 server_tool_calls 含 signature 回传）
        evs2 = send_and_wait({"type": "prompt", "text": "坐标大概是多少？"})
        with lock:
            wbodies = list(bodies)
        if len(wbodies) < 2:
            failures.append("expected 2 web chat model requests")
        else:
            b2 = wbodies[1]
            tarr = b2.get("tools", [])
            only_two_st = (len(tarr) == 2 and tarr[0].get("type") == "deepseek_web_search" and tarr[1].get("type") == "deepseek_read_url")
            no_local_or_title = not any("function" in t for t in tarr) and "title" not in b2 and "tool_choice" not in b2 and "web_search_options" not in b2
            replayed_stc = any(m.get("role") == "assistant" and "encrypted-signature-web-xyz" in json.dumps(m.get("server_tool_calls", [])) for m in b2.get("messages", []))
            if not (only_two_st and no_local_or_title and replayed_stc):
                failures.append(f"web chat request2 tools/replay wrong: only2={only_two_st} no_local={no_local_or_title} replay={replayed_stc}")

        # 4. 切到 v4-pro 时联网模式本地守卫拦截，不发网络请求
        send_and_wait({"type": "settings.set", "model": "deepseek-v4-pro", "reasoning_effort": "low"}, wait_turn=False)
        with lock:
            n_before_pro = len(bodies)
        evs_pro = send_and_wait({"type": "prompt", "text": "在 v4-pro 下测联网守卫"})
        with lock:
            n_after_pro = len(bodies)
        pro_errs = [e.get("text", "") for e in evs_pro if e.get("event") == "error"]
        if not (n_after_pro == n_before_pro and any("deepseek-flash" in t for t in pro_errs)):
            failures.append(f"v4-pro web chat guard did not block locally with clear message: new_reqs={n_after_pro-n_before_pro} errs={pro_errs}")

        # 5. 切回 deepseek-flash 并关闭联网模式，恢复普通本地工具循环
        send_and_wait({"type": "settings.set", "model": "deepseek-flash", "web_chat_mode": False}, wait_turn=False)
        with lock:
            n_before_norm = len(bodies)
        evs_norm = send_and_wait({"type": "prompt", "text": "回到普通模式"})
        with lock:
            norm_bodies = bodies[n_before_norm:]
        if not evs_norm or not norm_bodies:
            failures.append("normal mode turn after disabling web chat did not complete")
        elif not any(isinstance(t, dict) and "function" in t for t in norm_bodies[-1].get("tools", [])):
            failures.append("normal mode after disabling web chat did not include local function tools")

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
        print("PASS: web chat mode progress, citations, server_tool_calls replay, v4-pro guard and mode toggle verified")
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


if __name__ == "__main__":
    raise SystemExit(main())
