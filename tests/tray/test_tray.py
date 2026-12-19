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
    state = {"service": None, "layout": None}

    def on_registration(_connection, _sender, _path, _interface,
                        _method, parameters, invocation):
        service = parameters.unpack()[0]
        state["service"] = service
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
    deadline = time.monotonic() + 8.0
    interacted = False

    def interact():
        nonlocal interacted
        service = state["service"]
        if service is None:
            return True
        if interacted:
            return True
        interacted = True
        try:
            layout = connection.call_sync(
                service, "/Menu", "com.canonical.dbusmenu", "GetLayout",
                GLib.Variant("(iias)", (0, 1, [])), None,
                Gio.DBusCallFlags.NONE, -1, None,
            ).unpack()[1]
            state["layout"] = layout
            connection.call_sync(
                service, "/StatusNotifierItem",
                "org.kde.StatusNotifierItem", "Activate",
                GLib.Variant("(ii)", (0, 0)), None,
                Gio.DBusCallFlags.NONE, -1, None,
            )
            connection.call_sync(
                service, "/Menu", "com.canonical.dbusmenu", "Event",
                GLib.Variant(
                    "(isvu)", (1, "clicked", GLib.Variant("i", 0), 0)
                ),
                None, Gio.DBusCallFlags.NONE, -1, None,
            )
        except Exception as error:  # noqa: BLE001 - test diagnostic
            state["error"] = str(error)
        return False

    def poll():
        if process.poll() is not None or time.monotonic() >= deadline:
            loop.quit()
            return False
        interact()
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
    if "error" in state:
        print(f"tray interaction failed: {state['error']}", file=sys.stderr)
        return 1
    layout = state.get("layout")
    if layout is None:
        print("no DBusMenu layout received", file=sys.stderr)
        return 1
    try:
        labels = [
            child[1]["label"]
            for child in layout[2]
        ]
    except Exception:
        labels = []
    if "显示窗口" not in labels or "退出" not in labels:
        print(f"unexpected tray menu: {layout}", file=sys.stderr)
        return 1
    return process.returncode if process.returncode is not None else 1


if __name__ == "__main__":
    raise SystemExit(main())
