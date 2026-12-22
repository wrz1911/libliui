#!/usr/bin/env python3
"""External Agent acceptance for Jing's World, model loop and tool approval."""

from __future__ import annotations

import base64
import json
import os
import socket
import sqlite3
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path


def connect_with_retry(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(2)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.03)
    raise TimeoutError(f"no Unix socket listener at {path}")


class Agent:
    def __init__(self, sock: socket.socket) -> None:
        self.sock = sock
        self.stream = sock.makefile("r", encoding="utf-8", newline="\n")
        self.next_id = 1

    def call(self, method: str, params: dict | None = None) -> dict:
        request = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        self.next_id += 1
        if params is not None:
            request["params"] = params
        self.sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
        line = self.stream.readline()
        if not line:
            raise RuntimeError("Agency connection closed")
        response = json.loads(line)
        if "error" in response:
            raise RuntimeError(f"{method} failed: {response}")
        return response

    def snapshot(self) -> list[dict]:
        return self.call("observe.snapshot")["result"]["nodes"]

    def close(self) -> None:
        self.stream.close()
        self.sock.close()


class ModelServer:
    def __init__(self, command: str, file_path: str = "",
                 file_dir: str = "") -> None:
        self.command = command
        self.file_path = file_path
        self.file_dir = file_dir
        self.file_test_stage = 0
        self.requests: list[dict] = []
        self.lock = threading.Lock()
        outer = self

        class Handler(BaseHTTPRequestHandler):
            def do_POST(self) -> None:
                length = int(self.headers.get("Content-Length", "0"))
                raw = self.rfile.read(length)
                try:
                    request = json.loads(raw.decode("utf-8"))
                except Exception:
                    request = {}
                last_user = ""
                for item in reversed(request.get("messages", [])):
                    if item.get("role") == "user":
                        last_user = str(item.get("content", ""))
                        break
                with outer.lock:
                    outer.requests.append(request)
                    count = len(outer.requests)
                def tool_message(call_id: str, name: str,
                                 arguments: dict) -> dict:
                    return {
                        "role": "assistant",
                        "content": "",
                        "tool_calls": [
                            {
                                "id": call_id,
                                "type": "function",
                                "function": {
                                    "name": name,
                                    "arguments": json.dumps(arguments),
                                },
                            }
                        ],
                    }

                file_stage = None
                if "远端文件测试" in last_user:
                    with outer.lock:
                        file_stage = outer.file_test_stage
                        outer.file_test_stage += 1
                if file_stage == 0:
                    message = tool_message(
                        "call-jing-remote-file-open",
                        "fs_open",
                        {
                            "path": outer.file_path,
                            "read": True,
                            "write": True,
                            "create": True,
                            "truncate": True,
                        },
                    )
                elif file_stage == 1:
                    message = tool_message(
                        "call-jing-remote-file-write",
                        "fs_write",
                        {
                            "handle": "file-1",
                            "offset": 0,
                            "data": "remote-provider-ok",
                        },
                    )
                elif file_stage == 2:
                    message = tool_message(
                        "call-jing-remote-file-read",
                        "fs_read",
                        {
                            "handle": "file-1",
                            "offset": 0,
                            "length": 64,
                        },
                    )
                elif file_stage == 3:
                    message = tool_message(
                        "call-jing-remote-file-list",
                        "fs_list",
                        {"path": outer.file_dir, "limit": 10},
                    )
                elif file_stage is not None:
                    tool_text = "\n".join(
                        str(item.get("content", ""))
                        for item in request.get("messages", [])
                        if item.get("role") == "tool"
                    )
                    message = {
                        "role": "assistant",
                        "content": (
                            "远端文件测试完成"
                            if "remote-provider-ok" in tool_text
                            and "remote-file.txt" in tool_text
                            else "远端文件测试失败"
                        ),
                    }
                elif "取消测试" in last_user:
                    message = {
                        "role": "assistant",
                        "content": "",
                        "tool_calls": [
                            {
                                "id": "call-jing-cancel",
                                "type": "function",
                                "function": {
                                    "name": "shell",
                                    "arguments": json.dumps(
                                        {"command": "printf cancel-ok"}
                                    ),
                                },
                            }
                        ],
                    }
                elif "排队消息恢复" in last_user:
                    message = {
                        "role": "assistant",
                        "content": "恢复完成",
                    }
                elif count == 1:
                    message = {
                        "role": "assistant",
                        "content": "",
                        "tool_calls": [
                            {
                                "id": "call-jing-e2e",
                                "type": "function",
                                "function": {
                                    "name": "shell",
                                    "arguments": json.dumps(
                                        {"command": outer.command}
                                    ),
                                },
                            }
                        ],
                    }
                else:
                    content = "愿望已经执行。\n" + "\n".join(
                        f"完成记录 {index}"
                        for index in range(1, 81)
                    )
                    message = {
                        "role": "assistant",
                        "content": content,
                    }
                body = json.dumps(
                    {"choices": [{"message": message}]}
                ).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args) -> None:
                return

        self.server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
        self.thread = threading.Thread(
            target=self.server.serve_forever, daemon=True
        )
        self.thread.start()

    @property
    def endpoint(self) -> str:
        return f"http://127.0.0.1:{self.server.server_port}/chat/completions"

    def close(self) -> None:
        self.server.shutdown()
        self.server.server_close()


