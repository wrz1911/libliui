#!/usr/bin/env python3
"""End-to-end RPC test for DS-B2 (web_fetch tool + web_search summary/parameters).

All servers are local loopback fakes: model API, Search API and Fetch API run on
one local ThreadingHTTPServer in temporary JING_STATE_DIR. No external calls.
Run: python3 tests/jing/test_jing_web_tools.py ./build-jing-release/libliui_jing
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

LONG_SUMMARY = "概" * 600  # 1800 UTF-8 bytes: old code cut at 800 bytes (~266 chars)
PAGE_MARKDOWN = "# 测试文章\n\n这是干净的 Markdown 正文，没有 HTML 标签噪音。"


def sse_tool_call(call_id: str, name: str, arguments: dict) -> str:
    payload = {
        "choices": [
            {
                "index": 0,
                "delta": {
                    "tool_calls": [
                        {
                            "index": 0,
                            "id": call_id,
                            "type": "function",
                            "function": {"name": name, "arguments": json.dumps(arguments, ensure_ascii=False)},
                        }
                    ]
                },
            }
        ]
    }
    done = {"choices": [{"index": 0, "delta": {}, "finish_reason": "tool_calls"}]}
    return f"data: {json.dumps(payload, ensure_ascii=False)}\n\ndata: {json.dumps(done)}\n\ndata: [DONE]\n\n"


def sse_text(text: str) -> str:
    a = {"choices": [{"index": 0, "delta": {"content": text}}]}
    b = {"choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}]}
    return f"data: {json.dumps(a, ensure_ascii=False)}\n\ndata: {json.dumps(b)}\n\ndata: [DONE]\n\n"


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_web_tools.py <libliui_jing binary>", file=sys.stderr)
        return 2
    binary = os.path.abspath(sys.argv[1])
    state_dir = tempfile.mkdtemp(prefix="jing-web-tools-test-")

    model_requests: list[dict] = []
    fetch_requests: list[dict] = []
    search_requests: list[dict] = []

    class Handler(BaseHTTPRequestHandler):
        def log_message(self, *args):
            pass

        def do_POST(self):
            length = int(self.headers.get("Content-Length", "0"))
            raw = self.rfile.read(length)
            try:
                body = json.loads(raw.decode("utf-8"))
            except Exception:
                body = {}

            self.send_response(200)
            self.send_header("Content-Type", "text/event-stream" if self.path == "/chat/completions" else "application/json")
            self.end_headers()

            if self.path == "/chat/completions":
                model_requests.append(body)
                n = len(model_requests)
                if n == 1:
                    out = sse_tool_call("c-fetch", "web_fetch", {"url": "http://example.local/article"})
                elif n == 2:
                    out = sse_tool_call("c-search", "web_search", {
                        "queries": ["site:example.com 七政四余"],
                        "count": 5,
                        "ori_question": "七政四余是什么",
                    })
                else:
                    out = sse_text("本地检索闭环测试完成")
            elif self.path == "/v1/tools/fetch":
                fetch_requests.append(body)
                out = json.dumps({"title": "测试文章", "content": PAGE_MARKDOWN}, ensure_ascii=False)
            elif self.path == "/v1/tools/search":
                search_requests.append(body)
                out = json.dumps({
                    "type": "text",
                    "results": [
                        {
                            "title": "七政四余介绍",
                            "url": "https://example.com/qizheng",
                            "snippet": "短摘要",
                            "summary": LONG_SUMMARY,
                            "date": "2026-12-01T00:00:00+08:00",
                        }
                    ],
                }, ensure_ascii=False)
            else:
                out = "{}"
            self.wfile.write(out.encode("utf-8"))
            self.wfile.flush()

    srv = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    port = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    proc = None
    try:
        env = dict(os.environ)
        env.pop("WAYLAND_DISPLAY", None)
        env.update({
            "JING_STATE_DIR": state_dir,
            "JING_ENDPOINT": f"http://127.0.0.1:{port}/chat/completions",
            "JING_SEARCH_ENDPOINT": f"http://127.0.0.1:{port}/v1/tools/search",
            "JING_FETCH_ENDPOINT": f"http://127.0.0.1:{port}/v1/tools/fetch",
            "JING_API_KEY": "local-web-test-key",
            "JING_MODEL": "deepseek-flash",
        })
        proc = subprocess.Popen(
            [binary, "--mode", "rpc"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
            env=env, text=True, bufsize=1,
        )
        lines: list[str] = []
        lock = threading.Lock()

        def reader():
            assert proc is not None and proc.stdout is not None
            for line in proc.stdout:
                with lock:
                    lines.append(line)

        threading.Thread(target=reader, daemon=True).start()
        assert proc.stdin is not None
        proc.stdin.write(json.dumps({"id": 1, "type": "prompt", "text": "请抓取并检索七政四余"}) + "\n")
        proc.stdin.flush()

        deadline = time.monotonic() + 15.0
        while time.monotonic() < deadline:
            with lock:
                joined = "".join(lines)
            if "本地检索闭环测试完成" in joined or "turn_finished" in joined:
                break
            if proc.poll() is not None:
                break
            time.sleep(0.1)
        try:
            proc.stdin.write(json.dumps({"id": 9, "type": "shutdown"}) + "\n")
            proc.stdin.flush()
            proc.wait(timeout=5)
        except Exception:
            proc.kill()
            proc.wait(timeout=5)

        failures = []
        if len(model_requests) < 3:
            failures.append(f"expected >=3 model steps, got {len(model_requests)}")
        if model_requests:
            tool_names = {t.get("function", {}).get("name") for t in model_requests[0].get("tools", [])}
            if "web_fetch" not in tool_names or "web_search" not in tool_names:
                failures.append(f"offered tools missing web_fetch/web_search: web_fetch={'web_fetch' in tool_names}")
        if len(fetch_requests) != 1 or fetch_requests[0].get("url") != "http://example.local/article":
            failures.append("Fetch API was not called with expected url")
        if len(model_requests) >= 2:
            t1_tools = [m.get("content", "") for m in model_requests[1]["messages"] if m.get("role") == "tool"]
            if not any(PAGE_MARKDOWN in c for c in t1_tools):
                failures.append("second model step did not receive clean Markdown from web_fetch")
        if len(search_requests) != 1:
            failures.append(f"Search API call count expected 1, got {len(search_requests)}")
        else:
            req = search_requests[0]
            if req.get("count") != 5 or req.get("ori_question") != "七政四余是什么":
                failures.append("Search API did not receive count=5 and ori_question")
        if len(model_requests) >= 3:
            t2_tools = [m.get("content", "") for m in model_requests[2]["messages"] if m.get("role") == "tool"]
            joined_tools = "\n".join(t2_tools)
            if joined_tools.count("概") != 600:
                failures.append(f"long Chinese summary was truncated: got {joined_tools.count('概')}/600 chars")
            if "example.com/qizheng" not in joined_tools:
                failures.append("web_search result URL missing from tool output")

        if failures:
            print("FAIL:", file=sys.stderr)
            for f in failures:
                print(" -", f, file=sys.stderr)
            if proc.stderr:
                print("stderr tail:", proc.stderr.read()[-1500:], file=sys.stderr)
            return 1
        print("PASS: web_fetch & web_search schema, parameters, clean Markdown and 600-char summary verified")
        return 0
    finally:
        if proc is not None and proc.poll() is None:
            proc.kill()
        srv.shutdown()
        srv.server_close()
        shutil.rmtree(state_dir, ignore_errors=True)


if __name__ == "__main__":
    raise SystemExit(main())
