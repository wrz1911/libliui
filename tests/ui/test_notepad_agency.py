#!/usr/bin/env python3
"""Real Notepad + Agency socket external-agent acceptance test."""

from __future__ import annotations

import base64
import json
import os
import socket
import subprocess
import sys
import tempfile
import time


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
        request = {
            "jsonrpc": "2.0",
            "id": self.next_id,
            "method": method,
        }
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


def wait_for_render_artifact(agent: Agent, deadline: float) -> dict:
    last_error = None
    while time.monotonic() < deadline:
        try:
            result = agent.call(
                "render.snapshot",
                {
                    "target": "window",
                    "format": "bgra8",
                    "transport": "artifact",
                },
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
        total = int(artifact.get("size", 0))
        width = int(result.get("width", 0))
        height = int(result.get("height", 0))
        chunk = agent.call(
            "blob.read",
            {
                "id": artifact.get("id", ""),
                "offset": 0,
                "max_bytes": 256 * 1024,
            },
        )["result"]
        part = base64.b64decode(chunk.get("data_base64", ""), validate=True)
        size = int(chunk.get("size", 0))
        if size == len(part) and size > 0 and width > 0 and height > 0 and total == width * height * 4:
            return result
        last_error = RuntimeError(f"blob.read returned an invalid chunk: {chunk}")
        time.sleep(0.05)
    raise TimeoutError(f"render.snapshot artifact did not produce a frame: {last_error}")


def wait_for_render_png(agent: Agent, deadline: float) -> None:
    if os.environ.get("LIBLIUI_EXPECT_PNG") != "1":
        return
    last_error = None
    while time.monotonic() < deadline:
        try:
            result = agent.call(
                "render.snapshot",
                {
                    "target": "window",
                    "format": "png",
                    "transport": "artifact",
                },
            )["result"]
        except RuntimeError as error:
            last_error = error
            time.sleep(0.05)
            continue
        artifact = result.get("artifact")
        if result.get("encoding") != "png" or not isinstance(artifact, dict):
            last_error = RuntimeError(f"render.snapshot returned no PNG: {result}")
            time.sleep(0.05)
            continue
        chunk = agent.call(
            "blob.read",
            {
                "id": artifact.get("id", ""),
                "offset": 0,
                "max_bytes": 256 * 1024,
            },
        )["result"]
        data = base64.b64decode(chunk.get("data_base64", ""), validate=True)
        if data.startswith(b"\x89PNG\r\n\x1a\n"):
            return
        last_error = RuntimeError("render.snapshot PNG does not start with PNG signature")
        time.sleep(0.05)
    raise TimeoutError(f"PNG render snapshot did not complete: {last_error}")


def wait_for(nodes_fn, predicate, deadline):
    while time.monotonic() < deadline:
        nodes = nodes_fn()
        if predicate(nodes):
            return nodes
        time.sleep(0.05)
    raise TimeoutError("expected UI state did not appear")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_notepad_agency.py <notepad>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0

    notepad = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="libliui-notepad-agency-") as directory:
        socket_path = os.path.join(directory, "notepad.sock")
        process = subprocess.Popen(
            [
                notepad,
                "--agency",
                socket_path,
                "--quit-after-ms",
                "6000",
            ],
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        agent = None
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 5)
            agent = Agent(sock)
            hello = agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.1", "profile": "agent"},
            )
            if hello["result"]["app"]["name"] != "libliui Notepad":
                print(f"unexpected app: {hello}", file=sys.stderr)
                return 1
            if hello["result"]["capabilities"] != ["observe", "act", "input", "command", "time", "render"]:
                print(f"unexpected grant capabilities: {hello}", file=sys.stderr)
                return 1

            rendered = wait_for_render_artifact(agent, time.monotonic() + 5)
            if rendered.get("encoding") != "bgra8":
                print(f"unexpected render encoding: {rendered}", file=sys.stderr)
                return 1
            wait_for_render_png(agent, time.monotonic() + 5)

            manifest = agent.call("describe")["result"]
            command_names = {
                command.get("name")
                for command in manifest.get("commands", [])
            }
            if not {"document.new", "document.save"} <= command_names:
                print(f"Notepad commands missing: {manifest}", file=sys.stderr)
                return 1

            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "button" and node.get("name") == "帮助"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            text_area = next(
                (node for node in nodes if node.get("role") == "text_area"),
                None,
            )
            if text_area is None or text_area.get("actions") != [
                "focus",
                "set_text_selection",
                "scroll",
                "set_text",
            ]:
                print(f"text area actions missing: {text_area}", file=sys.stderr)
                return 1
            agent.call(
                "act",
                {
                    "node": text_area["id"],
                    "action": "set_text_selection",
                    "args": {"caret": 2, "anchor": 0},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "text_area"
                    and node.get("text", {}).get("caret") == 2
                    and node.get("text", {}).get("anchor") == 0
                    for node in value
                ),
                time.monotonic() + 5,
            )
            agent.call(
                "act",
                {
                    "node": text_area["id"],
                    "action": "set_text",
                    "args": {"text": "Agent text"},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and node.get("value") == "Agent text"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            replaced_text = next(
                node for node in nodes if node.get("id") == text_area["id"]
            )
            if replaced_text.get("value") != "Agent text":
                print(f"Notepad set_text did not replace editor value: "
                      f"{replaced_text}", file=sys.stderr)
                return 1

            # Open Format -> Shadow to reach the font-size slider, then set it
            # via the argument-bearing set_value action.
            format_node = next(
                node
                for node in nodes
                if node.get("role") == "button" and node.get("name") == "格式"
            )
            agent.call(
                "act", {"node": format_node["id"], "action": "click"}
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "menu_item"
                    and node.get("name") == "阴影..."
                    for node in value
                ),
                time.monotonic() + 5,
            )
            shadow_item = next(
                node
                for node in nodes
                if node.get("role") == "menu_item"
                and node.get("name") == "阴影..."
            )
            agent.call(
                "act", {"node": shadow_item["id"], "action": "click"}
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "slider"
                    and node.get("actions") == ["focus", "set_value"]
                    for node in value
                ),
                time.monotonic() + 5,
            )
            slider = next(
                node for node in nodes if node.get("role") == "slider"
            )
            if abs(slider.get("numeric", {}).get("value", -1) - 18.18) > 0.5:
                print(f"unexpected initial font slider: {slider}", file=sys.stderr)
                return 1
            agent.call(
                "act",
                {
                    "node": slider["id"],
                    "action": "set_value",
                    "args": {"value": 50},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "slider"
                    and abs(node.get("numeric", {}).get("value", -1) - 50.0)
                    < 0.01
                    for node in value
                ),
                time.monotonic() + 5,
            )
            updated_slider = next(
                node for node in nodes if node.get("role") == "slider"
            )
            if updated_slider.get("actions") != ["focus", "set_value"]:
                print(f"slider actions changed: {updated_slider}", file=sys.stderr)
                return 1
            close_node = next(
                (
                    node
                    for node in nodes
                    if node.get("role") == "button" and node.get("name") == "×"
                ),
                None,
            )
            if close_node is not None:
                agent.call(
                    "act", {"node": close_node["id"], "action": "click"}
                )
                wait_for(
                    agent.snapshot,
                    lambda value: not any(
                        node.get("role") == "slider" for node in value
                    ),
                    time.monotonic() + 5,
                )
            command_result = agent.call(
                "command", {"name": "document.new", "args": {}}
            )
            if "error" in command_result:
                print(f"document.new command failed: {command_result}",
                      file=sys.stderr)
                return 1
            result_payload = command_result.get("result", {}).get("result", {})
            if (result_payload.get("document") != "new" or
                    result_payload.get("path") != "notes.txt"):
                print(f"document.new result missing: {command_result}",
                      file=sys.stderr)
                return 1
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and (node.get("value") or "") == ""
                    for node in value
                ),
                time.monotonic() + 5,
            )
            reset_text = next(
                node for node in nodes if node.get("id") == text_area["id"]
            )
            if (reset_text.get("value") or "") != "":
                print(f"document.new did not clear the editor: {reset_text}",
                      file=sys.stderr)
                return 1

            agent.call(
                "act",
                {
                    "node": text_area["id"],
                    "action": "set_text",
                    "args": {"text": "Injected key target"},
                },
            )
            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and node.get("value") == "Injected key target"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "key",
                        "phase": "press",
                        "key": "n",
                        "mods": 2,
                    }
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and (node.get("value") or "") == ""
                    for node in value
                ),
                time.monotonic() + 5,
            )
            injected_text = next(
                node for node in nodes if node.get("id") == text_area["id"]
            )
            if (injected_text.get("value") or "") != "":
                print(f"injected Ctrl+N did not clear editor: {injected_text}",
                      file=sys.stderr)
                return 1

            agent.call(
                "act", {"node": text_area["id"], "action": "focus"}
            )
            agent.call(
                "input.inject",
                {"event": {"type": "text", "commit": "Agent typed"}},
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and node.get("value") == "Agent typed"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            typed_text = next(
                node for node in nodes if node.get("id") == text_area["id"]
            )
            if typed_text.get("value") != "Agent typed":
                print(f"injected text did not edit Notepad: {typed_text}",
                      file=sys.stderr)
                return 1

            # Right-click the editor: the context menu must open ahead of the
            # text area's pointer handling, and its selection action must act
            # on the editor.
            bounds = typed_text.get("bounds") or [0.0, 0.0, 1.0, 1.0]
            context_x = bounds[0] + bounds[2] * 0.5
            context_y = bounds[1] + bounds[3] * 0.5
            for phase, serial, timestamp in (
                ("enter", 7001, 7000),
                ("move", 7002, 7001),
                ("press", 7003, 7002),
                ("release", 7004, 7010),
            ):
                event = {
                    "type": "pointer",
                    "phase": phase,
                    "x": context_x,
                    "y": context_y,
                }
                if phase in ("press", "release"):
                    event.update({
                        "button": "right",
                        "serial": serial,
                        "time": timestamp,
                    })
                agent.call("input.inject", {"event": event})
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "menu_item"
                    and node.get("name") == "全选"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            context_names = {
                node.get("name")
                for node in nodes
                if node.get("role") == "menu_item"
            }
            for expected in ("撤销", "重做", "剪切", "复制", "粘贴",
                             "删除", "全选"):
                if expected not in context_names:
                    print(f"Notepad editor context menu missing {expected!r}: "
                          f"{sorted(name for name in context_names if name)}",
                          file=sys.stderr)
                    return 1
            select_all = next(
                node
                for node in nodes
                if node.get("role") == "menu_item"
                and node.get("name") == "全选"
            )
            agent.call(
                "act", {"node": select_all["id"], "action": "click"}
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == typed_text["id"]
                    and node.get("text", {}).get("anchor") == 0
                    and node.get("text", {}).get("caret")
                    == len("Agent typed")
                    for node in value
                ),
                time.monotonic() + 5,
            )

            help_node = next(
                node
                for node in nodes
                if node.get("role") == "button" and node.get("name") == "帮助"
            )
            if help_node.get("actions") != ["focus", "click"]:
                print(f"help button has no click action: {help_node}", file=sys.stderr)
                return 1
            help_bounds = help_node.get("bounds") or [0.0, 0.0, 1.0, 1.0]
            help_x = help_bounds[0] + help_bounds[2] * 0.5
            help_y = help_bounds[1] + help_bounds[3] * 0.5
            for phase, serial, timestamp in (
                ("down", 6001, 6000),
                ("up", 6002, 6010),
            ):
                agent.call(
                    "input.inject",
                    {
                        "event": {
                            "type": "touch",
                            "phase": phase,
                            "id": 9,
                            "x": help_x,
                            "y": help_y,
                            "serial": serial,
                            "time": timestamp,
                        }
                    },
                )

            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "menu_item"
                    and node.get("name") == "关于 Notepad"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            about_item = next(
                node
                for node in nodes
                if node.get("role") == "menu_item"
                and node.get("name") == "关于 Notepad"
            )
            if about_item.get("actions") != ["focus", "click"]:
                print(f"about item has no click action: {about_item}", file=sys.stderr)
                return 1
            agent.call("act", {"node": about_item["id"], "action": "click"})

            wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "dialog"
                    and node.get("name") == "关于 Notepad"
                    for node in value
                ),
                time.monotonic() + 5,
            )
            agent.close()
            agent = None
            try:
                exit_code = process.wait(timeout=6)
            except subprocess.TimeoutExpired:
                print("Notepad did not exit after --quit-after-ms", file=sys.stderr)
                return 1
            if exit_code != 0:
                print(f"Notepad exited with {exit_code}", file=sys.stderr)
                return 1
            if os.path.exists(socket_path):
                print("Notepad socket was not removed on exit", file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
        print("Notepad Agency acceptance test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
