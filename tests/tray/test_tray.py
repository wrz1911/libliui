#!/usr/bin/env python3
"""Mock StatusNotifierWatcher and host for libliui_tray."""

from __future__ import annotations

import subprocess
import sys
import time

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib


def get_labels(connection, service: str) -> list[str]:
    layout = connection.call_sync(
        service, "/Menu", "com.canonical.dbusmenu", "GetLayout",
        GLib.Variant("(iias)", (0, 1, [])), None,
        Gio.DBusCallFlags.NONE, -1, None,
    ).unpack()[1]
    try:
        return [child[1].get("label") for child in layout[2]]
    except Exception:
        return []


def click(connection, service: str, item_node: int) -> None:
    connection.call_sync(
        service, "/Menu", "com.canonical.dbusmenu", "Event",
        GLib.Variant(
            "(isvu)", (item_node, "clicked", GLib.Variant("i", 0), 0)
        ),
        None, Gio.DBusCallFlags.NONE, -1, None,
    )


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_tray.py <tray-test-binary>", file=sys.stderr)
        return 2
    connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    node = Gio.DBusNodeInfo.new_for_xml(
        """
        <node>
          <interface name="org.kde.StatusNotifierWatcher">
            <method name="RegisterStatusNotifierItem">
              <arg type="s" direction="in"/>
            </method>
          </interface>
        </node>
        """
    )
    interface = node.lookup_interface("org.kde.StatusNotifierWatcher")
    state = {
        "service": None,
        "phase": "initial",
        "labels_initial": None,
        "labels_updated": None,
        "layout_updated": 0,
        "error": None,
    }

    def on_registration(_connection, _sender, _path, _interface,
                        _method, parameters, invocation):
        service = parameters.unpack()[0]
        state["service"] = service.split("/")[0]
        invocation.return_value(None)

    connection.register_object(
        "/StatusNotifierWatcher", interface, on_registration, None, None
    )
    connection.call_sync(
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "RequestName",
        GLib.Variant("(su)", ("org.kde.StatusNotifierWatcher", 0)),
        None,
        Gio.DBusCallFlags.NONE,
        -1,
        None,
    )

    process = subprocess.Popen(
        [sys.argv[1]], stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True,
    )
    loop = GLib.MainLoop()
    deadline = time.monotonic() + 10.0
    subscribed = False

    def on_layout_updated(*_args):
        state["layout_updated"] += 1

    def poll():
        nonlocal subscribed
        if process.poll() is not None or time.monotonic() >= deadline:
            loop.quit()
            return False
        service = state.get("service")
        if service is None:
            return True
        try:
            if not subscribed:
                connection.signal_subscribe(
                    service, "com.canonical.dbusmenu", "LayoutUpdated",
                    "/Menu", None, Gio.DBusSignalFlags.NONE,
                    on_layout_updated,
                )
                subscribed = True
            if state["phase"] == "initial":
                labels = get_labels(connection, service)
                if "显示窗口" not in labels or "退出" not in labels:
                    state["error"] = f"unexpected initial tray menu: {labels}"
                    loop.quit()
                    return False
                state["labels_initial"] = labels
                connection.call_sync(
                    service, "/StatusNotifierItem",
                    "org.kde.StatusNotifierItem", "Activate",
                    GLib.Variant("(ii)", (0, 0)), None,
                    Gio.DBusCallFlags.NONE, -1, None,
                )
                click(connection, service, 1)
                state["phase"] = "waiting_update"
            elif state["phase"] == "waiting_update":
                labels = get_labels(connection, service)
                if "隐藏窗口" in labels and "新菜单项" in labels:
                    state["labels_updated"] = labels
                    if state["layout_updated"] > 0:
                        click(connection, service, 2)
                        state["phase"] = "clicked_updated"
            elif state["phase"] == "clicked_updated":
                if process.poll() is not None:
                    loop.quit()
                    return False
        except Exception as error:  # noqa: BLE001 - test diagnostic
            state["error"] = str(error)
            loop.quit()
            return False
        return True

    GLib.timeout_add(20, poll)
    loop.run()
    if process.poll() is None:
        process.kill()
    output, error = process.communicate()
    if output:
        print(output, end="")
    if error:
        print(error, end="", file=sys.stderr)
    if state["error"]:
        print(f"tray interaction failed: {state['error']}", file=sys.stderr)
        return 1
    if state["labels_initial"] is None or state["labels_updated"] is None:
        print(f"tray menu update was not observed: {state}", file=sys.stderr)
        return 1
    if state["layout_updated"] <= 0:
        print("tray menu changed without LayoutUpdated signal", file=sys.stderr)
        return 1
    return process.returncode if process.returncode is not None else 1


if __name__ == "__main__":
    raise SystemExit(main())
