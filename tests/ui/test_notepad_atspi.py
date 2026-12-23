#!/usr/bin/env python3
"""Real Notepad --atspi acceptance through the Agency World projection."""

from __future__ import annotations

import os
import subprocess
import sys
import time
from pathlib import Path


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
        print("usage: test_notepad_atspi.py <notepad>", file=sys.stderr)
        return 2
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
    if not (runtime / "at-spi" / "bus_0").exists():
        return skip("no accessibility bus")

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

    process = subprocess.Popen(
        [sys.argv[1], "--atspi", "--quit-after-ms", "6000"],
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
                if child is not None and (child.get_name() or "") == "libliui notepad":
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
        help_button = wait_for(
            window or app,
            lambda node: (node.get_name() or "") == "帮助"
            and node.get_role_name() == "button",
        )
        if window is None or help_button is None:
            print("Notepad AT-SPI window/help button missing", file=sys.stderr)
            return 1
        if not do_named_action(help_button, "click"):
            print("Notepad AT-SPI help action was rejected", file=sys.stderr)
            return 1

        about = wait_for(
            app,
            lambda node: (node.get_name() or "") == "关于 Notepad"
            and node.get_role_name() in ("menu item", "menu_item"),
        )
        if about is None or not do_named_action(about, "click"):
            print("Notepad AT-SPI About action failed", file=sys.stderr)
            return 1
        dialog = wait_for(
            app,
            lambda node: (node.get_name() or "") == "关于 Notepad"
            and node.get_role_name() == "dialog",
        )
        if dialog is None:
            print("Notepad AT-SPI About dialog did not appear", file=sys.stderr)
            return 1

        try:
            exit_code = process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            print("Notepad did not exit after --quit-after-ms", file=sys.stderr)
            return 1
        if exit_code != 0:
            print(f"Notepad exited with {exit_code}", file=sys.stderr)
            return 1
        print("Notepad AT-SPI World projection test passed")
        return 0
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
