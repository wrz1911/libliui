#!/usr/bin/env python3
"""Notepad runtime Agent protocol: switch off denies, switch on authorizes."""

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


def request(sock: socket.socket, request_id: int, method: str,
            params: dict | None = None) -> dict:
    payload = {"jsonrpc": "2.0", "id": request_id, "method": method}
    if params is not None:
        payload["params"] = params
    sock.sendall((json.dumps(payload) + "\n").encode("utf-8"))
    return read_message(sock)


def hello(sock: socket.socket) -> dict:
    return request(
        sock,
        1,
        "session.hello",
        {
            "protocol": "libliui-agency/0.3",
            "profile": "agent",
            "capabilities": ["observe", "act"],
        },
    )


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
        print("usage: test_notepad_agent_protocol.py <notepad>", file=sys.stderr)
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

    env = os.environ.copy()
    env["XDG_RUNTIME_DIR"] = str(runtime)
    env["DBUS_SESSION_BUS_ADDRESS"] = session_bus
    os.environ["XDG_RUNTIME_DIR"] = str(runtime)
    os.environ["DBUS_SESSION_BUS_ADDRESS"] = session_bus
    try:
        import gi

        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi
    except Exception as error:
        return skip(f"Atspi/GI unavailable: {error}")

    with tempfile.TemporaryDirectory(prefix="libliui-notepad-agent-") as directory:
        socket_path = os.path.join(directory, "agent.sock")
        env["XDG_CONFIG_HOME"] = os.path.join(directory, "config")
        process = subprocess.Popen(
            [
                sys.argv[1],
                "--atspi",
                "--agency",
                socket_path,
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

            denied_sock = connect(socket_path, time.monotonic() + 5)
            try:
                denied = hello(denied_sock)
            finally:
                denied_sock.close()
            if denied.get("error", {}).get("code") != -32001:
                print(f"switch-off hello was not denied: {denied}", file=sys.stderr)
                return 1

            view_button = wait_for(
                window,
                lambda node: (node.get_name() or "") == "查看"
                and node.get_role_name() == "button",
            )
            if view_button is None or not do_named_action(view_button, "click"):
                print("Notepad AT-SPI View menu action failed", file=sys.stderr)
                return 1
            settings = wait_for(
                app,
                lambda node: (node.get_name() or "") == "设置..."
                and node.get_role_name() in ("menu item", "menu_item"),
            )
            if settings is None or not do_named_action(settings, "click"):
                print("Notepad AT-SPI Settings action failed", file=sys.stderr)
                return 1
            auto_allow = wait_for(
                app,
                lambda node: (node.get_name() or "") == "自动允许"
                and (node.get_role_name() or "")
                in ("radio button", "radio_button"),
            )
            if auto_allow is None or not do_named_action(auto_allow, "click"):
                print("Notepad Agent protocol granularity action failed", file=sys.stderr)
                return 1

            allowed_sock = connect(socket_path, time.monotonic() + 5)
            try:
                allowed = hello(allowed_sock)
                result = allowed.get("result", {})
                if result.get("capabilities") != ["observe", "act"]:
                    print(
                        f"switch-on hello did not return requested capabilities: {allowed}",
                        file=sys.stderr,
                    )
                    return 1
                snapshot = request(allowed_sock, 2, "observe.snapshot")
                snapshot_nodes = snapshot.get("result", {}).get("nodes", [])
                for node in snapshot_nodes:
                    text = " ".join(
                        str(node.get(field, ""))
                        for field in ("name", "description")
                    )
                    if (
                        "Agent 协议授权" in text
                        or "自动允许：直接批准" in text
                        or "逐连接：每个请求" in text
                    ):
                        print(
                            "Agent observed a host-only consent node: "
                            f"{node}",
                            file=sys.stderr,
                        )
                        return 1
                row = wait_for(
                    app,
                    lambda node: "PID " in (node.get_name() or "")
                    and "observe" in (node.get_name() or ""),
                )
                if row is None:
                    print(
                        "Agent session missing from Notepad settings list",
                        file=sys.stderr,
                    )
                    return 1
                disconnect = wait_for(
                    app,
                    lambda node: (node.get_name() or "") == "断开"
                    and node.get_role_name() == "button",
                )
                if disconnect is None or not do_named_action(disconnect, "click"):
                    print(
                        "Notepad per-client disconnect action failed",
                        file=sys.stderr,
                    )
                    return 1
                try:
                    closed = allowed_sock.recv(1)
                except socket.timeout:
                    print(
                        "individually disconnected Agent session stayed open",
                        file=sys.stderr,
                    )
                    return 1
                if closed != b"":
                    print(
                        f"individually disconnected session did not close cleanly: {closed!r}",
                        file=sys.stderr,
                    )
                    return 1
            finally:
                allowed_sock.close()

            second_sock = connect(socket_path, time.monotonic() + 5)
            try:
                second = hello(second_sock)
                if second.get("result", {}).get("capabilities") != ["observe", "act"]:
                    print(
                        f"second switch-on hello failed: {second}",
                        file=sys.stderr,
                    )
                    return 1
                close_mode = wait_for(
                    app,
                    lambda node: (node.get_name() or "") == "关闭"
                    and (node.get_role_name() or "")
                    in ("radio button", "radio_button"),
                )
                if close_mode is None or not do_named_action(close_mode, "click"):
                    print(
                        "Notepad Agent protocol switch-off action failed",
                        file=sys.stderr,
                    )
                    return 1
                try:
                    closed = second_sock.recv(1)
                except socket.timeout:
                    print(
                        "existing Agent session survived switch-off",
                        file=sys.stderr,
                    )
                    return 1
                if closed != b"":
                    print(
                        f"existing Agent session did not close cleanly: {closed!r}",
                        file=sys.stderr,
                    )
                    return 1
            finally:
                second_sock.close()
            print("Notepad Agent protocol switch test passed")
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
