#!/usr/bin/env python3
"""Mock org.freedesktop.portal.Settings appearance acceptance for G6.

Runs a fake Settings service on a private session bus (dbus-run-session) and
drives color-scheme / reduced-motion / contrast changes while the internal
appearance test and the public color-scheme API test watch for updates.
"""

from __future__ import annotations

import subprocess
import sys
import time

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib

PORTAL_SERVICE = "org.freedesktop.portal.Desktop"
PORTAL_PATH = "/org/freedesktop/portal/desktop"
SETTINGS_INTERFACE = "org.freedesktop.portal.Settings"
APPEARANCE = "org.freedesktop.appearance"


class FakeSettings:
    def __init__(self) -> None:
        self.values = {
            "color-scheme": 1,
            "reduced-motion": 0,
            "contrast": 0,
        }
        self.readone_ok = True
        self.connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
        node = Gio.DBusNodeInfo.new_for_xml(
            """<node>
              <interface name="org.freedesktop.portal.Settings">
                <method name="ReadOne">
                  <arg type="s" name="namespace" direction="in"/>
                  <arg type="s" name="key" direction="in"/>
                  <arg type="v" name="value" direction="out"/>
                </method>
                <method name="Read">
                  <arg type="s" name="namespace" direction="in"/>
                  <arg type="s" name="key" direction="in"/>
                  <arg type="v" name="value" direction="out"/>
                </method>
                <signal name="SettingChanged">
                  <arg type="s" name="namespace"/>
                  <arg type="s" name="key"/>
                  <arg type="v" name="value"/>
                </signal>
              </interface>
            </node>"""
        ).lookup_interface(SETTINGS_INTERFACE)
        self.connection.register_object(
            PORTAL_PATH, node, self.on_method_call, None, None
        )
        self.connection.call_sync(
            "org.freedesktop.DBus",
            "/org/freedesktop/DBus",
            "org.freedesktop.DBus",
            "RequestName",
            GLib.Variant("(su)", (PORTAL_SERVICE, 0)),
            None,
            Gio.DBusCallFlags.NONE,
            -1,
            None,
        )

    def on_method_call(
        self, _connection, _sender, _path, interface, method, parameters, invocation
    ) -> None:
        if interface != SETTINGS_INTERFACE:
            invocation.return_dbus_error(
                "org.freedesktop.DBus.Error.UnknownInterface", "unknown interface"
            )
            return
        namespace, key = parameters.unpack()
        if namespace != APPEARANCE or key not in self.values:
            invocation.return_dbus_error(
                "org.freedesktop.DBus.Error.InvalidArgs", "unknown appearance key"
            )
            return
        value = self.values[key]
        if method == "ReadOne":
            if not self.readone_ok:
                invocation.return_dbus_error(
                    "org.freedesktop.DBus.Error.UnknownMethod",
                    "ReadOne is intentionally unavailable",
                )
                return
            invocation.return_value(
                GLib.Variant("(v)", (GLib.Variant("u", value),))
            )
            return
        if method == "Read":
            # Legacy Read wraps the variant in a second variant (see the real
            # portal output: "<<uint32 2>>").
            invocation.return_value(
                GLib.Variant(
                    "(v)", (GLib.Variant("v", GLib.Variant("u", value)),)
                )
            )
            return
        invocation.return_dbus_error(
            "org.freedesktop.DBus.Error.UnknownMethod", "unknown method"
        )

    def set_value(self, key: str, value: int) -> None:
        self.values[key] = value
        self.connection.emit_signal(
            None,
            PORTAL_PATH,
            SETTINGS_INTERFACE,
            "SettingChanged",
            GLib.Variant(
                "(ssv)", (APPEARANCE, key, GLib.Variant("u", value))
            ),
        )


def run_watched(test_args, schedule, portal, timeout_seconds=10.0):
    """Run one test child while emitting scheduled SettingChanged signals."""
    schedule_start = time.monotonic()
    pending = {}

    def fire(key: str, value: int, holder):
        def emit():
            pending.pop(holder[0], None)
            portal.set_value(key, value)
            return False

        return emit

    for delay_ms, key, value in schedule:
        holder = [0]
        source_id = GLib.timeout_add(delay_ms, fire(key, value, holder))
        holder[0] = source_id
        pending[source_id] = key
    child = subprocess.Popen(
        test_args,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    loop = GLib.MainLoop()
    deadline = time.monotonic() + timeout_seconds

    def poll():
        if child.poll() is not None or time.monotonic() >= deadline:
            loop.quit()
            return False
        return True

    GLib.timeout_add(20, poll)
    loop.run()
    for source_id in list(pending):
        try:
            GLib.source_remove(source_id)
        except Exception:
            pass
    if child.poll() is None:
        child.kill()
    output, error = child.communicate()
    if output:
        print(output, end="")
    if error:
        print(error, end="", file=sys.stderr)
    elapsed = time.monotonic() - schedule_start
    print(f"  (child exited={child.returncode} elapsed={elapsed:.2f}s)")
    return child.returncode


def main() -> int:
    if len(sys.argv) != 3:
        print(
            "usage: test_color_scheme_portal.py <appearance-test> <api-test>",
            file=sys.stderr,
        )
        return 2
    appearance_test, api_test = sys.argv[1], sys.argv[2]
    portal = FakeSettings()

    # 1. Internal appearance reader/watcher through ReadOne: every watched key
    #    change fires the internal callback.
    portal.readone_ok = True
    portal.values = {"color-scheme": 1, "reduced-motion": 0, "contrast": 0}
    code = run_watched(
        [
            appearance_test,
            "--require-portal",
            "--watch",
            "--wait-ms",
            "2400",
            "--expect-reduced-motion",
            "1",
            "--expect-contrast",
            "1",
            "--expect-color-scheme",
            "1",
            "--expect-changes",
            "4",
        ],
        [(500, "color-scheme", 2), (900, "reduced-motion", 1),
         (1300, "contrast", 1), (1700, "color-scheme", 1)],
        portal,
    )
    if code != 0:
        return code

    # 2. Public color-scheme API through the legacy Read fallback: only
    #    color-scheme changes fire the public callback.
    portal.readone_ok = False
    portal.values = {"color-scheme": 2, "reduced-motion": 1, "contrast": 0}
    code = run_watched(
        [
            api_test,
            "--require-portal",
            "--wait-ms",
            "2400",
            "--expect-initial",
            "2",
            "--expect-changes",
            "2",
            "--expect-final",
            "0",
        ],
        [(500, "color-scheme", 1), (900, "contrast", 1),
         (1300, "color-scheme", 0), (1700, "reduced-motion", 0)],
        portal,
    )
    if code != 0:
        return code

    # 3. Cancel from inside the watcher callback: the first change fires and
    #    cancels the source; a later change must not call it and must not crash.
    portal.readone_ok = True
    portal.values = {"color-scheme": 1, "reduced-motion": 0, "contrast": 0}
    return run_watched(
        [
            api_test,
            "--require-portal",
            "--cancel-in-callback",
            "--wait-ms",
            "1800",
            "--expect-initial",
            "1",
            "--expect-changes",
            "1",
            "--expect-final",
            "2",
        ],
        [(500, "color-scheme", 2), (1000, "color-scheme", 0)],
        portal,
    )


if __name__ == "__main__":
    raise SystemExit(main())
