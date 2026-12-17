#!/usr/bin/env python3
"""Real Qimen AT-SPI acceptance through the shared Agency World projection."""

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


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_qimen_atspi.py <qimen>", file=sys.stderr)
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
        [sys.argv[1], "--quit-after-ms", "6000"],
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
                if child is not None and (child.get_name() or "") == "libliui qimen":
                    app = child
                    break
            if app is not None:
                break
            if process.poll() is not None:
                print("Qimen exited before registering AT-SPI", file=sys.stderr)
                return 1
            time.sleep(0.05)
        if app is None:
            print("AT-SPI Qimen application was not registered", file=sys.stderr)
            return 1

        slider = wait_for(
            app,
            lambda node: (node.get_name() or "") == "主分栏"
            and node.get_role_name() == "slider",
        )
        if slider is None:
            print("Qimen AT-SPI main split slider missing", file=sys.stderr)
            return 1
        if not slider.set_current_value(0.5):
            print("Qimen AT-SPI slider value write was rejected", file=sys.stderr)
            return 1

        updated = False
        deadline = time.monotonic() + 5.0
        while time.monotonic() < deadline:
            try:
                if abs(slider.get_current_value() - 0.5) < 0.01:
                    updated = True
                    break
            except Exception:
                break
            time.sleep(0.05)
        if not updated:
            print("Qimen AT-SPI slider value was not updated", file=sys.stderr)
            return 1

        try:
            exit_code = process.wait(timeout=8)
        except subprocess.TimeoutExpired:
            print("Qimen did not exit after --quit-after-ms", file=sys.stderr)
            return 1
        if exit_code != 0:
            print(f"Qimen exited with {exit_code}", file=sys.stderr)
            return 1
        print("Qimen AT-SPI World projection test passed")
        return 0
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
