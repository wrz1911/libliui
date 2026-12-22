#!/usr/bin/env python3
"""Mock XDG Desktop Portal acceptance for the desktop permission session."""

from __future__ import annotations

import os
import socket
import subprocess
import sys
import tempfile
import time

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib


def load_interface(path: str, name: str):
    with open(path, encoding="utf-8") as stream:
        node = Gio.DBusNodeInfo.new_for_xml(stream.read())
    return node.lookup_interface(name)


def sanitize_sender(sender: str) -> str:
    if sender.startswith(":"):
        sender = sender[1:]
    return sender.replace(".", "_")


def main() -> int:
    if len(sys.argv) not in (3, 4):
        print("usage: test_desktop_portal.py <test-binary> <mode> "
              "[eis-helper]", file=sys.stderr)
        return 2
    test_binary, mode = sys.argv[1], sys.argv[2]
    eis_helper = sys.argv[3] if len(sys.argv) == 4 else None
    if mode not in ("success", "cancel", "partial", "closed", "fd",
                    "window", "window_bad", "text", "eis"):
        print(f"unknown mode: {mode}", file=sys.stderr)
        return 2
    if mode == "eis" and eis_helper is None:
        print("mode eis requires the EIS fixture path", file=sys.stderr)
        return 2

    eis_directory = None
    eis_process = None
    eis_socket_path = None
    eis_log_path = None
    eis_sockets: list[socket.socket] = []
    if mode == "eis":
        eis_directory = tempfile.TemporaryDirectory(prefix="libliui-eis-")
        eis_socket_path = os.path.join(eis_directory.name, "eis.sock")
        eis_log_path = os.path.join(eis_directory.name, "events.log")
        eis_process = subprocess.Popen(
            [eis_helper, eis_socket_path, eis_log_path]
        )
        deadline = time.monotonic() + 3.0
        while time.monotonic() < deadline:
            if os.path.exists(eis_socket_path):
                break
            if eis_process.poll() is not None:
                print("EIS fixture exited before creating its socket",
                      file=sys.stderr)
                return 1
            time.sleep(0.02)
        if not os.path.exists(eis_socket_path):
            print("EIS fixture did not create its socket", file=sys.stderr)
            return 1

    connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    remote = load_interface(
        "/usr/share/dbus-1/interfaces/org.freedesktop.portal.RemoteDesktop.xml",
        "org.freedesktop.portal.RemoteDesktop",
    )
    screen_cast = load_interface(
        "/usr/share/dbus-1/interfaces/org.freedesktop.portal.ScreenCast.xml",
        "org.freedesktop.portal.ScreenCast",
    )
    registry = Gio.DBusNodeInfo.new_for_xml(
        """<node>
          <interface name="org.freedesktop.host.portal.Registry">
            <method name="Register">
              <arg type="s" name="app_id" direction="in"/>
              <arg type="a{sv}" name="options" direction="in"/>
            </method>
          </interface>
        </node>"""
    ).lookup_interface("org.freedesktop.host.portal.Registry")
    sessions: dict[str, str] = {}
    registry_registered = False

    def emit_response(request_path: str, response: int, results: dict):
        def emit():
            connection.emit_signal(
                None,
                request_path,
                "org.freedesktop.portal.Request",
                "Response",
                GLib.Variant("(ua{sv})", (response, results)),
            )
            return False

        GLib.timeout_add(15, emit)

    def method_call(
        _connection,
        sender,
        _path,
        interface,
        method,
        parameters,
        invocation,
    ):
        nonlocal registry_registered
        unpacked = parameters.unpack()
        if interface == "org.freedesktop.host.portal.Registry" and method == "Register":
            if unpacked[0] != "libliui-jing":
                invocation.return_dbus_error(
                    "org.freedesktop.DBus.Error.InvalidArgs",
                    "unexpected host app id",
                )
                return
            registry_registered = True
            invocation.return_value(GLib.Variant("()", ()))
            return
        if method == "ConnectToEIS" and mode == "eis":
            client = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
            client.connect(eis_socket_path)
            eis_sockets.append(client)
            fd_list = Gio.UnixFDList.new_from_array([client.fileno()])
            invocation.return_value_with_unix_fd_list(
                GLib.Variant("(h)", (0,)), fd_list
            )
            return
        if method in ("OpenPipeWireRemote", "ConnectToEIS"):
            if mode == "fd":
                import os

                fd = os.open("/dev/null", os.O_RDONLY)
                fd_list = Gio.UnixFDList.new_from_array([fd])
                invocation.return_value_with_unix_fd_list(
                    GLib.Variant("(h)", (0,)), fd_list
                )
            else:
                invocation.return_dbus_error(
                    "org.freedesktop.DBus.Error.NotSupported",
                    "mock captures no frames",
                )
            return
        if method == "CreateSession":
            options = unpacked[0]
        elif method == "Start":
            options = unpacked[2]
        else:
            options = unpacked[1]
        token = options.get("handle_token", "request")
        sender_component = sanitize_sender(sender)
        request_path = (
            f"/org/freedesktop/portal/desktop/request/"
            f"{sender_component}/{token}"
        )
        invocation.return_value(GLib.Variant("(o)", (request_path,)))

        if interface == "org.freedesktop.portal.RemoteDesktop" and method == "CreateSession":
            session_token = options.get("session_handle_token", "session")
            session_path = (
                f"/org/freedesktop/portal/desktop/session/"
                f"{sender_component}/{session_token}"
            )
            sessions[sender] = session_path
            emit_response(
                request_path,
                0,
                {"session_handle": GLib.Variant("s", session_path)},
            )
            return

        if interface == "org.freedesktop.portal.RemoteDesktop" and method == "SelectDevices":
            emit_response(request_path, 0, {})
            return

        if interface == "org.freedesktop.portal.ScreenCast" and method == "SelectSources":
            emit_response(request_path, 0, {})
            return

        if interface == "org.freedesktop.portal.RemoteDesktop" and method == "Start":
            session_path = parameters.unpack()[0]
            if mode == "cancel":
                emit_response(request_path, 1, {})
                return
            devices = 1 if mode == "partial" else 3
            stream_properties = {}
            if mode == "window":
                stream_properties = {
                    "source_type": GLib.Variant("u", 2),
                    "mapping_id": GLib.Variant("s", "window-1"),
                }
            elif mode == "window_bad":
                stream_properties = {
                    "source_type": GLib.Variant("u", 1),
                }
            elif mode == "text":
                stream_properties = {
                    "source_type": GLib.Variant("u", 1),
                    "mapping_id": GLib.Variant("s", "monitor-1"),
                }
            elif mode == "eis":
                devices = 7
                stream_properties = {
                    "source_type": GLib.Variant("u", 1),
                    "mapping_id": GLib.Variant("s", "test-mapping"),
                }
            results = {
                "devices": GLib.Variant("u", devices),
                "streams": GLib.Variant("a(ua{sv})",
                                        [(1, stream_properties)]),
            }
            emit_response(request_path, 0, results)
            if mode == "closed":
                def close_session():
                    connection.emit_signal(
                        None,
                        session_path,
                        "org.freedesktop.portal.Session",
                        "Closed",
                        GLib.Variant("(a{sv})", ({},)),
                    )
                    return False

                GLib.timeout_add(100, close_session)
            return

        emit_response(request_path, 2, {})

    connection.register_object(
        "/org/freedesktop/portal/desktop",
        remote,
        method_call,
        None,
        None,
    )
    connection.register_object(
        "/org/freedesktop/portal/desktop",
        screen_cast,
        method_call,
        None,
        None,
    )
    connection.register_object(
        "/org/freedesktop/portal/desktop",
        registry,
        method_call,
        None,
        None,
    )
    connection.call_sync(
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "RequestName",
        GLib.Variant("(su)", ("org.freedesktop.portal.Desktop", 0)),
        None,
        Gio.DBusCallFlags.NONE,
        -1,
        None,
    )

    run_mode = "success" if mode == "fd" else mode
    process = subprocess.Popen(
        [test_binary, run_mode],
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
    )
    loop = GLib.MainLoop()
    deadline = time.monotonic() + 10.0

    def poll():
        if process.poll() is not None or time.monotonic() >= deadline:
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
    if mode == "fd" and (
        "capture_error=" not in output
        or "input_error=" not in output
        or "无法复制 PipeWire remote fd" in output
        or "无法复制 EIS fd" in output
    ):
        print("fd transfer did not reach capture/EIS setup", file=sys.stderr)
        return 1
    if mode == "eis":
        deadline = time.monotonic() + 2.0
        events = ""
        while time.monotonic() < deadline:
            if eis_log_path and os.path.exists(eis_log_path):
                with open(eis_log_path, encoding="utf-8") as stream:
                    events = stream.read()
                if ("pointer_absolute:100.000:80.000" in events and
                        "key:0.000:0.000:30:1" in events and
                        "button:0.000:0.000:272:1" in events and
                        "text:你好" in events and
                        "touch:20.000:30.000:1:0" in events):
                    break
            time.sleep(0.05)
        if eis_process is not None:
            eis_process.terminate()
            eis_process.wait(timeout=2)
        if not events or "pointer_absolute:100.000:80.000" not in events:
            print("EIS fixture did not observe pointer input", file=sys.stderr)
            return 1
        if ("key:0.000:0.000:30:1" not in events or
                "button:0.000:0.000:272:1" not in events):
            print("EIS fixture did not observe keyboard/button input",
                  file=sys.stderr)
            return 1
        if "text:你好" not in events:
            print("EIS fixture did not observe UTF-8 text input",
                  file=sys.stderr)
            return 1
        if "touch:20.000:30.000:1:0" not in events:
            print("EIS fixture did not observe touch input", file=sys.stderr)
            return 1
        for client in eis_sockets:
            try:
                client.close()
            except OSError:
                pass
        if eis_directory is not None:
            eis_directory.cleanup()
    if not registry_registered:
        print("host portal registry was not called", file=sys.stderr)
        return 1
    return process.returncode if process.returncode is not None else 1


if __name__ == "__main__":
    raise SystemExit(main())
