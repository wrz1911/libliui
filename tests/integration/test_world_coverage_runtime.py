#!/usr/bin/env python3
"""Runtime World projection coverage acceptance.

Starts the real reference applications, connects through Agency, and checks
the declared capabilities, commands, required semantic nodes, input path,
bounds, render.snapshot artifact and blob.read.  The expectations live in
docs/WORLD-COVERAGE.json under each app's "runtime" object.
"""
from __future__ import annotations

import argparse
import base64
import json
import os
import socket
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--coverage", type=Path, required=True)
    parser.add_argument("--notepad")
    parser.add_argument("--preview")
    parser.add_argument("--qimen")
    parser.add_argument("--canvas")
    return parser.parse_args()


def connect_with_retry(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(5)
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
        req_id = self.next_id
        request = {"jsonrpc": "2.0", "id": req_id, "method": method}
        self.next_id += 1
        if params is not None:
            request["params"] = params
        self.sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
        deadline = time.monotonic() + 10.0
        while time.monotonic() < deadline:
            line = self.stream.readline()
            if not line:
                raise RuntimeError("Agency connection closed")
            response = json.loads(line)
            if response.get("id") != req_id:
                continue  # Skip LAP push notifications until our response arrives
            if "error" in response:
                raise RuntimeError(f"{method} failed: {response}")
            return response
        raise TimeoutError(f"{method} timed out waiting for response")

    def snapshot(self) -> list[dict]:
        return self.call("observe.snapshot")["result"]["nodes"]

    def close(self) -> None:
        self.stream.close()
        self.sock.close()


def node_matches(node: dict, spec: dict) -> bool:
    for key in ("id", "role", "name"):
        if key in spec and node.get(key) != spec[key]:
            return False
    wanted_actions = set(spec.get("actions", []))
    if wanted_actions and not wanted_actions <= set(node.get("actions", [])):
        return False
    return True


def wait_for_nodes(agent: Agent, specs: list[dict], deadline: float) -> list[dict]:
    while time.monotonic() < deadline:
        nodes = agent.snapshot()
        if all(any(node_matches(node, spec) for node in nodes) for spec in specs):
            return nodes
        time.sleep(0.05)
    raise TimeoutError(f"required World nodes did not appear: {specs}")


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
        width = int(result.get("width", 0))
        height = int(result.get("height", 0))
        total = int(artifact.get("size", 0))
        if width > 0 and height > 0 and total == width * height * 4 and part and int(chunk.get("size", 0)) == len(part):
            return result
        last_error = RuntimeError(f"artifact/blob mismatch: {result} {chunk}")
        time.sleep(0.05)
    raise TimeoutError(f"render artifact did not complete: {last_error}")


apps = {
    "notepad": ("notepad", "app_name"),
    "ui-preview": ("preview", "app_name"),
    "qimen": ("qimen", "app_name"),
    "canvas-acceptance": ("canvas", "app_name"),
}


def launch(name: str, binary: str, socket_path: str, directory: Path) -> tuple[list[str], dict, str]:
    args = [binary, "--agency", socket_path, "--quit-after-ms", "20000"]
    env = os.environ.copy()
    output = ""
    if name == "notepad":
        args += ["--agency-auth", "auto"]
    if name == "canvas-acceptance":
        args.insert(1, "--require-wayland")
        output = str(directory / "coverage.ppm")
        args += ["--output", output]
    return args, env, output


def check_app(app: dict, binary: str) -> None:
    runtime = app.get("runtime")
    if not isinstance(runtime, dict):
        raise RuntimeError(f"{app['id']}: missing runtime expectations")
    with tempfile.TemporaryDirectory(prefix=f"libliui-world-{app['id']}-") as raw_directory:
        directory = Path(raw_directory)
        socket_path = str(directory / "agency.sock")
        args, env, _ = launch(app["id"], binary, socket_path, directory)
        process = subprocess.Popen(
            args,
            cwd=directory,
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        agent = None
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 10)
            agent = Agent(sock)
            hello = agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.3", "profile": "agent"},
            )["result"]
            if hello["app"]["name"] != runtime["app_name"]:
                raise RuntimeError(f"unexpected app name: {hello['app']}")
            if set(hello["capabilities"]) != set(runtime["capabilities"]):
                raise RuntimeError(
                    f"capability drift: {hello['capabilities']} != {runtime['capabilities']}"
                )
            describe = agent.call("describe")["result"]
            commands = [command.get("name") for command in describe.get("commands", [])]
            if sorted(commands) != sorted(app.get("commands", [])):
                raise RuntimeError(
                    f"command drift: {commands} != {app.get('commands', [])}"
                )
            if "render" in runtime["capabilities"]:
                methods = {
                    m.get("name") if isinstance(m, dict) else m
                    for m in describe.get("methods", [])
                }
                for method in ("render.snapshot", "blob.read"):
                    if method not in methods:
                        raise RuntimeError(f"render method missing: {method}")

            specs = runtime.get("required_nodes", [])
            wait_for_nodes(agent, specs, time.monotonic() + 10)

            if "render" in runtime["capabilities"]:
                wait_for_render_artifact(agent, time.monotonic() + 10)
            if "input" in runtime["capabilities"]:
                agent.call(
                    "input.inject",
                    {"event": {"type": "pointer", "phase": "move", "x": 1.0, "y": 1.0}},
                )
            if "time" in runtime["capabilities"]:
                paused = agent.call(
                    "time.control", {"action": "pause"}
                )["result"]
                if paused.get("paused") is not True:
                    raise RuntimeError(f"time.control pause failed: {paused}")
                resumed = agent.call(
                    "time.control", {"action": "resume"}
                )["result"]
                if resumed.get("paused") is not False:
                    raise RuntimeError(f"time.control resume failed: {resumed}")
            print(f"world coverage: {app['id']} ok")
        except Exception as error:
            stderr = ""
            if process.poll() is not None and process.stderr is not None:
                stderr = process.stderr.read()[-4000:]
            raise RuntimeError(f"{app['id']} failed: {error}\n{stderr}") from error
        finally:
            if agent is not None:
                agent.close()
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


def main() -> int:
    args = parse_args()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    manifest = json.loads(args.coverage.read_text(encoding="utf-8"))
    by_id = {app["id"]: app for app in manifest["apps"]}
    paths = {
        "notepad": args.notepad,
        "ui-preview": args.preview,
        "qimen": args.qimen,
        "canvas-acceptance": args.canvas,
    }
    ran = 0
    failures = 0
    for app_id, binary in paths.items():
        if not binary:
            continue
        ran += 1
        try:
            check_app(by_id[app_id], binary)
        except Exception as error:
            failures += 1
            print(f"world coverage: {app_id} FAILED: {error}", file=sys.stderr)
    if ran == 0:
        print("SKIP: no reference applications provided")
        return 0
    if failures:
        return 1
    print(f"runtime world coverage passed: {ran} apps")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
