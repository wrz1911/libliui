#!/usr/bin/env python3
"""Exercise Jing's Agent-visible desktop portal permission switch."""

from __future__ import annotations

import json
import os
import socket
import subprocess
import sys
import tempfile
import threading
import time

import gi

gi.require_version("Gio", "2.0")
gi.require_version("GLib", "2.0")
from gi.repository import Gio, GLib


def connect_with_retry(path: str, deadline: float) -> socket.socket:
    while time.monotonic() < deadline:
        sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        sock.settimeout(2)
        try:
            sock.connect(path)
            return sock
        except OSError:
            sock.close()
            time.sleep(0.03)
    raise TimeoutError(f"no Agency socket listener at {path}")


class Agent:
    def __init__(self, sock: socket.socket) -> None:
        self.sock = sock
        self.stream = sock.makefile("r", encoding="utf-8", newline="\n")
        self.next_id = 1

    def call(self, method: str, params: dict | None = None) -> dict:
        request = {"jsonrpc": "2.0", "id": self.next_id, "method": method}
        self.next_id += 1
        if params is not None:
            request["params"] = params
        self.sock.sendall((json.dumps(request) + "\n").encode("utf-8"))
        line = self.stream.readline()
        if not line:
            raise RuntimeError("Agency connection closed")
        response = json.loads(line)
        if "error" in response:
            raise RuntimeError(f"{method} failed: {response}")
        return response

    def snapshot(self) -> list[dict]:
        return self.call("observe.snapshot")["result"]["nodes"]

    def close(self) -> None:
        self.stream.close()
        self.sock.close()


def wait_for(nodes_fn, predicate, deadline):
    while time.monotonic() < deadline:
        nodes = nodes_fn()
        if predicate(nodes):
            return nodes
        time.sleep(0.05)
    raise TimeoutError("expected desktop control state did not appear")


def load_interface(path: str, name: str):
    with open(path, encoding="utf-8") as stream:
        node = Gio.DBusNodeInfo.new_for_xml(stream.read())
    return node.lookup_interface(name)


def sanitize_sender(sender: str) -> str:
    if sender.startswith(":"):
        sender = sender[1:]
    return sender.replace(".", "_")


def desktop_node(nodes):
    return next(
        (node for node in nodes if node.get("id") == "jing.desktop_control"),
        None,
    )


def window_node(nodes):
    return next(
        (node for node in nodes if node.get("id") == "jing.window"),
        None,
    )


def tray_menu_labels(connection, service: str) -> list[str]:
    reply = connection.call_sync(
        service, "/Menu", "com.canonical.dbusmenu", "GetLayout",
        GLib.Variant("(iias)", (0, 1, [])), None,
        Gio.DBusCallFlags.NONE, 2000, None,
    )
    layout = reply.unpack()[1]
    return [child[1].get("label") for child in layout[2]]


