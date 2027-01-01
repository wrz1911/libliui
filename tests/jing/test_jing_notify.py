#!/usr/bin/env python3
"""Verify Jing sends org.freedesktop.Notifications when a turn completes
while the window is hidden in the tray (--autostart).

Uses a private dbus-daemon with no service directories (so the Notify call
is not D-Bus-activated into the live desktop's notification daemon) and
captures the call with dbus-monitor on that bus.
"""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import threading
import time
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer


BUS_CONFIG = """<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <type>session</type>
  <listen>unix:tmpdir=/tmp</listen>
  <auth>EXTERNAL</auth>
  <policy context="default">
    <allow send_destination="*" eavesdrop="true"/>
    <allow eavesdrop="true"/>
    <allow own="*"/>
  </policy>
</busconfig>
"""


class Handler(BaseHTTPRequestHandler):
    def do_POST(self) -> None:
        length = int(self.headers.get("Content-Length", "0"))
        _ = self.rfile.read(length)
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()

        def emit(value: object) -> None:
            self.wfile.write(
                ("data: " + json.dumps(value, ensure_ascii=False) + "\n\n").encode()
            )
            self.wfile.flush()

        emit({"choices": [{"delta": {"content": "通知测试完成。"}}]})
        emit({"choices": [{"delta": {}, "finish_reason": "stop"}]})
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()

    def log_message(self, *args) -> None:
        return


def run_turn(jing: str, env: dict[str, str], monitor_path: str,
             wish: str) -> tuple[int, str]:
    with open(monitor_path, "wb") as monitor_out:
        monitor = subprocess.Popen(
            ["dbus-monitor", "interface='org.freedesktop.Notifications'"],
            stdout=monitor_out,
            stderr=subprocess.DEVNULL,
            env=env,
        )
        try:
            time.sleep(0.4)
            completed = subprocess.run(
                [jing, "--autostart", "--wish", wish,
                 "--quit-after-ms", "2500"],
                env=env,
                timeout=20,
                check=False,
                stdout=subprocess.DEVNULL,
                stderr=subprocess.PIPE,
                text=True,
            )
            time.sleep(0.3)
        finally:
            monitor.terminate()
            try:
                monitor.wait(timeout=4)
            except subprocess.TimeoutExpired:
                monitor.kill()
    with open(monitor_path, "r", encoding="utf-8", errors="replace") as stream:
        return completed.returncode, stream.read()


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_notify.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    jing = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="libliui-jing-notify-") as folder:
        config_path = os.path.join(folder, "bus.conf")
        with open(config_path, "w", encoding="utf-8") as stream:
            stream.write(BUS_CONFIG)
        bus = subprocess.Popen(
            ["dbus-daemon", "--config-file=" + config_path, "--nofork",
             "--print-address"],
            stdout=subprocess.PIPE,
            stderr=subprocess.DEVNULL,
            text=True,
        )
        try:
            address = bus.stdout.readline().strip()
            if not address:
                print("private dbus-daemon printed no address",
                      file=sys.stderr)
                return 1
            server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
            threading.Thread(target=server.serve_forever, daemon=True).start()
            env = os.environ.copy()
            env.pop("JING_DESKTOP_NOTIFY", None)
            env.update(
                {
                    "DBUS_SESSION_BUS_ADDRESS": address,
                    "JING_ENDPOINT": (
                        f"http://127.0.0.1:{server.server_port}"
                        "/chat/completions"
                    ),
                    "JING_API_KEY": "test-key",
                    "JING_MODEL": "fake-model",
                    "JING_STATE_DIR": os.path.join(folder, "state"),
                    "JING_WORKSPACE": os.path.join(folder, "workspace"),
                }
            )
            monitor_path = os.path.join(folder, "monitor.log")
            try:
                code, log = run_turn(jing, env, monitor_path, "测试系统通知")
                if code != 0:
                    print(f"Jing exited with {code}", file=sys.stderr)
                    return 1
                if "member=Notify" not in log:
                    print("no Notify call captured", file=sys.stderr)
                    print(log[-2000:], file=sys.stderr)
                    return 1
                if "景已完成回合" not in log or "通知测试完成。" not in log:
                    print(
                        "turn-finished notification missing summary/body",
                        file=sys.stderr,
                    )
                    print(log[-3000:], file=sys.stderr)
                    return 1

                # JING_DESKTOP_NOTIFY=0 keeps the same flow silent.
                env["JING_DESKTOP_NOTIFY"] = "0"
                code, silent_log = run_turn(jing, env, monitor_path,
                                            "静默测试")
                if code != 0:
                    print(f"Jing exited with {code}", file=sys.stderr)
                    return 1
                if "member=Notify" in silent_log:
                    print(
                        "JING_DESKTOP_NOTIFY=0 still sent a notification",
                        file=sys.stderr,
                    )
                    return 1
            finally:
                server.shutdown()
                server.server_close()
            return 0
        finally:
            bus.terminate()
            try:
                bus.wait(timeout=4)
            except subprocess.TimeoutExpired:
                bus.kill()
                bus.wait(timeout=4)


if __name__ == "__main__":
    raise SystemExit(main())
