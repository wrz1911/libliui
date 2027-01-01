#!/usr/bin/env python3
"""Real UI preview + Agency socket external-agent acceptance test."""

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
        print("usage: test_preview_agency.py <preview>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    with tempfile.TemporaryDirectory(prefix="libliui-preview-agency-") as directory:
        socket_path = os.path.join(directory, "preview.sock")
        process = subprocess.Popen(
            [
                sys.argv[1],
                "--agency",
                socket_path,
                "--quit-after-ms",
                "8000",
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
                {"protocol": "libliui-agency/0.3", "profile": "agent"},
            )
            if hello["result"]["app"]["name"] != "libliui UI preview":
                print(f"unexpected app: {hello}", file=sys.stderr)
                return 1
            if hello["result"]["capabilities"] != ["observe", "act", "input", "time", "render"]:
                print(f"unexpected grant capabilities: {hello}", file=sys.stderr)
                return 1

            rendered = wait_for_render_artifact(agent, time.monotonic() + 5)
            if rendered.get("encoding") != "bgra8":
                print(f"unexpected render encoding: {rendered}", file=sys.stderr)
                return 1
            wait_for_render_png(agent, time.monotonic() + 5)

            nodes = wait_for(
                agent.snapshot,
                lambda value: any(node.get("role") == "slider" for node in value)
                and any(node.get("role") == "text_area" for node in value),
                time.monotonic() + 5,
            )
            slider = next(node for node in nodes if node.get("role") == "slider")
            text_area = next(
                node for node in nodes if node.get("role") == "text_area"
            )
            if slider.get("actions") != ["focus", "set_value"]:
                print(f"slider actions missing: {slider}", file=sys.stderr)
                return 1
            if text_area.get("actions") != [
                "focus",
                "set_text_selection",
                "scroll",
                "set_text",
            ]:
                print(f"text area actions missing: {text_area}", file=sys.stderr)
                return 1

            bounds = slider.get("bounds") or [0.0, 0.0, 1.0, 1.0]
            click_x = bounds[0] + bounds[2] * 0.5
            click_y = bounds[1] + bounds[3] * 0.5
            for phase in ("press", "release"):
                agent.call(
                    "input.inject",
                    {
                        "event": {
                            "type": "pointer",
                            "phase": phase,
                            "x": click_x,
                            "y": click_y,
                            "button": "left",
                            "mods": 0,
                            "click_count": 1,
                            "double_click": False,
                        }
                    },
                )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == slider["id"]
                    and abs(node.get("numeric", {}).get("value", -1) - 50.0)
                    < 5.0
                    for node in value
                ),
                time.monotonic() + 5,
            )
            clicked_slider = next(
                node for node in nodes if node.get("id") == slider["id"]
            )
            if abs(clicked_slider.get("numeric", {}).get("value", -1) - 50.0) >= 5.0:
                print(f"injected pointer did not move slider: {clicked_slider}",
                      file=sys.stderr)
                return 1
            touch_x = bounds[0] + bounds[2] * 0.25
            for phase, serial, timestamp in (
                ("down", 5001, 5000),
                ("up", 5002, 5010),
            ):
                agent.call(
                    "input.inject",
                    {
                        "event": {
                            "type": "touch",
                            "phase": phase,
                            "id": 7,
                            "x": touch_x,
                            "y": click_y,
                            "serial": serial,
                            "time": timestamp,
                        }
                    },
                )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == slider["id"]
                    and abs(node.get("numeric", {}).get("value", -1) - 25.0)
                    < 8.0
                    for node in value
                ),
                time.monotonic() + 5,
            )
            touched_slider = next(
                node for node in nodes if node.get("id") == slider["id"]
            )
            if abs(touched_slider.get("numeric", {}).get("value", -1) - 25.0) >= 8.0:
                print(f"injected touch did not move slider: {touched_slider}",
                      file=sys.stderr)
                return 1

            agent.call(
                "act",
                {"node": slider["id"], "action": "focus"},
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == slider["id"]
                    and node.get("state", {}).get("focused") is True
                    for node in value
                ),
                time.monotonic() + 5,
            )
            if not any(
                node.get("id") == slider["id"]
                and node.get("state", {}).get("focused") is True
                for node in nodes
            ):
                print("focus action did not move Ui focus", file=sys.stderr)
                return 1

            agent.call(
                "act",
                {
                    "node": slider["id"],
                    "action": "set_value",
                    "args": {"value": 20},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == slider["id"]
                    and abs(node.get("numeric", {}).get("value", -1) - 20.0)
                    < 0.01
                    for node in value
                ),
                time.monotonic() + 5,
            )
            updated_slider = next(
                node for node in nodes if node.get("id") == slider["id"]
            )
            if updated_slider.get("actions") != ["focus", "set_value"]:
                print(f"slider action changed: {updated_slider}", file=sys.stderr)
                return 1

            # The preview's text starts with CJK text; 3 is a UTF-8 boundary.
            agent.call(
                "act",
                {
                    "node": text_area["id"],
                    "action": "set_text_selection",
                    "args": {"caret": 3, "anchor": 0},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and node.get("text", {}).get("caret") == 3
                    and node.get("text", {}).get("anchor") == 0
                    for node in value
                ),
                time.monotonic() + 5,
            )
            updated_text = next(
                node for node in nodes if node.get("id") == text_area["id"]
            )
            if updated_text.get("actions") != [
                "focus",
                "set_text_selection",
                "scroll",
                "set_text",
            ]:
                print(f"text area actions changed: {updated_text}", file=sys.stderr)
                return 1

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
                print(f"text area set_text did not replace value: "
                      f"{replaced_text}", file=sys.stderr)
                return 1

            agent.call(
                "act", {"node": text_area["id"], "action": "focus"}
            )
            agent.call(
                "input.inject",
                {"event": {"type": "text", "commit": " typed"}},
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == text_area["id"]
                    and (node.get("value") or "").endswith(" typed")
                    for node in value
                ),
                time.monotonic() + 5,
            )
            typed_text = next(
                node for node in nodes if node.get("id") == text_area["id"]
            )
            if not (typed_text.get("value") or "").endswith(" typed"):
                print(f"injected text did not edit preview: {typed_text}",
                      file=sys.stderr)
                return 1

            # World time drives the Ui clock through the 16ms host poll.
            pause_response = agent.call(
                "time.control", {"action": "pause"}
            )
            if pause_response["result"].get("paused") is not True:
                print(f"time.control pause failed: {pause_response}",
                      file=sys.stderr)
                return 1
            paused_time = pause_response["result"]["time"]
            time.sleep(0.15)
            paused_snapshot = agent.call("observe.snapshot")["result"]
            if paused_snapshot.get("time") != paused_time:
                print(f"World time advanced while paused: "
                      f"{paused_time} -> {paused_snapshot.get('time')}",
                      file=sys.stderr)
                return 1
            step_response = agent.call(
                "time.control", {"action": "step", "ms": 250}
            )
            stepped_time = step_response["result"]["time"]
            if abs(stepped_time - paused_time - 250.0) > 0.01:
                print(f"time.control step did not advance by 250ms: "
                      f"{paused_time} -> {stepped_time}", file=sys.stderr)
                return 1
            stepped_snapshot = agent.call("observe.snapshot")["result"]
            if stepped_snapshot.get("time") != stepped_time:
                print(f"World time did not stay stable after step: "
                      f"{stepped_time} -> {stepped_snapshot.get('time')}",
                      file=sys.stderr)
                return 1
            agent.call("time.control", {"action": "resume"})
            time.sleep(0.2)
            resumed_snapshot = agent.call("observe.snapshot")["result"]
            if resumed_snapshot.get("time", 0.0) <= stepped_time:
                print(f"World time did not advance after resume: "
                      f"{stepped_time} -> {resumed_snapshot.get('time')}",
                      file=sys.stderr)
                return 1

            agent.close()
            agent = None
            try:
                exit_code = process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                print("UI preview did not exit after --quit-after-ms", file=sys.stderr)
                return 1
            if exit_code != 0:
                print(f"UI preview exited with {exit_code}", file=sys.stderr)
                return 1
            if os.path.exists(socket_path):
                print("UI preview socket was not removed on exit", file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
        print("UI preview Agency acceptance test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