def tray_sni_properties(connection, service: str) -> dict:
    reply = connection.call_sync(
        service, "/StatusNotifierItem",
        "org.freedesktop.DBus.Properties", "GetAll",
        GLib.Variant("(s)", ("org.kde.StatusNotifierItem",)),
        None, Gio.DBusCallFlags.NONE, 2000, None,
    )
    return reply.unpack()[0]


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_desktop.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    connection = Gio.bus_get_sync(Gio.BusType.SESSION, None)
    remote = load_interface(
        "/usr/share/dbus-1/interfaces/org.freedesktop.portal.RemoteDesktop.xml",
        "org.freedesktop.portal.RemoteDesktop",
    )
    screen_cast = load_interface(
        "/usr/share/dbus-1/interfaces/org.freedesktop.portal.ScreenCast.xml",
        "org.freedesktop.portal.ScreenCast",
    )
    watcher_node = Gio.DBusNodeInfo.new_for_xml(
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
    watcher_interface = watcher_node.lookup_interface(
        "org.kde.StatusNotifierWatcher"
    )
    notifier_items: list[str] = []
    notifications_node = Gio.DBusNodeInfo.new_for_xml(
        """
        <node>
          <interface name="org.freedesktop.Notifications">
            <method name="Notify">
              <arg type="s" direction="in"/>
              <arg type="u" direction="in"/>
              <arg type="s" direction="in"/>
              <arg type="s" direction="in"/>
              <arg type="s" direction="in"/>
              <arg type="as" direction="in"/>
              <arg type="a{sv}" direction="in"/>
              <arg type="i" direction="in"/>
              <arg type="u" direction="out"/>
            </method>
          </interface>
        </node>
        """
    )
    notifications_interface = notifications_node.lookup_interface(
        "org.freedesktop.Notifications"
    )
    notify_calls: list[tuple] = []

    def on_notifier_registration(
        _connection, _sender, _path, _interface, _method, parameters,
        invocation,
    ):
        notifier_items.append(parameters.unpack()[0])
        invocation.return_value(None)

    connection.register_object(
        "/StatusNotifierWatcher",
        watcher_interface,
        on_notifier_registration,
        None,
        None,
    )

    def on_notify(_connection, _sender, _path, _interface, _method,
                  parameters, invocation):
        notify_calls.append(parameters.unpack())
        invocation.return_value(GLib.Variant("(u)", (1,)))

    connection.register_object(
        "/org/freedesktop/Notifications",
        notifications_interface,
        on_notify,
        None,
        None,
    )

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
        unpacked = parameters.unpack()
        if method in ("OpenPipeWireRemote", "ConnectToEIS"):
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
            emit_response(
                request_path,
                0,
                {
                    "devices": GLib.Variant("u", 3),
                    "streams": GLib.Variant("a(ua{sv})", [(1, {})]),
                },
            )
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
    connection.call_sync(
        "org.freedesktop.DBus",
        "/org/freedesktop/DBus",
        "org.freedesktop.DBus",
        "RequestName",
        GLib.Variant("(su)", ("org.freedesktop.Notifications", 0)),
        None,
        Gio.DBusCallFlags.NONE,
        -1,
        None,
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

    with tempfile.TemporaryDirectory(prefix="libliui-jing-desktop-") as directory:
        socket_path = os.path.join(directory, "jing.sock")
        environment = os.environ.copy()
        environment.update(
            {
                "JING_ENDPOINT": "http://127.0.0.1:1",
                "JING_API_KEY": "test-key",
                "JING_MODEL": "deepseek-flash",
                "JING_STATE_DIR": os.path.join(directory, "state"),
                "JING_DESKTOP_NOTIFY": "0",
                "JING_WORKSPACE": os.path.join(directory, "workspace"),
            }
        )
        process = subprocess.Popen(
            [
                sys.argv[1],
                "--agency",
                socket_path,
                "--quit-after-ms",
                "60000",
            ],
            env=environment,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        result: dict[str, str | bool] = {}
        done = threading.Event()

        def drive_agent():
            agent = None
            try:
                sock = connect_with_retry(socket_path, time.monotonic() + 8)
                agent = Agent(sock)
                agent.call(
                    "session.hello",
                    {"protocol": "libliui-agency/0.3", "profile": "agent"},
                )
                nodes = wait_for(
                    agent.snapshot,
                    lambda value: desktop_node(value) is not None,
                    time.monotonic() + 8,
                )
                node = desktop_node(nodes)
                if (
                    node.get("value") != "关闭"
                    or node.get("state", {}).get("checked") is not False
                ):
                    raise RuntimeError(f"desktop control not initially off: {node}")
                agent.call(
                    "act",
                    {"node": "jing.desktop_control", "action": "invoke"},
                )
                nodes = wait_for(
                    agent.snapshot,
                    lambda value: (desktop_node(value) or {}).get("value")
                    == "已授权"
                    and (desktop_node(value) or {}).get("state", {}).get(
                        "checked"
                    )
                    is True,
                    time.monotonic() + 8,
                )
                node = desktop_node(nodes)
                if "数据面" not in node.get("description", ""):
                    raise RuntimeError(
                        f"desktop data-plane description missing: {node}"
                    )
                capability_nodes = wait_for(
                    agent.snapshot,
                    lambda value: any(
                        node.get("id") == "jing.desktop.capabilities"
                        for node in value
                    ),
                    time.monotonic() + 8,
                )
                capability_node = next(
                    node
                    for node in capability_nodes
                    if node.get("id") == "jing.desktop.capabilities"
                )
                capability_report = json.loads(
                    capability_node.get("value", "{}")
                )
                if (
                    capability_report.get("schema") != 1
                    or not capability_report.get("mechanisms")
                    or capability_report.get("implementation", {}).get(
                        "capture"
                    )
                    is not True
                    or capability_report.get("implementation", {}).get(
                        "input"
                    )
                    is not True
                    or capability_report.get("implementation", {}).get(
                        "dma_buf"
                    )
                    is not False
                    or capability_report.get("modalities", {}).get(
                        "video"
                    )
                    is not True
                    or capability_report.get("modalities", {}).get(
                        "audio"
                    )
                    is not False
                    or capability_report.get("transports", {}).get(
                        "cpu"
                    )
                    is not True
                    or capability_report.get("transports", {}).get(
                        "dma_buf"
                    )
                    is not False
                    or capability_report.get("transports", {}).get(
                        "artifact"
                    )
                    is not True
                    or capability_report.get("cache", {}).get("hit")
                    is not True
                ):
                    raise RuntimeError(
                        "desktop capability report was not cached: "
                        f"{capability_report}"
                    )
                agent.call(
                    "act",
                    {"node": "jing.window", "action": "hide_to_tray"},
                )
                wait_for(
                    agent.snapshot,
                    lambda value: (window_node(value) or {}).get("value")
                    == "托盘"
                    and (window_node(value) or {}).get("state", {}).get(
                        "active"
                    )
                    is False,
                    time.monotonic() + 8,
                )
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline and not notifier_items:
                    time.sleep(0.05)
                if not notifier_items:
                    raise RuntimeError("Jing did not register a tray item")
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline and not notify_calls:
                    time.sleep(0.05)
                if not notify_calls:
                    raise RuntimeError(
                        "first hide did not send a tray notification"
                    )
                notification = notify_calls[-1]
                if (
                    notification[2] != "libliui-jing"
                    or notification[3] != "景仍在后台运行"
                    or notification[4] != "点击托盘图标恢复窗口"
                ):
                    raise RuntimeError(
                        f"unexpected tray notification: {notification}"
                    )
                service = notifier_items[-1].split("/")[0]
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline:
                    properties = tray_sni_properties(connection, service)
                    if (
                        properties.get("IconName") == "libliui-jing"
                        and properties.get("IconPixmap")
                        and "景" in str(properties.get("ToolTip"))
                        and "点击恢复窗口"
                        in str(properties.get("ToolTip"))
                    ):
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError(
                        "tray icon was not published as pixmap"
                    )
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline:
                    if "显示窗口" in tray_menu_labels(connection, service):
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError("tray menu did not switch to 显示窗口")
                agent.call(
                    "act",
                    {"node": "jing.window", "action": "restore_from_tray"},
                )
                wait_for(
                    agent.snapshot,
                    lambda value: (window_node(value) or {}).get("value")
                    == "显示"
                    and (window_node(value) or {}).get("state", {}).get(
                        "active"
                    )
                    is True,
                    time.monotonic() + 8,
                )
                deadline = time.monotonic() + 8
                while time.monotonic() < deadline:
                    if "隐藏到托盘" in tray_menu_labels(connection, service):
                        break
                    time.sleep(0.05)
                else:
                    raise RuntimeError("tray menu did not switch to 隐藏到托盘")
                agent.call(
                    "act",
                    {"node": "jing.desktop_control", "action": "invoke"},
                )
                wait_for(
                    agent.snapshot,
                    lambda value: (desktop_node(value) or {}).get("value")
                    == "关闭"
                    and (desktop_node(value) or {}).get("state", {}).get(
                        "checked"
                    )
                    is False,
                    time.monotonic() + 8,
                )
                result["ok"] = True
            except Exception as error:  # noqa: BLE001 - test diagnostic
                result["error"] = str(error)
            finally:
                if agent is not None:
                    agent.close()
                done.set()

        worker = threading.Thread(target=drive_agent, daemon=True)
        worker.start()
        loop = GLib.MainLoop()
        deadline = time.monotonic() + 20.0

        def poll():
            if done.is_set() or time.monotonic() >= deadline:
                loop.quit()
                return False
            return True

        GLib.timeout_add(50, poll)
        loop.run()
        if process.poll() is None:
            process.terminate()
            try:
                process.wait(timeout=2)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=2)
        _stdout, stderr = process.communicate()
        if "error" in result:
            print(f"desktop control test failed: {result['error']}", file=sys.stderr)
            if stderr:
                print(stderr, file=sys.stderr)
            return 1
        if not result.get("ok"):
            print("desktop control test timed out", file=sys.stderr)
            if stderr:
                print(stderr, file=sys.stderr)
            return 1
        if not notifier_items:
            print("Jing did not register a tray item", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
