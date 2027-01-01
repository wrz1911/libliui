#!/usr/bin/env python3
"""Verify Jing's web_search tool against local fake model and search servers."""

from __future__ import annotations

import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


class ModelHandler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        with self.lock:
            type(self).requests.append(request)
            count = len(type(self).requests)
        if count == 1:
            message = {
                "role": "assistant",
                "content": "",
                "tool_calls": [
                    {
                        "id": "call-web-search",
                        "type": "function",
                        "function": {
                            "name": "web_search",
                            "arguments": json.dumps(
                                {"queries": ["景测试查询"]}, ensure_ascii=False
                            ),
                        },
                    }
                ],
            }
        else:
            message = {"role": "assistant", "content": "搜索完成。"}
        body = json.dumps({"choices": [{"message": message}]}).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


class SearchHandler(BaseHTTPRequestHandler):
    requests: list[dict] = []
    authorization: list[str] = []
    lock = threading.Lock()

    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        raw = self.rfile.read(length)
        try:
            request = json.loads(raw.decode("utf-8"))
        except Exception:
            request = {}
        with self.lock:
            type(self).requests.append(request)
            type(self).authorization.append(self.headers.get("Authorization", ""))
        body = json.dumps(
            {
                "results": [
                    {
                        "title": "景搜索测试",
                        "url": "https://example.com/jing-search",
                        "summary": "这是一条可引用的搜索摘要。",
                        "snippet": "搜索片段",
                        "date": "2026-01-01",
                    }
                ]
            },
            ensure_ascii=False,
        ).encode("utf-8")
        self.send_response(200)
        self.send_header("Content-Type", "application/json")
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_web_search.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    model = ThreadingHTTPServer(("127.0.0.1", 0), ModelHandler)
    search = ThreadingHTTPServer(("127.0.0.1", 0), SearchHandler)
    for server in (model, search):
        threading.Thread(target=server.serve_forever, daemon=True).start()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-web-search-")
    environment = os.environ.copy()
    environment.update(
        {
            "JING_ENDPOINT": f"http://127.0.0.1:{model.server_port}/chat/completions",
            "JING_SEARCH_ENDPOINT": f"http://127.0.0.1:{search.server_port}/v1/tools/search",
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    try:
        completed = subprocess.run(
            [sys.argv[1], "--wish", "测试网络搜索", "--quit-after-ms", "5000"],
            env=environment,
            timeout=20,
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
    finally:
        for server in (model, search):
            server.shutdown()
            server.server_close()
    if completed.returncode != 0:
        print(completed.stderr, file=sys.stderr)
        print(f"Jing exited with {completed.returncode}", file=sys.stderr)
        state.cleanup()
        return 1
    with ModelHandler.lock:
        model_requests = list(ModelHandler.requests)
    with SearchHandler.lock:
        search_requests = list(SearchHandler.requests)
        authorization = list(SearchHandler.authorization)
    if (
        not model_requests
        or not any(
            tool.get("function", {}).get("name") == "web_search"
            for tool in model_requests[0].get("tools", [])
        )
    ):
        print("model request does not offer web_search", file=sys.stderr)
        state.cleanup()
        return 1
    if (
        not search_requests
        or search_requests[0].get("query") != "景测试查询"
        or search_requests[0].get("count") != 10
        or authorization[0] != "Bearer test-key"
    ):
        print(
            f"unexpected search request: {search_requests!r} auth={authorization!r}",
            file=sys.stderr,
        )
        state.cleanup()
        return 1
    try:
        database = sqlite3.connect(os.path.join(state.name, "jing.sqlite3"))
        process = database.execute(
            "SELECT title, text FROM events WHERE kind = 'process' "
            "ORDER BY seq ASC LIMIT 1"
        ).fetchone()
        answer = database.execute(
            "SELECT text FROM events WHERE kind = 'assistant' "
            "ORDER BY seq DESC LIMIT 1"
        ).fetchone()
        database.close()
    finally:
        state.cleanup()
    if (
        process is None
        or "搜索网络" not in process[0]
        or "景搜索测试" not in process[1]
    ):
        print(f"unexpected process entry: {process!r}", file=sys.stderr)
        return 1
    if answer is None or answer[0] != "搜索完成。":
        print(f"unexpected final answer: {answer!r}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
