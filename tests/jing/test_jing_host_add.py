#!/usr/bin/env python3
"""Settings "主机" tab: 允许远程连接 switch + 新建远程连接 form.

Starts a local window, checks the switch defaults off, turns it on through
the World node, types an IP into the host input (World set_text), invokes
添加主机 (a fake ssh probe returns hostname/runtime/uid), and asserts the
host list / remote_hosts setting gain the probed entry; then deletes it
with the two-click confirmation.
"""

from __future__ import annotations

import json
import os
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


def node(nodes: list[dict], node_id: str) -> dict | None:
    for item in nodes:
        if item.get("id") == node_id:
            return item
    return None


def node_value(nodes: list[dict], node_id: str) -> str:
    item = node(nodes, node_id)
    return "" if item is None else str(item.get("value", ""))


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_host_add.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    binary = os.path.abspath(sys.argv[1])
    with tempfile.TemporaryDirectory(prefix="jing-host-add-") as root:
        state = os.path.join(root, "state")
        workspace = os.path.join(root, "workspace")
        os.makedirs(workspace)
        fake_ssh = os.path.join(root, "fake-ssh.sh")
        Path(fake_ssh).write_text(
            "#!/bin/sh\n"
            "printf 'fakebox\\n'\n"
            "printf '/run/user/2000\\n'\n"
            "printf '2000\\n'\n",
            encoding="utf-8",
        )
        os.chmod(fake_ssh, stat.S_IRWXU)
        socket_path = os.path.join(root, "agency.sock")
        environment = os.environ.copy()
        environment.update({
            "JING_STATE_DIR": state,
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": workspace,
            "JING_ENDPOINT": "http://127.0.0.1:1/unused",
            "JING_API_KEY": "test",
            "JING_REMOTE_SSH": fake_ssh,
        })
        process = subprocess.Popen(
            [binary, "--agency", socket_path, "--quit-after-ms", "60000"],
            env=environment, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True)
        agent = None
        try:
            sock = connect_with_retry(socket_path, time.monotonic() + 10)
            agent = Agent(sock)
            agent.call("session.hello",
                       {"protocol": "libliui-agency/0.2",
                        "profile": "agent"})
            wait_for(agent.snapshot,
                     lambda v: node(v, "jing.window") is not None,
                     time.monotonic() + 8, "window")
            agent.call("act", {"node": "jing.settings",
                               "action": "invoke"})
            wait_for(agent.snapshot,
                     lambda v: node(v, "jing.settings_panel") is not None,
                     time.monotonic() + 8, "settings panel")
            agent.call("act", {"node": "jing.settings.tab.hosts",
                               "action": "invoke"})
            nodes = wait_for(
                agent.snapshot,
                lambda v: node(v, "jing.settings.hosts.remote_toggle")
                is not None
                and node(v, "jing.settings.hosts.input") is not None
                and node(v, "jing.settings.hosts.add") is not None,
                time.monotonic() + 8, "hosts switch/form nodes")
            toggle = node(nodes, "jing.settings.hosts.remote_toggle")
            if toggle.get("value") != "关":
                print(f"switch should default off: {toggle}",
                      file=sys.stderr)
                return 1
            if "invoke" not in node(nodes, "jing.settings.hosts.add").get(
                    "actions", []):
                print("add button missing while switch off",
                      file=sys.stderr)
                return 1

            # switch on
            agent.call("act", {"node": "jing.settings.hosts.remote_toggle",
                               "action": "invoke"})
            nodes = wait_for(
                agent.snapshot,
                lambda v: node_value(v, "jing.settings.hosts.remote_toggle")
                == "开",
                time.monotonic() + 8, "switch on")

            # type target + add
            agent.call(
                "act",
                {"node": "jing.settings.hosts.input",
                 "action": "set_text",
                 "args": {"text": "192.168.50.9"}},
            )
            wait_for(
                agent.snapshot,
                lambda v: node_value(v, "jing.settings.hosts.input")
                == "192.168.50.9",
                time.monotonic() + 8, "host input text")
            agent.call("act", {"node": "jing.settings.hosts.add",
                               "action": "invoke"})
            nodes = wait_for(
                agent.snapshot,
                lambda v: node(v, "jing.settings.hosts.item.1") is not None
                and node(v, "jing.settings.hosts.item.1").get("name")
                == "fakebox",
                time.monotonic() + 15, "probed host row")
            item = node(nodes, "jing.settings.hosts.item.1")
            if item.get("name") != "fakebox":
                print(f"probed host name mismatch: {item}", file=sys.stderr)
                return 1
            value = str(item.get("value", ""))
            if value != "wrz@192.168.50.9":
                print(f"host ssh target mismatch: {item}", file=sys.stderr)
                return 1
            status = node_value(nodes, "jing.status")
            if "已探测主机 fakebox" not in status:
                print(f"unexpected status after add: {status!r}",
                      file=sys.stderr)
                return 1
            database = sqlite3.connect(
                os.path.join(state, "jing.sqlite3"), timeout=5)
            try:
                row = database.execute(
                    "SELECT value FROM app_settings "
                    "WHERE key = 'remote_connections_enabled'").fetchone()
                hosts_row = database.execute(
                    "SELECT value FROM app_settings "
                    "WHERE key = 'remote_hosts'").fetchone()
            finally:
                database.close()
            if not row or row[0] != "1":
                print(f"switch not persisted: {row}", file=sys.stderr)
                return 1
            hosts = json.loads(hosts_row[0]) if hosts_row else []
            if (
                len(hosts) != 1
                or hosts[0]["name"] != "fakebox"
                or hosts[0]["ssh"] != "wrz@192.168.50.9"
                or hosts[0]["remote_socket"]
                != "/run/user/2000/libliui/unix.sock"
                or not hosts[0]["socket"].endswith(
                    "/libliui/fakebox.sock")
            ):
                print(f"remote_hosts entry mismatch: {hosts}",
                      file=sys.stderr)
                return 1

            # delete: FE-10 起统一走 ui::Dialog 确认框（不再是旧 status 二次点击提示）
            agent.call("act",
                       {"node": "jing.settings.hosts.delete.0",
                        "action": "invoke"})
            wait_for(
                agent.snapshot,
                lambda v: node(v, "jing.confirm_dialog.ok") is not None,
                time.monotonic() + 8, "delete confirmation dialog")
            agent.call("act",
                       {"node": "jing.confirm_dialog.ok",
                        "action": "invoke"})
            wait_for(
                agent.snapshot,
                lambda v: node(v, "jing.settings.hosts.item.1") is None,
                time.monotonic() + 8, "host removed")
            database = sqlite3.connect(
                os.path.join(state, "jing.sqlite3"), timeout=5)
            try:
                hosts_row = database.execute(
                    "SELECT value FROM app_settings "
                    "WHERE key = 'remote_hosts'").fetchone()
            finally:
                database.close()
            if hosts_row and json.loads(hosts_row[0]):
                print(f"host still persisted: {hosts_row}",
                      file=sys.stderr)
                return 1
        finally:
            if agent is not None:
                agent.close()
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
