#!/usr/bin/env python3
"""Settings "主机" tab opens a remote-session client window per host.

Remote host mode is server/client: clicking a host in the local window's
settings starts another `libliui_jing --remote-session NAME` process that
attaches to the `--mode rpc` server on that host (JING_REMOTE_SSH wrapper in
this test) and keeps the local window on the local machine.

Checks:
  - a window started with `--remote-session box --agency ...` reports
    "远程会话 box" in its World window description and selects box in its
    "主机" tab;
  - clicking jing.settings.hosts.item.1 in the local window starts a new
    process with `--remote-session box` holding its own lock
    (jing-host-box.lock), leaves the local window on 本机, and a second
    click reports the window is already running.
"""

from __future__ import annotations

import json
import os
import signal
import sqlite3
import stat
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from testkit import Agent, connect_with_retry, wait_for


def node_value(nodes: list[dict], node_id: str) -> str:
    for node in nodes:
        if node.get("id") == node_id:
            return str(node.get("value", ""))
    return ""


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_host_windows.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="jing-host-windows-") as root:
        server_state = os.path.join(root, "server-state")
        server_ws = os.path.join(root, "server-workspace")
        client_state = os.path.join(root, "client-state")
        client_ws = os.path.join(root, "client-workspace")
        os.makedirs(server_ws)
        os.makedirs(client_ws)
        wrapper = os.path.join(root, "fake-ssh.sh")
        Path(wrapper).write_text(
            "#!/bin/sh\n"
            f"export JING_STATE_DIR='{server_state}'\n"
            f"export JING_WORKSPACE='{server_ws}'\n"
            f"exec '{binary}' --mode rpc\n",
            encoding="utf-8",
        )
        os.chmod(wrapper, stat.S_IRWXU)
        environment = os.environ.copy()
        environment.update({
            "JING_STATE_DIR": client_state,
            "JING_WORKSPACE": client_ws,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_API_KEY": "test",
            "JING_REMOTE_SSH": wrapper,
        })
        # Create the local state DB schema, then seed the host list (the
        # remote client window reads it from here, not from its mirror).
        subprocess.run(
            [binary, "--mode", "rpc"],
            input='{"id":1,"type":"shutdown"}\n',
            env=environment, capture_output=True, text=True, timeout=30)
        database = sqlite3.connect(
            os.path.join(client_state, "jing.sqlite3"), timeout=5)
        try:
            hosts = [{"name": "box", "socket": "/run/user/1000/none.sock"}]
            now_ms = int(time.time() * 1000)
            database.execute(
                "INSERT INTO app_settings(key, value, updated_at) "
                "VALUES('remote_hosts', ?, ?) "
                "ON CONFLICT(key) DO UPDATE SET "
                "value = excluded.value, updated_at = excluded.updated_at",
                (json.dumps(hosts), now_ms))
            database.execute(
                "INSERT INTO app_settings(key, value, updated_at) "
                "VALUES('remote_connections_enabled', '1', ?) "
                "ON CONFLICT(key) DO UPDATE SET "
                "value = excluded.value, updated_at = excluded.updated_at",
                (now_ms,))
            database.commit()
        finally:
            database.close()

        # 1) Direct remote-session window: shows it is the host's client.
        host_agency = os.path.join(root, "host-agency.sock")
        direct = subprocess.Popen(
            [binary, "--remote-session", "box", "--agency", host_agency,
             "--quit-after-ms", "30000"],
            env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        try:
            sock2 = connect_with_retry(host_agency,
                                       time.monotonic() + 15)
            host = Agent(sock2)
            try:
                host.call("session.hello",
                          {"protocol": "libliui-agency/0.3",
                           "profile": "agent"})
                host_nodes = wait_for(
                    host.snapshot,
                    lambda v: any(n.get("id") == "jing.window" for n in v),
                    time.monotonic() + 10, "host window world")
                host_window = next(
                    n for n in host_nodes if n.get("id") == "jing.window")
                if "远程会话 box" not in str(
                        host_window.get("description", "")):
                    print(f"host window description lacks remote session: "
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

        # 2) Local window: clicking the host row spawns a remote-session
        #    client window and keeps the local window on 本机.
        socket_path = os.path.join(root, "agency.sock")
        local = subprocess.Popen(
            [binary, "--agency", socket_path, "--quit-after-ms", "60000"],
            env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        agent = None
        host_pid = 0
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 10)
            agent = Agent(sock)
            agent.call("session.hello",
                       {"protocol": "libliui-agency/0.3",
                        "profile": "agent"})
            wait_for(agent.snapshot,
                     lambda v: any(n.get("id") == "jing.window" for n in v),
                     time.monotonic() + 8, "window")
            database = sqlite3.connect(
                os.path.join(client_state, "jing.sqlite3"), timeout=5)
            try:
                hosts = [{"name": "box", "socket": "/run/user/1000/none.sock"}]
                now_ms = int(time.time() * 1000)
                database.execute(
                    "INSERT INTO app_settings(key, value, updated_at) "
                    "VALUES('remote_hosts', ?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET "
                    "value = excluded.value, updated_at = excluded.updated_at",
                    (json.dumps(hosts), now_ms))
                database.execute(
                    "INSERT INTO app_settings(key, value, updated_at) "
                    "VALUES('remote_connections_enabled', '1', ?) "
                    "ON CONFLICT(key) DO UPDATE SET "
                    "value = excluded.value, updated_at = excluded.updated_at",
                    (now_ms,))
                database.commit()
            finally:
                database.close()
            agent.call("act", {"node": "jing.settings", "action": "invoke"})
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
            lock = os.path.join(client_state, "jing-host-box.lock")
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
                        if ("--remote-session" in cmdline
                                and "box" in cmdline):
                            host_pid = candidate
                            break
                time.sleep(0.1)
            if host_pid == 0:
                print("host client window did not start: "
                      f"{cmdline!r} status: "
                      f"{node_value(agent.snapshot(), 'jing.status')!r}",
                      file=sys.stderr)
                return 1
            status = node_value(agent.snapshot(), "jing.status")
            if "已打开主机 box 的窗口" not in status:
                print(f"unexpected status after opening host: {status!r}",
                      file=sys.stderr)
                return 1
            window = next(n for n in agent.snapshot()
                          if n.get("id") == "jing.window")
            if "远程会话" in str(window.get("description", "")):
                print(f"local window became remote: {window}",
                      file=sys.stderr)
                return 1
            if not node_value(
                    agent.snapshot(),
                    "jing.settings.hosts.current").startswith("本机"):
                print("local window hosts.current changed",
                      file=sys.stderr)
                return 1
            agent.call("act", {"node": "jing.settings.hosts.item.1",
                               "action": "invoke"})
            time.sleep(0.4)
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
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