def wait_for_render_artifact(agent: Agent, deadline: float) -> dict:
    last_error = None
    while time.monotonic() < deadline:
        try:
            result = agent.call(
                "render.snapshot",
                {"target": "window", "format": "bgra8", "transport": "artifact"},
            )["result"]
        except RuntimeError as error:
            last_error = error
            time.sleep(0.05)
            continue
        artifact = result.get("artifact")
        if result.get("transport") != "artifact" or not isinstance(artifact, dict):
            last_error = RuntimeError(f"render.snapshot returned no artifact: {result}")
            time.sleep(0.05)
            continue
        chunk = agent.call(
            "blob.read",
            {"id": artifact.get("id", ""), "offset": 0, "max_bytes": 256 * 1024},
        )["result"]
        part = base64.b64decode(chunk.get("data_base64", ""), validate=True)
        if (int(chunk.get("size", 0)) == len(part) and part
                and int(result.get("width", 0)) > 0
                and int(result.get("height", 0)) > 0
                and int(artifact.get("size", 0)) ==
                int(result["width"]) * int(result["height"]) * 4):
            return result
        last_error = RuntimeError(f"blob.read returned an invalid chunk: {chunk}")
        time.sleep(0.05)
    raise TimeoutError(f"render artifact did not complete: {last_error}")


def wait_for_render_png(agent: Agent, deadline: float) -> None:
    if os.environ.get("LIBLIUI_EXPECT_PNG") != "1":
        try:
            result = agent.call(
                "render.snapshot",
                {"target": "window", "format": "png", "transport": "artifact"},
            )
        except RuntimeError:
            return
        raise RuntimeError(
            f"render.snapshot unexpectedly supported PNG without image: {result}"
        )
    last_error = None
    while time.monotonic() < deadline:
        try:
            result = agent.call(
                "render.snapshot",
                {"target": "window", "format": "png", "transport": "artifact"},
            )["result"]
        except RuntimeError as error:
            last_error = error
            time.sleep(0.05)
            continue
        artifact = result.get("artifact")
        if result.get("encoding") != "png" or not isinstance(artifact, dict):
            last_error = RuntimeError(
                f"render.snapshot returned no PNG: {result}"
            )
            time.sleep(0.05)
            continue
        chunk = agent.call(
            "blob.read",
            {"id": artifact.get("id", ""), "offset": 0, "max_bytes": 256 * 1024},
        )["result"]
        data = base64.b64decode(chunk.get("data_base64", ""), validate=True)
        if data.startswith(b"\x89PNG\r\n\x1a\n"):
            return
        last_error = RuntimeError("PNG snapshot has no PNG signature")
        time.sleep(0.05)
    raise TimeoutError(f"PNG render snapshot did not complete: {last_error}")


def wait_for(nodes_fn, predicate, deadline, description):
    while time.monotonic() < deadline:
        nodes = nodes_fn()
        if predicate(nodes):
            return nodes
        time.sleep(0.05)
    raise TimeoutError(f"expected Jing World state did not appear: {description}")


