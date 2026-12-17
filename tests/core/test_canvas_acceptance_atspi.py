#!/usr/bin/env python3
"""Verify Canvas semantic objects are projected through the World to AT-SPI."""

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
        print("usage: test_canvas_acceptance_atspi.py <acceptance>",
              file=sys.stderr)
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
        [sys.argv[1], "--atspi", "--quit-after-ms", "4000"],
        env=env,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    try:
        Atspi.init()
        desktop = Atspi.get_desktop(0)
        app = None
        deadline = time.monotonic() + 8.0
        while time.monotonic() < deadline:
            for index in range(desktop.get_child_count()):
                child = desktop.get_child_at_index(index)
                if child is not None and (child.get_name() or "") == "libliui canvas acceptance":
                    app = child
                    break
            if app is not None:
                break
            if process.poll() is not None:
                print("canvas acceptance exited before registering AT-SPI",
                      file=sys.stderr)
                return 1
            time.sleep(0.05)
        if app is None:
            print("AT-SPI canvas acceptance application was not registered",
                  file=sys.stderr)
            return 1

        slider = wait_for(
            app,
            lambda node: (node.get_name() or "") == "Blur sample"
            and node.get_role_name() == "slider" and node.is_value(),
        )
        if slider is None:
            print("Canvas semantic object missing from AT-SPI tree",
                  file=sys.stderr)
            return 1
        try:
            minimum = slider.get_minimum_value()
            maximum = slider.get_maximum_value()
            current = slider.get_current_value()
        except Exception as error:
            print(f"Canvas AT-SPI value query failed: {error}", file=sys.stderr)
            return 1
        if abs(minimum) > 0.01 or abs(maximum - 16.0) > 0.01 or abs(current - 6.0) > 0.01:
            print(f"Canvas AT-SPI slider range wrong: {minimum}/{maximum}/{current}",
                  file=sys.stderr)
            return 1

        if not slider.set_current_value(12.0):
            print("Canvas AT-SPI Value write was rejected", file=sys.stderr)
            return 1
        try:
            exit_code = process.wait(timeout=4)
        except subprocess.TimeoutExpired:
            print("Canvas AT-SPI Value did not trigger capture", file=sys.stderr)
            return 1
        stdout = process.stdout.read() if process.stdout else ""
        if "Canvas AT-SPI action applied and captured" not in stdout:
            print(f"Canvas AT-SPI action was not applied: {stdout}",
                  file=sys.stderr)
            return 1
        if exit_code != 0:
            print(f"canvas acceptance exited with {exit_code}", file=sys.stderr)
            return 1
        print("Canvas AT-SPI World action projection test passed")
        return 0
    finally:
        if process.poll() is None:
            process.kill()
            process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
