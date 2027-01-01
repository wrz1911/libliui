#!/usr/bin/env python3
"""Notepad remembers the Agent protocol switches after an explicit opt-in."""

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
        try:
            for node in descendants(app):
                if predicate(node):
                    return node
        except Exception:
            return None
        time.sleep(0.05)
    return None


def wait_app(process, desktop, Atspi):
    deadline = time.monotonic() + 8.0
    while time.monotonic() < deadline:
        for index in range(desktop.get_child_count()):
            child = desktop.get_child_at_index(index)
            if (
                child is not None
                and (child.get_name() or "") == "libliui notepad"
                and child.get_process_id() == process.pid
            ):
                return child
        if process.poll() is not None:
            return None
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


def hello(sock: socket.socket) -> dict:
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
    buf = _SOCK_BUFS.get(id(sock), b"")
    sock.settimeout(5)
    while True:
        while b"\n" not in buf:
            chunk = sock.recv(4096)
            if not chunk:
                raise RuntimeError("hello closed the connection")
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
        print("usage: test_notepad_agent_persistence.py <notepad>", file=sys.stderr)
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

    with tempfile.TemporaryDirectory(prefix="libliui-notepad-persist-") as directory:
        config_home = os.path.join(directory, "config")
        env = os.environ.copy()
        env["XDG_RUNTIME_DIR"] = str(runtime)
        env["DBUS_SESSION_BUS_ADDRESS"] = session_bus
        env["XDG_CONFIG_HOME"] = config_home
        os.environ["XDG_RUNTIME_DIR"] = str(runtime)
        os.environ["DBUS_SESSION_BUS_ADDRESS"] = session_bus
        os.environ["XDG_CONFIG_HOME"] = config_home

        first_socket = os.path.join(directory, "first.sock")
        first = subprocess.Popen(
            [
                sys.argv[1],
                "--atspi",
                "--agency",
                first_socket,
                "--quit-after-ms",
                "15000",
            ],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            try:
                Atspi.init()
                session_bus_object = Atspi.get_desktop(0)
            except Exception as error:
                return skip(f"AT-SPI desktop unavailable: {error}")
            app = wait_app(first, session_bus_object, Atspi)
            if app is None:
                print("first Notepad instance did not register", file=sys.stderr)
                return 1
            window = wait_for(
                app,
                lambda node: (node.get_name() or "") == "Notepad",
            )
            view = wait_for(
                window or app,
                lambda node: (node.get_name() or "") == "查看"
                and node.get_role_name() == "button",
            )
            if view is None or not do_named_action(view, "click"):
                print("notepad View action failed", file=sys.stderr)
                return 1
            settings = wait_for(
                app,
                lambda node: (node.get_name() or "") == "设置..."
                and node.get_role_name() in ("menu item", "menu_item"),
            )
            if settings is None or not do_named_action(settings, "click"):
                print("notepad Settings action failed", file=sys.stderr)
                return 1
            auto_allow = wait_for(
                app,
                lambda node: (node.get_name() or "") == "自动允许"
                and (node.get_role_name() or "")
                in ("radio button", "radio_button"),
            )
            if auto_allow is None or not do_named_action(auto_allow, "click"):
                print("notepad granularity action failed", file=sys.stderr)
                return 1
            remember = wait_for(
                app,
                lambda node: "记住这些开关" in (node.get_description() or "")
                and (node.get_role_name() or "")
                in ("toggle button", "switch", "check box"),
            )
            if remember is None or not do_named_action(remember, "toggle"):
                print("notepad remember switch failed", file=sys.stderr)
                return 1
            config_path = Path(config_home) / "libliui" / "notepad-agent-protocol.conf"
            deadline = time.monotonic() + 3.0
            while time.monotonic() < deadline and not config_path.exists():
                time.sleep(0.05)
            if not config_path.exists():
                print("persisted Notepad config was not written", file=sys.stderr)
                return 1
            text = config_path.read_text(encoding="utf-8")
            if "remember=1" not in text or "enabled=1" not in text:
                print(f"persisted config has unexpected content: {text}", file=sys.stderr)
                return 1
        finally:
            if first.poll() is None:
                first.terminate()
                try:
                    first.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    first.kill()
                    first.wait(timeout=5)

        second_socket = os.path.join(directory, "second.sock")
        second = subprocess.Popen(
            [
                sys.argv[1],
                "--atspi",
                "--agency",
                second_socket,
                "--quit-after-ms",
                "15000",
            ],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            app = wait_app(second, session_bus_object, Atspi)
            if app is None:
                print("second Notepad instance did not register", file=sys.stderr)
                return 1
            sock = connect(second_socket, time.monotonic() + 5)
            try:
                response = hello(sock)
            finally:
                sock.close()
            result = response.get("result", {})
            if result.get("capabilities") != ["observe", "act"]:
                print(
                    f"persisted grant was not restored: {response}",
                    file=sys.stderr,
                )
                return 1
            print("Notepad Agent protocol persistence test passed")
            return 0
        finally:
            if second.poll() is None:
                second.terminate()
                try:
                    second.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    second.kill()
                    second.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
