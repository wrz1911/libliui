#!/usr/bin/env python3
"""Real Jing --atspi acceptance through the Agency World projection."""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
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
            try:
                if predicate(node):
                    return node
            except Exception:
                pass
        time.sleep(0.05)
    return None


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_atspi.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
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

    with tempfile.TemporaryDirectory(prefix="libliui-jing-atspi-") as directory:
        env["JING_STATE_DIR"] = os.path.join(directory, "state")
        env["JING_DESKTOP_NOTIFY"] = "0"
        env["JING_WORKSPACE"] = os.path.join(directory, "workspace")
        env["JING_MODEL"] = "fake-model"
        process = subprocess.Popen(
            [sys.argv[1], "--atspi", "--quit-after-ms", "8000"],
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
                    if child is not None and (
                        child.get_name() or ""
                    ) == "libliui jing":
                        app = child
                        break
                if app is not None:
                    break
                if process.poll() is not None:
                    print(
                        "Jing exited before registering AT-SPI: "
                        + (process.stderr.read() if process.stderr else ""),
                        file=sys.stderr,
                    )
                    return 1
                time.sleep(0.05)
            if app is None:
                print(
                    "AT-SPI Jing application was not registered",
                    file=sys.stderr,
                )
                return 1

            settings_button = wait_for(
                app,
                lambda node: (node.get_name() or "") == "设置"
                and node.get_role_name() == "button",
            )
            if settings_button is None:
                print("Jing AT-SPI settings button missing", file=sys.stderr)
                return 1
            if not settings_button.do_action(0):
                print("Jing AT-SPI settings action failed", file=sys.stderr)
                return 1

            panel = wait_for(
                app,
                lambda node: (node.get_name() or "") == "设置"
                and node.get_role_name() == "dialog",
            )
            if panel is None:
                print("Jing AT-SPI settings panel missing", file=sys.stderr)
                return 1
            workspace_tab = wait_for(
                app,
                lambda node: (node.get_name() or "") == "工作区"
                and node.get_role_name() == "page tab",
            )
            if workspace_tab is None:
                print("Jing AT-SPI settings tab missing", file=sys.stderr)
                return 1
            if not workspace_tab.do_action(0):
                print("Jing AT-SPI settings tab action failed", file=sys.stderr)
                return 1
            deadline = time.monotonic() + 5.0
            selected = False
            while time.monotonic() < deadline:
                try:
                    if workspace_tab.get_state_set().contains(
                        Atspi.StateType.SELECTED
                    ):
                        selected = True
                        break
                except Exception:
                    break
                time.sleep(0.05)
            if not selected:
                print(
                    "Jing AT-SPI settings tab did not select",
                    file=sys.stderr,
                )
                return 1

            session_group = wait_for(
                app,
                lambda node: (node.get_name() or "") == "会话"
                and node.get_role_name() == "grouping",
            )
            if session_group is None:
                print("Jing AT-SPI session group missing", file=sys.stderr)
                return 1

            try:
                exit_code = process.wait(timeout=10)
            except subprocess.TimeoutExpired:
                print(
                    "Jing did not exit after --quit-after-ms",
                    file=sys.stderr,
                )
                return 1
            if exit_code != 0:
                print(f"Jing exited with {exit_code}", file=sys.stderr)
                return 1
            print("Jing AT-SPI World projection test passed")
            return 0
        finally:
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
