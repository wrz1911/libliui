#!/usr/bin/env python3
"""Verify conversation presentation for Jing:

- thinking process entries collapse to one summary line and expand/collapse
  on click (tool calls and results stay grouped in the expanded trace);
- long entries stored as artifact previews show the preview and an
  "展开全文" footer that expands to the full text on click.
"""

from __future__ import annotations

import importlib.util
import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path

DIFF_COMMAND = (
    "printf 'diff --git a/demo.txt b/demo.txt\\n--- a/demo.txt\\n"
    "+++ b/demo.txt\\n@@ -1,3 +1,3 @@\\n context\\n-old line\\n"
    "+new line\\n context 2\\n'"
)
LONG_LINES = 300


def load_agency_helpers():
    import os as _os, sys as _sys
    _sys.path.insert(0, _os.path.dirname(_os.path.dirname(_os.path.abspath(__file__))))
    import testkit
    return testkit


class Handler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        _ = self.rfile.read(length)
        count = getattr(self.server, "count", 0)
        self.server.count = count + 1
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        if count == 0:
            emit({"choices": [{"delta": {"reasoning_content": "先查看差异。"}}]})
            emit(
                {
                    "choices": [
                        {
                            "delta": {
                                "tool_calls": [
                                    {
                                        "index": 0,
                                        "id": "call-jing-render-1",
                                        "type": "function",
                                        "function": {
                                            "name": "shell",
                                            "arguments": json.dumps(
                                                {"command": DIFF_COMMAND}
                                            ),
                                        },
                                    }
                                ]
                            }
                        }
                    ]
                }
            )
            emit({"choices": [{"delta": {}, "finish_reason": "tool_calls"}]})
        else:
            emit(
                {
                    "choices": [
                        {
                            "delta": {
                                "reasoning_content": "差异已看过，给出长回答。"
                            }
                        }
                    ]
                }
            )
            for index in range(LONG_LINES):
                emit(
                    {
                        "choices": [
                            {
                                "delta": {
                                    "content": f"第{index:03d}行回答内容，"
                                    + "用于验证附件展开。" * 8
                                    + "\n"
                                }
                            }
                        ]
                    }
                )
            emit(
                {
                    "choices": [],
                    "usage": {
                        "prompt_tokens": 2000,
                        "completion_tokens": 300,
                        "prompt_tokens_details": {"cached_tokens": 1500},
                    },
                }
            )
            emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_render.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    helpers = load_agency_helpers()
    state = tempfile.TemporaryDirectory(prefix="libliui-jing-render-")
    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    socket_path = os.path.join(state.name, "render.sock")
    environment = os.environ.copy()
    environment.update(
        {
            "JING_ENDPOINT": (
                f"http://127.0.0.1:{server.server_port}/chat/completions"
            ),
            "JING_API_KEY": "test-key",
            "JING_MODEL": "fake-model",
            "JING_STATE_DIR": state.name,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(state.name, "workspace"),
        }
    )
    process = subprocess.Popen(
        [
            sys.argv[1],
            "--agency",
            socket_path,
            "--wish",
            "折叠和附件",
            "--quit-after-ms",
            "45000",
        ],
        env=environment,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    agent = None
    try:
        sock = helpers.connect_with_retry(socket_path, time.monotonic() + 8)
        agent = helpers.Agent(sock)
        agent.call(
            "session.hello",
            {"protocol": "libliui-agency/0.2", "profile": "agent"},
        )

        def snapshot_nodes():
            return agent.snapshot()

        def chat_metrics(nodes):
            chat = next(
                node for node in nodes if node.get("id") == "jing.chat"
            )
            return chat["bounds"], chat["numeric"]

        def status_of(nodes):
            node = next(
                (node for node in nodes if node.get("id") == "jing.status"),
                None,
            )
            return str(node.get("value", "")) if node else ""

        def click(x, y):
            for phase, extra in (
                ("move", {}),
                ("press", {"button": "left"}),
                ("release", {"button": "left"}),
            ):
                agent.call(
                    "input.inject",
                    {
                        "event": {
                            "type": "pointer",
                            "phase": phase,
                            "x": x,
                            "y": y,
                            **extra,
                        }
                    },
                )
            time.sleep(0.35)

        def nudge(x, y):
            # In the headless agency window frame delivery is input driven;
            # a harmless pointer move lets pending background layout measure
            # continue while we poll the world snapshot.
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "pointer",
                        "phase": "move",
                        "x": x,
                        "y": y,
                    }
                },
            )
            time.sleep(0.12)

        def scroll(x, y, delta):
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "pointer",
                        "phase": "scroll",
                        "x": x,
                        "y": y,
                        "scroll_y": delta,
                    }
                },
            )
            time.sleep(0.6)

        # Wait for the turn to finish: approval requested for the shell call
        # is allowed through the agency command; the long final answer makes
        # the last assistant entry an artifact preview.
        deadline = time.monotonic() + 25
        nodes = []
        while time.monotonic() < deadline:
            nodes = snapshot_nodes()
            if any(
                node.get("id") == "jing.approval"
                and str(node.get("value", "")).strip()
                for node in nodes
            ):
                agent.call("command", {"name": "approval.allow", "args": {}})
                time.sleep(0.2)
                continue
            if status_of(nodes) == "待命" and any(
                str(node.get("id", "")).startswith("jing.message.")
                and node.get("name") == "景"
                for node in nodes
            ):
                break
            time.sleep(0.1)
        else:
            print(f"turn did not finish: status={status_of(nodes)}",
                  file=sys.stderr)
            return 1
        time.sleep(0.4)
        nodes = snapshot_nodes()

        process_nodes = [
            node
            for node in nodes
            if str(node.get("id", "")).startswith("jing.message.")
            and str(node.get("name", "")).startswith("思考过程")
        ]
        if not process_nodes:
            print("no 思考过程 message node in the world", file=sys.stderr)
            return 1
        process_text = str(process_nodes[-1].get("value", ""))
        if "[工具]" not in process_text or "[结果]" not in process_text:
            print("process node lost the grouped tool trace", file=sys.stderr)
            return 1

        assistant_nodes = [
            node
            for node in nodes
            if str(node.get("id", "")).startswith("jing.message.")
            and node.get("name") == "景"
        ]
        if not assistant_nodes:
            print("no assistant message node", file=sys.stderr)
            return 1
        assistant_text = str(assistant_nodes[-1].get("value", ""))
        if "…[artifact " not in assistant_text:
            print("long assistant answer was not stored as an artifact",
                  file=sys.stderr)
            return 1

        stats_nodes = [
            node
            for node in nodes
            if str(node.get("id", "")).startswith("jing.message.")
            and node.get("name") == "回合统计"
        ]
        stats_text = str(stats_nodes[-1].get("value", "")) if stats_nodes else ""
        if (
            not stats_nodes
            or "模型 fake-model" not in stats_text
            or "未命中输入 500" not in stats_text
            or "缓存命中 1.5K (75.0%)" not in stats_text
            or " · 输入 " in stats_text
            or "耗时 " not in stats_text
            or "输出 300 tokens" not in stats_text
        ):
            print(f"missing turn stats line: {stats_text!r}",
                  file=sys.stderr)
            return 1

        bounds, numeric = chat_metrics(nodes)
        if numeric["max"] > 400.0:
            print(
                "conversation is not collapsed by default: "
                f"max={numeric['max']}",
                file=sys.stderr,
            )
            return 1

        cx = bounds[0] + bounds[2] * 0.5
        cy = bounds[1] + bounds[3] * 0.5

        # Process summary: click the collapsed summary line, expect the
        # expanded trace to add height; click the header again to collapse.
        scroll(cx, cy, -10000.0)
        expanded = False
        for dy in range(10, 300, 6):
            y = bounds[1] + dy
            click(cx, y)
            nodes = snapshot_nodes()
            status = status_of(nodes)
            if status == "已展开思考过程":
                expanded = True
                break
            if status == "已展开附件全文":
                # Toggled an artifact footer before finding the summary;
                # collapse it again and keep scanning.
                click(cx, y)
                scroll(cx, cy, -10000.0)
        if not expanded:
            print("could not expand a process summary by clicking",
                  file=sys.stderr)
            return 1
        deadline = time.monotonic() + 6
        expanded_numeric = None
        while time.monotonic() < deadline:
            nudge(cx, cy)
            nodes = snapshot_nodes()
            _, expanded_numeric = chat_metrics(nodes)
            if expanded_numeric["max"] > 200.0:
                break
        if expanded_numeric is None or expanded_numeric["max"] <= 200.0:
            print(
                "expanded process trace did not grow: "
                f"max={expanded_numeric}",
                file=sys.stderr,
            )
            return 1
        scroll(cx, cy, -10000.0)
        click(cx, bounds[1] + dy)
        nodes = snapshot_nodes()
        if status_of(nodes) != "已收起思考过程":
            print(
                f"clicking the expanded header did not collapse: "
                f"{status_of(nodes)}",
                file=sys.stderr,
            )
            return 1
        deadline = time.monotonic() + 6
        collapsed_numeric = None
        while time.monotonic() < deadline:
            nudge(cx, cy)
            nodes = snapshot_nodes()
            _, collapsed_numeric = chat_metrics(nodes)
            if collapsed_numeric["max"] <= 400.0:
                break
        if collapsed_numeric is None or collapsed_numeric["max"] > 400.0:
            print(
                "collapsed process trace is still tall: "
                f"max={collapsed_numeric}",
                file=sys.stderr,
            )
            return 1

        # Artifact footer: scroll to the bottom of the preview, click the
        # "展开全文" footer and expect the full text to be loaded.
        scroll(cx, cy, 10000.0)
        expanded_artifact = False
        for y in range(
            int(bounds[1] + bounds[3] - 80),
            int(bounds[1] + bounds[3] - 6),
            6,
        ):
            click(cx, float(y))
            nodes = snapshot_nodes()
            if status_of(nodes) == "已展开附件全文":
                expanded_artifact = True
                break
        if not expanded_artifact:
            print("could not expand the artifact preview by clicking",
                  file=sys.stderr)
            return 1
        deadline = time.monotonic() + 6
        artifact_numeric = None
        while time.monotonic() < deadline:
            nudge(cx, cy)
            nodes = snapshot_nodes()
            _, artifact_numeric = chat_metrics(nodes)
            if artifact_numeric["max"] > 4000.0:
                break
        if artifact_numeric is None or artifact_numeric["max"] <= 4000.0:
            print(
                "expanded artifact did not grow: "
                f"max={artifact_numeric}",
                file=sys.stderr,
            )
            return 1

        # Control-stream tool entries (shell call, shell result, file ops)
        # fold to one summary line by default; clicking expands the entry and
        # clicking its header collapses it again.
        nodes = snapshot_nodes()
        log = next(node for node in nodes if node.get("id") == "jing.log")
        lb = log["bounds"]
        # FE-09 后右栏默认是“终端卡片”分段视图；测原始控制流折叠条目前先切到“实时流”分段。
        seg_x = lb[0] + lb[2] * 0.75
        seg_y = lb[1] - 25.0
        for phase, extra in (("move", {}), ("press", {"button": "left"}), ("release", {"button": "left"})):
            agent.call("input.inject", {"event": {"type": "pointer", "phase": phase, "x": seg_x, "y": seg_y, **extra}})
        time.sleep(0.6)
        lx = lb[0] + lb[2] * 0.5
        expanded_tool = False
        tool_dy = 0.0
        for dy in (10, 14, 18, 22, 28, 34, 42):
            click(lx, lb[1] + dy)
            nodes = snapshot_nodes()
            if status_of(nodes) == "已展开工具条目":
                expanded_tool = True
                tool_dy = dy
                break
        if not expanded_tool:
            print(
                "could not expand a collapsed tool entry by clicking",
                file=sys.stderr,
            )
            return 1
        click(lx, lb[1] + tool_dy)
        nodes = snapshot_nodes()
        if status_of(nodes) != "已收起工具条目":
            print(
                f"expanded tool entry did not collapse: {status_of(nodes)}",
                file=sys.stderr,
            )
            return 1
    finally:
        if agent is not None:
            agent.close()
        process.terminate()
        try:
            process.wait(timeout=6)
        except subprocess.TimeoutExpired:
            process.kill()
            process.wait(timeout=4)
        server.shutdown()
        server.server_close()
        state.cleanup()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
