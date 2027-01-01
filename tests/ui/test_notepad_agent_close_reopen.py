#!/usr/bin/env python3
"""P3-G: closing and reopening Notepad settings panel must never strand later pending auth."""

from __future__ import annotations

import json
import os
import queue
import socket
import subprocess
import sys
import tempfile
import time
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


def find_now(app, predicate):
    for node in descendants(app):
        if predicate(node):
            return node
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


class SockReader:
    def __init__(self, sock: socket.socket):
        self.sock = sock
        self.q: queue.Queue[dict] = queue.Queue()
        import threading
        threading.Thread(target=self._run, daemon=True).start()

    def _run(self):
        buf = b""
        try:
            while True:
                chunk = self.sock.recv(4096)
                if not chunk:
                    break
                buf += chunk
                while b"\n" in buf:
                    line, buf = buf.split(b"\n", 1)
                    self.q.put(json.loads(line.decode("utf-8")))
        except Exception:
            pass

    def get(self, timeout=6.0) -> dict:
        return self.q.get(timeout=timeout)

    def get_response(self, rid: int, timeout: float = 6.0) -> dict:
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            obj = self.q.get(timeout=max(0.05, deadline - time.monotonic()))
            if obj.get("id") == rid and "method" not in obj:
                return obj
        raise TimeoutError(f"response id={rid} not received")


def send_hello(sock: socket.socket, rid: int):
    sock.sendall(
        (
            json.dumps(
                {
                    "jsonrpc": "2.0",
                    "id": rid,
                    "method": "session.hello",
                    "params": {
                        "protocol": "libliui-agency/0.3",
                        "profile": "agent",
                        "capabilities": ["observe", "act"],
                    },
                }
            )
            + "\n"
        ).encode("utf-8")
    )


def do_named_action(node, name: str) -> bool:
    if node is None:
        return False
    actions = [node.get_action_name(index) for index in range(node.get_n_actions())]
    if name not in actions:
        print(f"AT-SPI action {name!r} missing from {actions}", file=sys.stderr)
        return False
    return node.do_action(actions.index(name))


def is_prompt_heading(node) -> bool:
    return (node.get_name() or "") == "待授权 Agent 请求"


def is_allow_button(node) -> bool:
    return (node.get_name() or "") == "允许" and node.get_role_name() == "button"


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_notepad_agent_close_reopen.py <notepad>", file=sys.stderr)
        return 2
    ensure_isolated_atspi_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        return skip("no Wayland session")

    try:
        import gi

        gi.require_version("Atspi", "2.0")
        from gi.repository import Atspi
    except Exception as error:
        return skip(f"Atspi/GI unavailable: {error}")

    with tempfile.TemporaryDirectory(prefix="libliui-notepad-close-reopen-") as directory:
        socket_path = os.path.join(directory, "agent.sock")
        env = os.environ.copy()
        env["XDG_CONFIG_HOME"] = os.path.join(directory, "config")
        process = subprocess.Popen(
            [
                sys.argv[1],
                "--atspi",
                "--agency",
                socket_path,
                "--agency-auth",
                "ask",
                "--quit-after-ms",
                "45000",
            ],
            env=env,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        socks = []
        readers = {}
        try:
            Atspi.init()
            desktop = Atspi.get_desktop(0)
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
                    print("Notepad exited before AT-SPI registration", file=sys.stderr)
                    return 1
                time.sleep(0.05)
            assert app is not None, "Notepad AT-SPI app not registered"
            window = wait_for(app, lambda node: (node.get_name() or "") == "Notepad")
            assert window is not None, "Notepad window missing"

            s1 = connect(socket_path, time.monotonic() + 5)
            socks.append(s1)
            send_hello(s1, 101)
            r1 = SockReader(s1)
            assert wait_for(app, is_prompt_heading, timeout=6.0) is not None, "client1 prompt missing"

            close_btn = wait_for(
                app,
                lambda node: (node.get_name() or "") == "×" and node.get_role_name() == "button",
            )
            assert close_btn is not None and do_named_action(close_btn, "click"), "close button click failed"
            gone_deadline = time.monotonic() + 3.0
            while time.monotonic() < gone_deadline and find_now(app, is_prompt_heading) is not None:
                time.sleep(0.05)
            assert find_now(app, is_prompt_heading) is None, "prompt card still visible after closing panel"

            s2 = connect(socket_path, time.monotonic() + 5)
            socks.append(s2)
            s3 = connect(socket_path, time.monotonic() + 5)
            socks.append(s3)
            r2 = SockReader(s2)
            r3 = SockReader(s3)
            send_hello(s2, 202)
            send_hello(s3, 303)
            time.sleep(0.6)
            assert find_now(app, is_prompt_heading) is None, "panel auto-reopened despite manual close"
            assert process.poll() is None, "notepad died"

            view_button = wait_for(
                app,
                lambda node: (node.get_name() or "") == "查看" and node.get_role_name() == "button",
            )
            assert view_button is not None and do_named_action(view_button, "click"), "view menu click failed"
            settings_item = wait_for(
                app,
                lambda node: (node.get_name() or "") == "设置..."
                and node.get_role_name() in ("menu item", "menu_item"),
            )
            assert settings_item is not None and do_named_action(settings_item, "click"), "settings item click failed"
            assert wait_for(app, is_prompt_heading, timeout=5.0) is not None, "prompt did not reappear on reopen"

            for i in range(3):
                allow = wait_for(app, is_allow_button, timeout=5.0)
                assert allow is not None and do_named_action(allow, "click"), f"allow #{i} click failed"
                time.sleep(0.35)

            for sock_r, rid in ((r1, 101), (r2, 202), (r3, 303)):
                msg = sock_r.get_response(rid, timeout=6.0)
                assert msg.get("id") == rid, f"wrong response id: {msg}"
                caps = msg.get("result", {}).get("capabilities")
                assert isinstance(caps, list) and len(caps) > 0, f"client {rid} not approved: {msg}"

            idle_deadline = time.monotonic() + 3.0
            while time.monotonic() < idle_deadline and find_now(app, is_prompt_heading) is not None:
                time.sleep(0.05)
            assert find_now(app, is_prompt_heading) is None, "prompt card remained after all 3 approved"

            s4 = connect(socket_path, time.monotonic() + 5)
            socks.append(s4)
            r4 = SockReader(s4)
            send_hello(s4, 404)
            allow4 = wait_for(app, is_allow_button, timeout=5.0)
            assert allow4 is not None and do_named_action(allow4, "click"), "4th allow click failed"
            msg4 = r4.get_response(404, timeout=6.0)
            assert msg4.get("id") == 404 and msg4.get("result", {}).get("capabilities"), f"4th flow failed: {msg4}"

            print("Notepad close/reopen settings pending flow test passed", flush=True)
            return 0
        finally:
            for s in socks:
                try:
                    s.close()
                except Exception:
                    pass
            if process.poll() is None:
                process.terminate()
                try:
                    process.wait(timeout=5)
                except subprocess.TimeoutExpired:
                    process.kill()
                    process.wait(timeout=5)


if __name__ == "__main__":
    raise SystemExit(main())
