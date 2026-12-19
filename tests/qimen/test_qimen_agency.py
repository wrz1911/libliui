#!/usr/bin/env python3
"""External Agent acceptance for the optional Qimen native slice."""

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
        return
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
            last_error = RuntimeError(f"render.snapshot returned no PNG: {result}")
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


def wait_for(nodes_fn, predicate, deadline):
    while time.monotonic() < deadline:
        nodes = nodes_fn()
        if predicate(nodes):
            return nodes
        time.sleep(0.05)
    raise TimeoutError("expected Qimen state did not appear")


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_qimen_agency.py <qimen>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    with tempfile.TemporaryDirectory(prefix="libliui-qimen-agency-") as directory:
        socket_path = os.path.join(directory, "qimen.sock")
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
            sock = connect_with_retry(socket_path, time.monotonic() + 8)
            agent = Agent(sock)
            hello = agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.1", "profile": "agent"},
            )
            if hello["result"]["app"]["name"] != "libliui Qimen":
                print(f"unexpected app: {hello}", file=sys.stderr)
                return 1
            if hello["result"]["capabilities"] != ["observe", "act", "input", "command", "time", "render"]:
                print(f"unexpected grant: {hello}", file=sys.stderr)
                return 1

            wait_for_render_artifact(agent, time.monotonic() + 8)
            wait_for_render_png(agent, time.monotonic() + 8)

            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "slider"
                    and node.get("name") == "主分栏"
                    for node in value
                ),
                time.monotonic() + 8,
            )
            year = next(
                (
                    node
                    for node in nodes
                    if node.get("role") == "text_field"
                    and node.get("name") == "年"
                ),
                None,
            )
            if year is None or year.get("actions") != ["focus", "set_text"]:
                print(f"Qimen year text field missing: {year}", file=sys.stderr)
                return 1
            agent.call(
                "act", {"node": year["id"], "action": "focus"}
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == year["id"]
                    and node.get("state", {}).get("focused")
                    for node in value
                ),
                time.monotonic() + 8,
            )
            agent.call(
                "act",
                {
                    "node": year["id"],
                    "action": "set_text",
                    "args": {"text": "2031"},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == year["id"]
                    and node.get("value") == "2031"
                    for node in value
                ),
                time.monotonic() + 8,
            )
            updated_year = next(
                node for node in nodes if node.get("id") == year["id"]
            )
            if updated_year.get("value") != "2031":
                print(f"Qimen set_text did not update year: {updated_year}",
                      file=sys.stderr)
                return 1

            manifest = agent.call("describe")["result"]
            command_names = {
                command.get("name")
                for command in manifest.get("commands", [])
            }
            if not {"time.shift", "history.save"} <= command_names:
                print(f"Qimen commands missing: {manifest}", file=sys.stderr)
                return 1
            shift_response = agent.call(
                "command", {"name": "time.shift", "args": {"hours": 1}}
            )
            if shift_response.get("result", {}).get("result", {}).get("hour") != 1:
                print(f"time.shift failed: {shift_response}", file=sys.stderr)
                return 1

            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "key",
                        "phase": "press",
                        "key": "h",
                    }
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("role") == "button"
                    and node.get("name") == "导出"
                    for node in value
                ),
                time.monotonic() + 8,
            )
            agent.call(
                "input.inject",
                {
                    "event": {
                        "type": "key",
                        "phase": "press",
                        "key": "h",
                    }
                },
            )

            slider = next(
                node
                for node in nodes
                if node.get("role") == "slider"
                and node.get("name") == "主分栏"
            )
            if slider.get("actions") != ["focus", "set_value"]:
                print(f"slider actions missing: {slider}", file=sys.stderr)
                return 1
            initial_ratio = slider.get("numeric", {}).get("value", -1)
            slider_bounds = slider.get("bounds") or [0.0, 0.0, 1.0, 1.0]
            touch_x = slider_bounds[0] + slider_bounds[2] * 0.5
            touch_y = slider_bounds[1] + slider_bounds[3] * 0.5
            for phase, x, serial, timestamp in (
                ("down", touch_x, 8001, 8000),
                ("move", touch_x + 80, 8002, 8010),
                ("up", touch_x + 80, 8003, 8020),
            ):
                agent.call(
                    "input.inject",
                    {
                        "event": {
                            "type": "touch",
                            "phase": phase,
                            "id": 14,
                            "x": x,
                            "y": touch_y,
                            "serial": serial,
                            "time": timestamp,
                        }
                    },
                )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == slider["id"]
                    and node.get("numeric", {}).get("value", -1)
                    > initial_ratio + 0.05
                    for node in value
                ),
                time.monotonic() + 8,
            )
            touched_slider = next(
                node for node in nodes if node.get("id") == slider["id"]
            )
            if (
                touched_slider.get("numeric", {}).get("value", -1)
                <= initial_ratio + 0.05
            ):
                print(f"touch did not move Qimen slider: {touched_slider}",
                      file=sys.stderr)
                return 1
            agent.call(
                "act",
                {
                    "node": slider["id"],
                    "action": "set_value",
                    "args": {"value": 0.5},
                },
            )
            nodes = wait_for(
                agent.snapshot,
                lambda value: any(
                    node.get("id") == slider["id"]
                    and abs(node.get("numeric", {}).get("value", -1) - 0.5)
                    < 0.01
                    for node in value
                ),
                time.monotonic() + 8,
            )
            updated = next(
                node for node in nodes if node.get("id") == slider["id"]
            )
            if updated.get("actions") != ["focus", "set_value"]:
                print(f"slider action changed: {updated}", file=sys.stderr)
                return 1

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
                print("Qimen did not exit after --quit-after-ms", file=sys.stderr)
                return 1
            if exit_code != 0:
                print(f"Qimen exited with {exit_code}", file=sys.stderr)
                return 1
            if os.path.exists(socket_path):
                print("Qimen socket was not removed on exit", file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
        print("Qimen Agency acceptance test passed")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
