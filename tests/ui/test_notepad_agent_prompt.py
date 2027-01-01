#!/usr/bin/env python3
"""Notepad per-connection approval: allow with a reduced capability set."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import time

_SOCK_BUFS: dict[int, bytes] = {}
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit.kwin_sandbox import ensure_isolated_atspi_display


def skip(reason: str) -> int:
    print(f"SKIP: {reason}")
    return 0


def descendants(node):
    result = []
    try:
        for index in range(node.get_child_count()):
            child = node.get_child_at_index(index)
            if child is not None:
                result.append(child)
                result.extend(descendants(child))
    except Exception:
        pass
    return result


def wait_for(app, predicate, timeout=8.0):
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        for node in descendants(app):
            if predicate(node):
                return node
        time.sleep(0.05)
    return None


def connect(path: str, deadline: float) -> socket.socket:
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


def read_message(sock: socket.socket) -> dict:
    buf = _SOCK_BUFS.get(id(sock), b"")
    sock.settimeout(5)
    while True:
        while b"\n" not in buf:
            chunk = sock.recv(4096)
            if not chunk:
                raise RuntimeError("request closed the connection")
            buf += chunk
        line, buf = buf.split(b"\n", 1)
        _SOCK_BUFS[id(sock)] = buf
        obj = json.loads(line.decode("utf-8"))
        if isinstance(obj, dict) and "method" in obj and "id" not in obj:
            continue
        return obj




def do_named_action(node, name: str) -> bool:
    if node is None:
        return False
    actions = [node.get_action_name(index)
               for index in range(node.get_n_actions())]
    if name not in actions:
        print(f"AT-SPI action {name!r} missing from {actions}",
              file=sys.stderr)
        return False
    return node.do_action(actions.index(name))


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_notepad_agent_prompt.py <notepad>", file=sys.stderr)
        return 2
    ensure_isolated_atspi_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        return skip("no Wayland session")

    uid = os.getuid()
    runtime = Path(os.environ.get("XDG_RUNTIME_DIR", f"/run/user/{uid}"))
    session_bus = os.environ.get("DBUS_SESSION_BUS_ADDRESS")
    if not session_bus:
        bus_socket = runtime / "bus"
        if not bus_socket.exists():
            return skip("no session bus")
        session_bus = f"unix:path={bus_socket}"

    try:
        import gi

        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi
    except Exception as error:
        return skip(f"Atspi/GI unavailable: {error}")

    with tempfile.TemporaryDirectory(prefix="libliui-notepad-prompt-") as directory:
        socket_path = os.path.join(directory, "agent.sock")
        config_home = os.path.join(directory, "config")
        env = os.environ.copy()
        env["XDG_RUNTIME_DIR"] = str(runtime)
        env["DBUS_SESSION_BUS_ADDRESS"] = session_bus
        env["XDG_CONFIG_HOME"] = config_home
        os.environ["XDG_RUNTIME_DIR"] = str(runtime)
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = session_bus
        os.environ["XDG_CONFIG_HOME"] = config_home
        process = subprocess.Popen(
            [
                sys.argv[1],
                "--atspi",
                "--agency",
                socket_path,
                "--agency-auth",
                "ask",
                "--quit-after-ms",
                "20000",
            ],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            try:
                Atspi.init()
                desktop = Atspi.get_desktop(0)
            except Exception as error:
                return skip(f"AT-SPI desktop unavailable: {error}")
            app = None
            deadline = time.monotonic() + 8.0
            while time.monotonic() < deadline:
                for index in range(desktop.get_child_count()):
                    child = desktop.get_child_at_index(index)
                    if (
                        child is not None
                        and (child.get_name() or "") == "libliui notepad"
                        and child.get_process_id() == process.pid
                    ):
                        app = child
                        break
                if app is not None:
                    break
                if process.poll() is not None:
                    print("Notepad exited before registering AT-SPI", file=sys.stderr)
                    return 1
                time.sleep(0.05)
            if app is None:
                print("AT-SPI Notepad application was not registered", file=sys.stderr)
                return 1
            window = wait_for(
                app,
                lambda node: (node.get_name() or "") == "Notepad",
            )
            if window is None:
                print("Notepad AT-SPI window missing", file=sys.stderr)
                return 1

            sock = connect(socket_path, time.monotonic() + 5)
            try:
                sock.sendall(
                    (
                        json.dumps(
                            {
                                "jsonrpc": "2.0",
                                "id": 1,
                                "method": "session.hello",
                                "params": {
                                    "protocol": "libliui-agency/0.3",
                                    "profile": "agent",
                                    "capabilities": ["observe", "act"],
                                },
                            }
                        )
                        + "\n"
                    ).encode("utf-8")
                )
                heading = wait_for(
                    app,
                    lambda node: (node.get_name() or "") == "待授权 Agent 请求",
                )
                if heading is None:
                    print("per-connection approval prompt did not appear", file=sys.stderr)
                    return 1
                act_switch = wait_for(
                    app,
                    lambda node: (node.get_description() or "") == "允许 act 能力"
                    and (node.get_role_name() or "")
                    in ("toggle button", "switch", "check box"),
                )
                if act_switch is None or not do_named_action(act_switch, "toggle"):
                    print("notepad capability reduction switch failed", file=sys.stderr)
                    return 1
                allow = wait_for(
                    app,
                    lambda node: (node.get_name() or "") == "允许"
                    and node.get_role_name() == "button",
                )
                if allow is None or not do_named_action(allow, "click"):
                    print("notepad approval Allow action failed", file=sys.stderr)
                    return 1
                response = read_message(sock)
                capabilities = response.get("result", {}).get("capabilities")
                if capabilities != ["observe"]:
                    print(
                        f"reduced grant did not take effect: {response}",
                        file=sys.stderr,
                    )
                    return 1
            finally:
                sock.close()
            print("Notepad per-connection approval test passed")
            return 0
        finally:
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