def main() -> int:
    if len(sys.argv) not in (2, 3):
        print(
            "usage: test_jing_agency.py <jing> [<libliui-unixd>]",
            file=sys.stderr,
        )
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    with tempfile.TemporaryDirectory(prefix="libliui-jing-agency-") as directory:
        socket_path = os.path.join(directory, "jing.sock")
        daemon_socket = os.path.join(directory, "unixd.sock")
        output_path = Path(directory) / "tool-result"
        command = f"printf e2e-ok; printf e2e-ok > {output_path}"
        remote_file = os.path.join(directory, "remote-file.txt")
        model = ModelServer(command, remote_file, directory)
        environment = os.environ.copy()
        environment.update(
            {
                "JING_ENDPOINT": model.endpoint,
                "JING_API_KEY": "test-key",
                "JING_MODEL": "deepseek-flash",
                "JING_STATE_DIR": os.path.join(directory, "state"),
                "JING_DESKTOP_NOTIFY": "0",
                "JING_WORKSPACE": os.path.join(directory, "workspace"),
            }
        )
        daemon = None
        if len(sys.argv) == 3:
            daemon = subprocess.Popen(
                [sys.argv[2], "--socket", daemon_socket],
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
                cwd=directory,
            )
            probe = connect_with_retry(
                daemon_socket, time.monotonic() + 8
            )
            probe.close()
        arguments = [
            sys.argv[1],
            "--agency",
            socket_path,
            "--quit-after-ms",
            "60000",
        ]
        if daemon is not None:
            arguments += ["--unix-socket", daemon_socket]
        process = subprocess.Popen(
            arguments,
            env=environment,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        agent = None
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 8)
            agent = Agent(sock)
            hello = agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.1", "profile": "agent"},
            )
            if hello["result"]["app"]["name"] != "景":
                print(f"unexpected app: {hello}", file=sys.stderr)
                return 1
            if hello["result"]["capabilities"] != [
                "observe",
                "act",
                "input",
                "command",
                "time",
                "render",
            ]:
                print(f"unexpected grant: {hello}", file=sys.stderr)
                return 1

            wait_for_render_artifact(agent, time.monotonic() + 8)
            wait_for_render_png(agent, time.monotonic() + 8)

            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.window"
                    and node.get("role") == "window"
                    for node in value
                ),
                time.monotonic() + 8,
                "window",
            )
            wish = next(
                (node for node in nodes if node.get("id") == "jing.wish"),
                None,
            )
            if wish is None or not {
                "focus",
                "set_text",
                "set_text_selection",
            } <= set(wish.get("actions", [])):
                print(f"Jing wish node missing: {wish}", file=sys.stderr)
                return 1
            nodes = wait_for(
                agent.snapshot,
                lambda value: all(
                    any(
                        node.get("id") == node_id
                        and "invoke" in node.get("actions", [])
                        for node in value
                    )
                    for node_id in (
                        "jing.new_chat",
                        "jing.fork",
                        "jing.export",
                        "jing.settings",
                        "jing.permission",
                        "jing.model",
                        "jing.desktop_control",
                        "jing.send",
                    )
                )
                and any(
                    node.get("id") == "jing.sessions" for node in value
                ),
                time.monotonic() + 8,
                "sidebar and composer World controls",
            )
            desktop_control = next(
                node for node in nodes
                if node.get("id") == "jing.desktop_control"
            )
            permission_control = next(
                node for node in nodes
                if node.get("id") == "jing.permission"
            )
            if (
                desktop_control.get("name") != "屏幕和键鼠控制"
                or desktop_control.get("value") != "关闭"
                or desktop_control.get("state", {}).get("checked") is not False
                or "invoke" not in desktop_control.get("actions", [])
                or desktop_control["bounds"][0]
                >= permission_control["bounds"][0]
            ):
                print(
                    f"desktop control default state missing: {desktop_control}",
                    file=sys.stderr,
                )
                return 1
            # The four composer toolbar buttons must never overlap: at the
            # default 1180px window the desktop-control toggle used to run
            # 26px into the permission button.
            toolbar_nodes = [
                next(
                    node
                    for node in nodes
                    if node.get("id") == node_id
                )
                for node_id in (
                    "jing.desktop_control",
                    "jing.permission",
                    "jing.model",
                    "jing.send",
                )
            ]
            for index, left in enumerate(toolbar_nodes):
                for right in toolbar_nodes[index + 1:]:
                    lb = left["bounds"]
                    rb = right["bounds"]
                    if (
                        lb[0] < rb[0] + rb[2]
                        and rb[0] < lb[0] + lb[2]
                        and lb[1] < rb[1] + rb[3]
                        and rb[1] < lb[1] + lb[3]
                    ):
                        print(
                            "composer toolbar buttons collide: "
                            f"{left.get('id')}={lb} vs "
                            f"{right.get('id')}={rb}",
                            file=sys.stderr,
                        )
                        return 1
            session_items = [
                node
                for node in nodes
                if str(node.get("id", "")).startswith("jing.session.")
                and node.get("id") != "jing.session"
            ]
            if not session_items:
                print(f"Jing session list nodes missing: {nodes}", file=sys.stderr)
                return 1
            agent.call(
                "act",
                {"node": "jing.settings", "action": "invoke"},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.settings_panel"
                    and node.get("role") == "dialog"
                    for node in value
                )
                and any(
                    node.get("id") == "jing.settings.tab.workspace"
                    for node in value
                ),
                time.monotonic() + 8,
                "settings panel World nodes",
            )
            agent.call(
                "act",
                {
                    "node": "jing.settings.tab.workspace",
                    "action": "invoke",
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.settings.tab.workspace"
                    and node.get("state", {}).get("selected") is True
                    for node in value
                ),
                time.monotonic() + 8,
                "settings tab action",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.settings.workspace.path"
                    and node.get("value")
                    for node in value
                )
                and any(
                    node.get("id") == "jing.settings.workspace.pick"
                    and "invoke" in node.get("actions", [])
                    for node in value
                ),
                time.monotonic() + 8,
                "workspace settings World controls",
            )
            agent.call(
                "act",
                {"node": "jing.settings.tab.hosts", "action": "invoke"},
            )
            hosts_nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.settings.hosts.item.0"
                    for node in value
                )
                and any(
                    node.get("id") == "jing.settings.hosts.current"
                    for node in value
                ),
                time.monotonic() + 8,
                "hosts tab World controls",
            )
            hosts_current = next(
                node
                for node in hosts_nodes
                if node.get("id") == "jing.settings.hosts.current"
            )
            if daemon is None:
                # Without --unix-socket the default execution host is 本机.
                local_item = next(
                    node
                    for node in hosts_nodes
                    if node.get("id") == "jing.settings.hosts.item.0"
                )
                if (
                    local_item.get("state", {}).get("selected") is not True
                    or "本机" not in hosts_current.get("value", "")
                ):
                    print(
                        "hosts tab should default to 本机: "
                        f"{hosts_current} {local_item}",
                        file=sys.stderr,
                    )
                    return 1
            agent.call(
                "act",
                {
                    "node": "jing.settings.tab.backup",
                    "action": "invoke",
                },
            )
            backup_nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.settings.backup.auto"
                    for node in value
                ),
                time.monotonic() + 8,
                "backup settings World controls",
            )
            backup_auto = next(
                node
                for node in backup_nodes
                if node.get("id") == "jing.settings.backup.auto"
            )
            original_auto = backup_auto.get("value")
            agent.call(
                "act",
                {
                    "node": "jing.settings.backup.auto",
                    "action": "invoke",
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: next(
                    (
                        node
                        for node in value
                        if node.get("id")
                        == "jing.settings.backup.auto"
                    ),
                    {},
                ).get("value")
                != original_auto,
                time.monotonic() + 8,
                "backup auto switch action",
            )
            agent.call(
                "act",
                {
                    "node": "jing.settings.backup.auto",
                    "action": "invoke",
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: next(
                    (
                        node
                        for node in value
                        if node.get("id")
                        == "jing.settings.backup.auto"
                    ),
                    {},
                ).get("value")
                == original_auto,
                time.monotonic() + 8,
                "backup auto switch restore",
            )
            for tab_key, node_id in (
                ("hosts", "jing.settings.hosts.item.0"),
                ("backup", "jing.settings.snapshots.create"),
                ("backup", "jing.settings.state.root"),
                ("recovery", "jing.settings.recovery.hint"),
            ):
                agent.call(
                    "act",
                    {
                        "node": "jing.settings.tab." + tab_key,
                        "action": "invoke",
                    },
                )
                wait_for(
                    agent.snapshot,
                    lambda value, expected_node_id=node_id: any(
                        node.get("id") == expected_node_id
                        for node in value
                    ),
                    time.monotonic() + 8,
                    tab_key + " settings World controls",
                )
            agent.call(
                "act",
                {"node": "jing.settings_panel", "action": "close"},
            )
            wait_for(
                agent.snapshot,
                lambda value: not any(
                    node.get("id") == "jing.settings_panel"
                    for node in value
                ),
                time.monotonic() + 8,
                "settings panel close",
            )
            agent.call(
                "act",
                {"node": "jing.settings", "action": "invoke"},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.settings_panel"
                    for node in value
                ),
                time.monotonic() + 8,
                "settings panel reopen",
            )
            agent.call(
                "input.inject",
                {"event": {"type": "key", "phase": "press", "key": "Escape"}},
            )
            wait_for(
                agent.snapshot,
                lambda value: not any(
                    node.get("id") == "jing.settings_panel"
                    for node in value
                ),
                time.monotonic() + 8,
                "settings panel key-name Escape",
            )
            for node_id, mode, label in (
                ("jing.permission", "read_only", "可查看"),
                ("jing.permission", "workspace_write", "工作区内修改"),
            ):
                agent.call(
                    "act",
                    {"node": node_id, "action": "invoke"},
                )
                wait_for(
                    agent.snapshot,
                    lambda value: any(
                        node.get("id") == "jing.permission_menu"
                        for node in value
                    ),
                    time.monotonic() + 8,
                    "permission menu",
                )
                agent.call(
                    "act",
                    {
                        "node": f"jing.permission.{mode}",
                        "action": "invoke",
                    },
                )
                wait_for(
                    agent.snapshot,
                    lambda value: any(
                        node.get("id") == "jing.permission"
                        and node.get("value") == label
                        for node in value
                    ),
                    time.monotonic() + 8,
                    "permission mode action",
                )
            agent.call(
                "act",
                {"node": "jing.model", "action": "invoke"},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.model_menu"
                    for node in value
                )
                and any(
                    node.get("id") == "jing.model_option.deepseek-flash"
                    for node in value
                ),
                time.monotonic() + 8,
                "model menu World nodes",
            )
            agent.call(
                "act",
                {
                    "node": "jing.model_option.deepseek-flash",
                    "action": "invoke",
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.model"
                    and node.get("value") == "deepseek-flash · 高"
                    for node in value
                )
                and not any(
                    node.get("id") == "jing.model_menu" for node in value
                ),
                time.monotonic() + 8,
                "model menu selection",
            )
            permission_response = agent.call(
                "command",
                {"name": "permission.set", "args": {"mode": "workspace_write"}},
            )
            if permission_response.get("result", {}).get("result", {}).get(
                "mode"
            ) != "workspace_write":
                print(
                    f"permission.set failed: {permission_response}",
                    file=sys.stderr,
                )
                return 1
            model_response = agent.call(
                "command",
                {
                    "name": "model.set",
                    "args": {
                        "model": "deepseek-flash",
                        "effort": "high",
                    },
                },
            )
            if model_response.get("result", {}).get("result", {}).get(
                "model"
            ) != "deepseek-flash":
                print(f"model.set failed: {model_response}", file=sys.stderr)
                return 1
            agent.call(
                "act",
                {
                    "node": "jing.wish",
                    "action": "set_text",
                    "args": {"text": "来自外部 Agent 的愿望"},
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("value") == "来自外部 Agent 的愿望"
                    for node in value
                ),
                time.monotonic() + 8,
                "wish set_text",
            )
            agent.call(
                "act",
                {"node": "jing.wish", "action": "focus"},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("state", {}).get("focused") is True
                    for node in value
                ),
                time.monotonic() + 8,
                "wish focus action",
            )
            agent.call(
                "act",
                {
                    "node": "jing.wish",
                    "action": "set_text_selection",
                    "args": {"caret": 0, "anchor": 3},
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("text", {}).get("caret") == 0
                    and node.get("text", {}).get("anchor") == 3
                    for node in value
                ),
                time.monotonic() + 8,
                "wish selection action",
            )
            wish_bytes = len("来自外部 Agent 的愿望".encode("utf-8"))
            agent.call(
                "act",
                {
                    "node": "jing.wish",
                    "action": "set_text_selection",
                    "args": {
                        "caret": wish_bytes,
                        "anchor": wish_bytes,
                    },
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("text", {}).get("caret") == wish_bytes
                    and node.get("text", {}).get("anchor") == wish_bytes
                    for node in value
                ),
                time.monotonic() + 8,
                "wish caret reset",
            )
            agent.call(
                "input.inject",
                {"event": {"type": "text", "text": "!"}},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("value") == "来自外部 Agent 的愿望!"
                    for node in value
                ),
                time.monotonic() + 8,
                "wish text injection",
            )
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "ime",
                        "preedit": "ni",
                        "preedit_cursor": 2,
                    }
                },
            )
            agent.call(
                "input.inject",
                {"event": {"type": "ime", "commit": "好"}},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("value") == "来自外部 Agent 的愿望!好"
                    for node in value
                ),
                time.monotonic() + 8,
                "wish ime commit",
            )

            nodes = agent.snapshot()
            if any(
                str(node.get("id", "")).startswith("jing.tab.")
                for node in nodes
            ):
                print("legacy tab nodes are still present", file=sys.stderr)
                return 1
            manifest = agent.call("describe")["result"]
            command_names = {
                command.get("name")
                for command in manifest.get("commands", [])
            }
            if not {
                "wish.submit",
                "approval.allow",
                "approval.allow_turn",
                "approval.remember",
                "approval.deny",
            } <= command_names:
                print(f"Jing commands missing: {manifest}", file=sys.stderr)
                return 1

            response = agent.call(
                "command",
                {"name": "wish.submit", "args": {"text": "外部提愿"}},
            )
            if not response.get("result", {}).get("result", {}).get(
                "submitted"
            ):
                print(f"wish.submit failed: {response}", file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith("jing.message.")
                    and node.get("value") == "外部提愿"
                    for node in value
                ),
                time.monotonic() + 8,
                "user message",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.approval"
                    and node.get("value") == command
                    and "allow" in node.get("actions", [])
                    for node in value
                ),
                time.monotonic() + 8,
                "approval request",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.approval.allow"
                    and node.get("role") == "button"
                    and "invoke" in node.get("actions", [])
                    for node in value
                )
                and any(
                    node.get("id") == "jing.approval.deny"
                    and node.get("role") == "button"
                    and "invoke" in node.get("actions", [])
                    for node in value
                )
                and any(
                    node.get("id") == "jing.approval.allow_turn"
                    and node.get("role") == "button"
                    and "invoke" in node.get("actions", [])
                    for node in value
                )
                and any(
                    node.get("id") == "jing.approval.remember"
                    and node.get("role") == "button"
                    and "invoke" in node.get("actions", [])
                    for node in value
                ),
                time.monotonic() + 8,
                "approval World buttons",
            )
            agent.call(
                "act",
                {"node": "jing.approval.allow", "action": "invoke"},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith("jing.message.")
                    and node.get("name") == "shell · stdout"
                    and node.get("value") == "e2e-ok"
                    for node in value
                ),
                time.monotonic() + 8,
                "streamed shell stdout",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith("jing.message.")
                    and str(node.get("value", "")).startswith(
                        "愿望已经执行。"
                    )
                    for node in value
                ),
                time.monotonic() + 8,
                "assistant completion",
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.chat"
                    and node.get("numeric", {}).get("max", 0) > 0
                    for node in value
                ),
                time.monotonic() + 8,
                "scrollable chat node",
            )
            chat = next(
                node for node in nodes
                if node.get("id") == "jing.chat"
            )
            chat_bounds = chat["bounds"]
            chat_x = chat_bounds[0] + chat_bounds[2] * 0.5
            chat_y = chat_bounds[1] + chat_bounds[3] * 0.5
            scroll_before = chat["numeric"]["value"]
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "pointer",
                        "phase": "scroll",
                        "x": chat_x,
                        "y": chat_y,
                        "scroll_y": -48.0,
                        "wheel": True,
                    }
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.chat"
                    and node.get("numeric", {}).get("value", 0)
                    < scroll_before
                    for node in value
                ),
                time.monotonic() + 8,
                "wheel scroll injection",
            )
            scroll_after_wheel = next(
                node["numeric"]["value"]
                for node in nodes
                if node.get("id") == "jing.chat"
            )
            agent.call(
                "act",
                {
                    "node": "jing.chat",
                    "action": "scroll",
                    "args": {"type": 4},
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.chat"
                    and node.get("numeric", {}).get("value", 0)
                    < scroll_after_wheel
                    for node in value
                ),
                time.monotonic() + 8,
                "page-up scroll action",
            )
            agent.call(
                "act",
                {
                    "node": "jing.chat",
                    "action": "scroll",
                    "args": {"type": 5},
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.chat"
                    and node.get("numeric", {}).get("value", 0) > 0
                    for node in value
                ),
                time.monotonic() + 8,
                "page-down scroll action",
            )

            if not output_path.exists():
                print("approved shell command did not run", file=sys.stderr)
                return 1
            operation = None
            deadline = time.monotonic() + 8
            while time.monotonic() < deadline:
                database = sqlite3.connect(
                    "file:"
                    + os.path.join(directory, "state", "jing.sqlite3")
                    + "?mode=ro",
                    uri=True,
                )
                try:
                    operation = database.execute(
                        "SELECT tool, command, workspace_root, result_seq, "
                        "pid, boot_id "
                        "FROM operations ORDER BY id DESC LIMIT 1"
                    ).fetchone()
                finally:
                    database.close()
                if operation is not None and operation[3]:
                    break
                time.sleep(0.05)
            if (
                operation is None
                or operation[0] != "shell"
                or operation[1] != command
                or operation[2] != os.path.join(directory, "workspace")
                or not operation[3]
                or (len(sys.argv) != 3 and not operation[4])
                or not operation[5]
            ):
                print(
                    f"operation ledger mismatch: {operation!r}",
                    file=sys.stderr,
                )
                return 1
            with model.lock:
                if len(model.requests) != 2:
                    print(
                        f"unexpected model request count: {len(model.requests)}",
                        file=sys.stderr,
                    )
                    return 1

            sessions_response = agent.call("command", {"name": "session.list"})
            session_data = sessions_response["result"]["result"]
            original_session = session_data["current"]
            if not original_session or len(session_data["sessions"]) < 1:
                print(
                    f"session list missing current session: {sessions_response}",
                    file=sys.stderr,
                )
                return 1
            new_session = agent.call("command", {"name": "session.new"})
            new_id = new_session["result"]["result"]["id"]
            if not new_id or new_id == original_session:
                print(f"session.new failed: {new_session}", file=sys.stderr)
                return 1
            opened = agent.call(
                "command",
                {"name": "session.open", "args": {"id": original_session}},
            )
            if opened["result"]["result"].get("id") != original_session:
                print(f"session.open failed: {opened}", file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.session"
                    and node.get("description") == original_session
                    for node in value
                ),
                time.monotonic() + 8,
                "session reopen",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith("jing.message.")
                    and node.get("value") == "外部提愿"
                    for node in value
                ),
                time.monotonic() + 8,
                "session history restored",
            )
            search = agent.call(
                "command",
                {
                    "name": "session.search",
                    "args": {
                        "query": "外部提愿",
                        "session_id": original_session,
                    },
                },
            )
            hits = search["result"]["result"].get("hits", [])
            if not any(
                hit.get("session_id") == original_session
                and hit.get("seq")
                for hit in hits
            ):
                print(
                    f"session.search returned no hit: {search}",
                    file=sys.stderr,
                )
                return 1
            read = agent.call(
                "command",
                {
                    "name": "session.read",
                    "args": {
                        "session_id": original_session,
                        "after_seq": 0,
                        "limit": 10,
                    },
                },
            )
            entries = read["result"]["result"].get("entries", [])
            if not any(
                entry.get("text") == "外部提愿" for entry in entries
            ):
                print(
                    f"session.read returned wrong entries: {read}",
                    file=sys.stderr,
                )
                return 1
            external_seq = next(
                entry.get("seq")
                for entry in entries
                if entry.get("text") == "外部提愿"
            )
            submit_cancel = agent.call(
                "command",
                {"name": "wish.submit", "args": {"text": "取消测试"}},
            )
            if not submit_cancel.get("result", {}).get("result", {}).get(
                "submitted"
            ):
                print(f"wish.submit cancel scenario failed: {submit_cancel}",
                      file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.approval"
                    and node.get("value") == "printf cancel-ok"
                    for node in value
                ),
                time.monotonic() + 8,
                "cancel scenario approval",
            )
            queued = agent.call(
                "command",
                {
                    "name": "wish.submit",
                    "args": {"text": "排队消息恢复"},
                },
            )
            if not queued.get("result", {}).get("result", {}).get(
                "submitted"
            ):
                print(f"wish.submit queue scenario failed: {queued}",
                      file=sys.stderr)
                return 1
            cancelled = agent.call("command", {"name": "wish.cancel"})
            if not cancelled.get("result", {}).get("result", {}).get(
                "aborting"
            ):
                print(f"wish.cancel failed: {cancelled}",
                      file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("value") == "排队消息恢复"
                    for node in value
                ),
                time.monotonic() + 8,
                "queued message returned to input",
            )
            if any(
                str(node.get("id", "")).startswith("jing.message.")
                and node.get("value") == "排队消息恢复"
                for node in agent.snapshot()
            ):
                print("queued message was committed before abort",
                      file=sys.stderr)
                return 1
            resumed = agent.call(
                "command",
                {
                    "name": "wish.submit",
                    "args": {"text": "排队消息恢复"},
                },
            )
            if not resumed.get("result", {}).get("result", {}).get(
                "submitted"
            ):
                print(f"wish.submit after abort failed: {resumed}",
                      file=sys.stderr)
                return 1
            wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith("jing.message.")
                    and node.get("value") == "恢复完成"
                    for node in value
                ),
                time.monotonic() + 8,
                "turn after abort",
            )
            agent.call(
                "act",
                {"node": "jing.search", "action": "focus"},
            )
            search_nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.search"
                    and node.get("state", {}).get("focused") is True
                    for node in value
                ),
                time.monotonic() + 8,
                "search focus",
            )
            agent.call(
                "input.inject",
                {"event": {"type": "text", "text": "取消测试"}},
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.search"
                    and node.get("value") == "取消测试"
                    for node in value
                ),
                time.monotonic() + 8,
                "search text input",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.search"
                    and "FTS 搜索结果 1 条"
                    in node.get("description", "")
                    for node in value
                ),
                time.monotonic() + 8,
                "search results",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.search_results"
                    for node in value
                )
                and any(
                    str(node.get("id", "")).startswith(
                        "jing.search_result."
                    )
                    for node in value
                )
                and not any(
                    node.get("id") == "jing.sessions" for node in value
                ),
                time.monotonic() + 8,
                "search result World nodes",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    str(node.get("id", "")).startswith(
                        "jing.search_result."
                    )
                    and any(
                        channel + " · 事件"
                        in node.get("description", "")
                        for channel in ("聊天", "控制流")
                    )
                    for node in value
                ),
                time.monotonic() + 8,
                "search result describes channel target",
            )
            search_node = next(
                node for node in search_nodes
                if node.get("id") == "jing.search"
            )
            search_bounds = search_node["bounds"]
            result_x = search_bounds[0] + 60.0
            result_y = search_bounds[1] + 42.0 + 30.0
            for phase, payload in (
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
                            "x": result_x,
                            "y": result_y,
                            **payload,
                        }
                    },
                )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.status"
                    and node.get("value") == "已定位到搜索结果"
                    for node in value
                ),
                time.monotonic() + 8,
                "search jump settled",
            )
            fork = agent.call(
                "command",
                {
                    "name": "session.fork_from",
                    "args": {"entry_seq": external_seq},
                },
            )
            fork_data = fork.get("result", {}).get("result", {})
            if (
                not fork_data.get("id")
                or fork_data["id"] == original_session
                or fork_data.get("prefill") != "外部提愿"
            ):
                print(
                    f"session.fork_from failed: {fork}",
                    file=sys.stderr,
                )
                return 1
            fork_id = fork_data["id"]
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.session"
                    and node.get("description") == fork_id
                    for node in value
                ),
                time.monotonic() + 8,
                "message fork current session",
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == "jing.wish"
                    and node.get("value") == "外部提愿"
                    for node in value
                ),
                time.monotonic() + 8,
                "message fork prefill",
            )
            fork_entries = agent.call(
                "command",
                {
                    "name": "session.read",
                    "args": {
                        "session_id": fork_id,
                        "after_seq": 0,
                        "limit": 100,
                    },
                },
            )["result"]["result"]["entries"]
            if any(
                entry.get("seq") >= external_seq
                for entry in fork_entries
            ):
                print(
                    f"message fork copied selected message: {fork_entries}",
                    file=sys.stderr,
                )
                return 1
            sessions = agent.call(
                "command", {"name": "session.list"}
            )["result"]["result"]["sessions"]
            fork_summary = next(
                (item for item in sessions if item.get("id") == fork_id),
                None,
            )
            if (
                fork_summary is None
                or fork_summary.get("parent_id") != original_session
            ):
                print(
                    f"message fork parent missing: {fork_summary}",
                    file=sys.stderr,
                )
                return 1

            backup_target = os.path.join(directory, "git-backup.git")
            (Path(directory) / "workspace").mkdir(
                parents=True, exist_ok=True
            )
            (Path(directory) / "workspace" / "backup-test.txt").write_text(
                "automatic backup\n", encoding="utf-8"
            )
            settings_database = sqlite3.connect(
                os.path.join(directory, "state", "jing.sqlite3")
            )
            try:
                now = int(time.time() * 1000)
                for key, value in (
                    ("git_backup_path", backup_target),
                    ("git_backup_enabled", "1"),
                ):
                    settings_database.execute(
                        "INSERT INTO app_settings(key, value, updated_at) "
                        "VALUES(?, ?, ?) ON CONFLICT(key) DO UPDATE SET "
                        "value = excluded.value, "
                        "updated_at = excluded.updated_at",
                        (key, value, now),
                    )
                settings_database.commit()
            finally:
                settings_database.close()
            agent.call(
                "command",
                {
                    "name": "wish.submit",
                    "args": {"text": "自动备份测试"},
                },
            )
            backup = None
            backup_deadline = time.monotonic() + 10
            while time.monotonic() < backup_deadline:
                backup_database = sqlite3.connect(
                    "file:"
                    + os.path.join(directory, "state", "jing.sqlite3")
                    + "?mode=ro",
                    uri=True,
                )
                try:
                    backup = backup_database.execute(
                        "SELECT kind, target, source, ref FROM backups "
                        "WHERE kind = 'git' ORDER BY id DESC LIMIT 1"
                    ).fetchone()
                finally:
                    backup_database.close()
                if backup is not None:
                    break
                time.sleep(0.05)
            if (
                backup is None
                or backup[1] != backup_target
                or backup[2] != os.path.join(directory, "workspace")
                or not backup[3]
            ):
                print(
                    f"automatic git backup missing: {backup!r}",
                    file=sys.stderr,
                )
                return 1
            inspected = subprocess.run(
                [
                    "git",
                    "--git-dir=" + backup_target,
                    "show",
                    backup[3] + ":backup-test.txt",
                ],
                capture_output=True,
                text=True,
            )
            if (
                inspected.returncode != 0
                or "automatic backup" not in inspected.stdout
            ):
                print(
                    f"git backup content missing: {inspected.stderr}",
                    file=sys.stderr,
                )
                return 1
            if daemon is not None:
                response = agent.call(
                    "command",
                    {
                        "name": "wish.submit",
                        "args": {"text": "远端文件测试"},
                    },
                )
                if not response.get("result", {}).get("result", {}).get(
                    "submitted"
                ):
                    print(
                        f"remote file wish failed: {response}",
                        file=sys.stderr,
                    )
                    return 1
                file_deadline = time.monotonic() + 10
                while time.monotonic() < file_deadline:
                    if (
                        Path(remote_file).exists()
                        and Path(remote_file).read_text(encoding="utf-8")
                        == "remote-provider-ok"
                    ):
                        break
                    time.sleep(0.05)
                else:
                    print(
                        "remote unixd file tools did not create the file",
                        file=sys.stderr,
                    )
                    return 1
                wait_for(
                    agent.snapshot,
                    lambda value: any(
                        str(node.get("id", "")).startswith(
                            "jing.message."
                        )
                        and node.get("value") == "远端文件测试完成"
                        for node in value
                    ),
                    time.monotonic() + 8,
                    "remote file tool completion",
                )
        finally:
            if agent is not None:
                agent.close()
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=3)
            model.close()
            if daemon is not None:
                daemon.terminate()
                try:
                    daemon.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    daemon.kill()
                    daemon.wait(timeout=3)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
