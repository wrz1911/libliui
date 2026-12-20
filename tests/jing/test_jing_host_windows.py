#!/usr/bin/env python3
"""Settings "主机" tab opens one Jing window per execution host.

Starts a local window (--agency) and a libliui-unixd, seeds remote_hosts
with "box" pointing at that daemon, then checks:
  - a window started with `--unix-host box` reports the host in its World
    window description and selects box in its "主机" tab;
  - invoking jing.settings.hosts.item.1 in the local window starts a second
    libliui_jing process with `--unix-host box` that takes its own lock
    (jing-host-box.lock) while the local window keeps jing.lock and stays
    on the local machine;
  - invoking the row again reports the window is already running (no error).
"""

from __future__ import annotations

import json
import os
import signal
import sqlite3
import subprocess
import sys
import tempfile
import time
from pathlib import Path

from test_jing_agency import Agent, connect_with_retry, wait_for


def node_value(nodes: list[dict], node_id: str) -> str:
    for node in nodes:
        if node.get("id") == node_id:
            return str(node.get("value", ""))
    return ""


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_jing_host_windows.py <jing> <unixd>",
              file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    jing_binary = os.path.abspath(sys.argv[1])
    unixd_binary = os.path.abspath(sys.argv[2])
    with tempfile.TemporaryDirectory(prefix="jing-host-windows-") as root:
        state = os.path.join(root, "state")
        workspace = os.path.join(root, "workspace")
        os.makedirs(workspace)
        socket_path = os.path.join(root, "agency.sock")
        unixd_socket = os.path.join(root, "unixd.sock")
        daemon = subprocess.Popen(
            [unixd_binary, "--socket", unixd_socket],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            text=True, cwd=root)
        environment = os.environ.copy()
        environment.update({
            "JING_STATE_DIR": state,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": workspace,
            "JING_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_API_KEY": "test",
        })
        connect_with_retry(unixd_socket, time.monotonic() + 8).close()
        local = subprocess.Popen(
            [jing_binary, "--agency", socket_path, "--quit-after-ms",
             "60000"],
            env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        agent = None
        host_pid = 0
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 8)
            agent = Agent(sock)
            agent.call("session.hello",
                       {"protocol": "libliui-agency/0.1",
                        "profile": "agent"})
            wait_for(agent.snapshot,
                     lambda v: any(n.get("id") == "jing.window" for n in v),
                     time.monotonic() + 8, "window")
            database = sqlite3.connect(
                os.path.join(state, "jing.sqlite3"), timeout=5)
            try:
                hosts = [{"name": "box", "socket": unixd_socket}]
                database.execute(
                    "INSERT INTO app_settings(key, value, updated_at) "
                    "VALUES('remote_hosts', ?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET "
                    "value = excluded.value, updated_at = excluded.updated_at",
                    (json.dumps(hosts), int(time.time() * 1000)))
                database.commit()
            finally:
                database.close()

            # 1) A host window launched directly serves box and says so.
            host_agency = os.path.join(root, "host-agency.sock")
            direct = subprocess.Popen(
                [jing_binary, "--agency", host_agency, "--unix-host", "box",
                 "--quit-after-ms", "30000"],
                env=environment, stdout=subprocess.PIPE,
                stderr=subprocess.PIPE, text=True)
            try:
                sock2 = connect_with_retry(host_agency,
                                          time.monotonic() + 15)
                host = Agent(sock2)
                try:
                    host.call("session.hello",
                              {"protocol": "libliui-agency/0.1",
                               "profile": "agent"})
                    host_nodes = wait_for(
                        host.snapshot,
                        lambda v: any(n.get("id") == "jing.window" for n in v),
                        time.monotonic() + 10, "host window world")
                    host_window = next(
                        n for n in host_nodes if n.get("id") == "jing.window")
                    if "执行主机 box" not in str(
                            host_window.get("description", "")):
                        print(f"host window description lacks box: "
                              f"{host_window}", file=sys.stderr)
                        return 1
                    host.call("act", {"node": "jing.settings",
                                      "action": "invoke"})
                    host.call("act", {"node": "jing.settings.tab.hosts",
                                      "action": "invoke"})
                    host_nodes = wait_for(
                        host.snapshot,
                        lambda v: any(
                            n.get("id") == "jing.settings.hosts.item.1"
                            and n.get("state", {}).get("selected") is True
                            for n in v),
                        time.monotonic() + 8, "host tab selected box")
                    if not node_value(
                            host_nodes,
                            "jing.settings.hosts.current").startswith("box"):
                        print("host window hosts.current is not box",
                              file=sys.stderr)
                        return 1
                finally:
                    host.close()
            finally:
                direct.terminate()
                try:
                    direct.wait(timeout=3)
                except subprocess.TimeoutExpired:
                    direct.kill()

            # 2) Invoking the row in the local window spawns a box window.
            agent.call("act", {"node": "jing.settings",
                               "action": "invoke"})
            wait_for(agent.snapshot,
                     lambda v: any(n.get("id") == "jing.settings_panel"
                                   for n in v),
                     time.monotonic() + 8, "settings panel")
            agent.call("act", {"node": "jing.settings.tab.hosts",
                               "action": "invoke"})
            wait_for(
                agent.snapshot,
                lambda v: any(n.get("id") == "jing.settings.hosts.item.1"
                              for n in v)
                and any(n.get("id") == "jing.settings.hosts.item.0"
                        and n.get("state", {}).get("selected") is True
                        for n in v),
                time.monotonic() + 8, "hosts rows with local selected")
            agent.call("act", {"node": "jing.settings.hosts.item.1",
                               "action": "invoke"})
            lock = os.path.join(state, "jing-host-box.lock")
            deadline = time.monotonic() + 20
            cmdline = ""
            while time.monotonic() < deadline:
                if os.path.exists(lock):
                    text = Path(lock).read_text().strip()
                    if text and int(text) != local.pid:
                        candidate = int(text)
                        try:
                            cmdline = Path(
                                f"/proc/{candidate}/cmdline"
                            ).read_bytes().decode()
                        except OSError:
                            cmdline = ""
                        if ("--unix-host" in cmdline
                                and "box" in cmdline):
                            host_pid = candidate
                            break
                time.sleep(0.1)
            if host_pid == 0:
                print("host window did not take jing-host-box.lock",
                      file=sys.stderr)
                return 1
            status = node_value(agent.snapshot(), "jing.status")
            if "已打开主机 box 的窗口" not in status:
                print(f"unexpected status after opening host: {status!r}",
                      file=sys.stderr)
                return 1
            # The local window still serves the local machine.
            window = next(n for n in agent.snapshot()
                          if n.get("id") == "jing.window")
            if "执行主机" in str(window.get("description", "")):
                print(f"local window switched host: {window}",
                      file=sys.stderr)
                return 1
            host_current = node_value(agent.snapshot(),
                                      "jing.settings.hosts.current")
            if not host_current.startswith("本机"):
                print(f"local hosts.current is not 本机: {host_current!r}",
                      file=sys.stderr)
                return 1
            # 3) Second click: already running, reported in status, no error.
            agent.call("act", {"node": "jing.settings.hosts.item.1",
                               "action": "invoke"})
            time.sleep(0.3)
            status = node_value(agent.snapshot(), "jing.status")
            if "已在运行" not in status:
                print(f"unexpected status for running window: {status!r}",
                      file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            if host_pid:
                try:
                    os.kill(host_pid, signal.SIGTERM)
                except OSError:
                    pass
            local.terminate()
            try:
                local.wait(timeout=3)
            except subprocess.TimeoutExpired:
                local.kill()
            try:
                daemon.terminate()
                daemon.wait(timeout=3)
            except Exception:
                daemon.kill()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
