#!/usr/bin/env python3
"""FE-11 contract & layout-snapshot consistency acceptance for Jing World/LAP.

Verifies against a real --agency window with isolated JING_STATE_DIR and fake model:
1. FE-00 core stable World IDs exist with valid bounds.
2. Clicking the center of a node's World bounds via real pointer injection drives
   the on-screen widget (proving screen drawing and World bounds agree).
3. Menu/panel dynamic ID families and settings sub-tabs expose their contracted IDs.
4. External actions and commands (wish.submit, session.new, permission.set, model.set,
   session.list) execute; all FE-00 commands are registered (no "unknown command").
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

from test_jing_agency import Agent, connect_with_retry, wait_for

EXPECTED_COMMANDS = [
    "wish.submit", "wish.cancel",
    "approval.allow", "approval.deny", "approval.allow_turn", "approval.remember",
    "session.new", "session.open", "session.list",
    "session.fork", "session.fork_from", "session.export",
    "session.search", "session.read", "artifact.read",
    "model.set", "permission.set",
    "desktop.windows", "desktop.activate_window",
]


class Handler(BaseHTTPRequestHandler):
    def log_message(self, *args):
        pass

    def do_GET(self):
        body = json.dumps({"object": "list", "data": [{"id": "deepseek-flash"}]}).encode()
        self.send_response(200)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def do_POST(self):
        length = int(self.headers.get("Content-Length", "0"))
        _ = json.loads(self.rfile.read(length))
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Connection", "close")
        self.end_headers()
        chunk = {"choices": [{"index": 0, "delta": {"content": "契约测试回复完成"}}]}
        self.wfile.write(b"data: " + json.dumps(chunk, ensure_ascii=False).encode() + b"\n\n")
        fin = {"choices": [{"index": 0, "delta": {}, "finish_reason": "stop"}]}
        self.wfile.write(b"data: " + json.dumps(fin).encode() + b"\n\n")
        self.wfile.write(b"data: [DONE]\n\n")
        self.wfile.flush()


def by_id(nodes, nid):
    for n in nodes:
        if n.get("id") == nid:
            return n
    return None


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_contract.py <jing>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0

    server = ThreadingHTTPServer(("127.0.0.1", 0), Handler)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    endpoint = f"http://127.0.0.1:{server.server_port}/chat/completions"

    with tempfile.TemporaryDirectory(prefix="jing-fe11-contract-") as tmp:
        sock_path = os.path.join(tmp, "agency.sock")
        env = dict(
            os.environ,
            JING_STATE_DIR=os.path.join(tmp, "state"),
            JING_WORKSPACE=os.path.join(tmp, "ws"),
            JING_ENDPOINT=endpoint,
            JING_API_KEY="contract-key",
            JING_MODEL="deepseek-flash",
            JING_DESKTOP_NOTIFY="0",
        )
        proc = subprocess.Popen(
            [sys.argv[1], "--agency", sock_path, "--quit-after-ms", "45000"],
            env=env,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        agent = None
        try:
            agent = Agent(connect_with_retry(sock_path, time.monotonic() + 10))
            agent.call("session.hello", {"protocol": "libliui-agency/0.2", "profile": "agent"})
            wait_for(
                agent.snapshot,
                lambda ns: by_id(ns, "jing.window") is not None and by_id(ns, "jing.wish") is not None,
                time.monotonic() + 10,
                "main window ready",
            )

            def node(nid):
                return by_id(agent.snapshot(), nid)

            def must_exist(ids, label):
                ns = agent.snapshot()
                missing = [i for i in ids if by_id(ns, i) is None]
                if missing:
                    print(f"FAIL [{label}] missing IDs: {missing}", file=sys.stderr)
                    return False
                for nid in ids:
                    b = by_id(ns, nid)["bounds"]
                    if len(b) != 4 or b[2] < 0 or b[3] < 0:
                        print(f"FAIL invalid bounds for {nid}: {b}", file=sys.stderr)
                        return False
                return True

            # 1. Always-present core FE-00 IDs
            core_ids = [
                "jing.window", "jing.new_chat", "jing.settings", "jing.permission",
                "jing.model", "jing.send", "jing.chat", "jing.log", "jing.status",
                "jing.wish", "jing.session", "jing.search", "jing.desktop_control",
                "jing.jobs", "jing.right.collapse",
            ]
            if not must_exist(core_ids, "always-present core IDs"):
                return 1
            print("[PASS] core stable IDs present with valid bounds")

            # Helper: real pointer click at node's World bounds center
            def click_node(nid):
                b = node(nid)["bounds"]
                cx, cy = b[0] + b[2] * 0.5, b[1] + b[3] * 0.5
                for ev in (
                    {"type": "pointer", "phase": "move", "x": cx, "y": cy},
                    {"type": "pointer", "phase": "press", "button": "left", "x": cx, "y": cy},
                    {"type": "pointer", "phase": "release", "button": "left", "x": cx, "y": cy},
                ):
                    agent.call("input.inject", {"event": ev})
                    time.sleep(0.04)

            # 2. Screen-vs-World rect consistency proven by clicking World bounds centers
            click_node("jing.wish")
            wait_for(agent.snapshot, lambda ns: by_id(ns, "jing.wish")["state"]["focused"] is True,
                     time.monotonic() + 5, "wish focused by clicking its World bounds center")

            click_node("jing.permission")
            wait_for(agent.snapshot, lambda ns: by_id(ns, "jing.permission_menu") is not None,
                     time.monotonic() + 5, "permission menu opened by bounds click")
            # permission menu family IDs
            for m in ("read_only", "workspace_write", "full_access"):
                assert by_id(agent.snapshot(), f"jing.permission.{m}") is not None, f"missing jing.permission.{m}"
            agent.call("input.inject", {"event": {"type": "key", "phase": "press", "key": "Escape"}})
            time.sleep(0.2)

            click_node("jing.model")
            wait_for(agent.snapshot, lambda ns: by_id(ns, "jing.model_menu") is not None,
                     time.monotonic() + 5, "model menu opened by bounds click")
            ns = agent.snapshot()
            assert any(n["id"].startswith("jing.model_option.") for n in ns), "missing model_option items"
            assert any(n["id"].startswith("jing.effort_option.") for n in ns), "missing effort_option items"
            agent.call("input.inject", {"event": {"type": "key", "phase": "press", "key": "Escape"}})
            time.sleep(0.2)
            print("[PASS] clicking World bounds centers drives screen widgets (layout snapshot consistent)")

            # 3. Settings tabs & contracted sub-IDs
            click_node("jing.settings")
            wait_for(agent.snapshot, lambda ns: by_id(ns, "jing.settings_panel") is not None,
                     time.monotonic() + 5, "settings panel opened by bounds click")
            tab_ids = [f"jing.settings.tab.{k}" for k in ("account", "workspace", "hosts", "backup", "recovery")]
            if not must_exist(tab_ids + ["jing.settings.close"], "settings tabs & close"):
                return 1

            agent.call("act", {"node": "jing.settings.tab.account", "action": "invoke"})
            if not must_exist([
                "jing.settings.auth_mode.auto", "jing.settings.auth_mode.account",
                "jing.settings.auth_mode.key", "jing.settings.web_chat", "jing.settings.account.action",
            ], "account settings sub-ids"):
                return 1

            agent.call("act", {"node": "jing.settings.tab.workspace", "action": "invoke"})
            if not must_exist(["jing.settings.workspace.pick", "jing.settings.workspace.path"], "workspace sub-ids"):
                return 1

            agent.call("act", {"node": "jing.settings.tab.hosts", "action": "invoke"})
            if not must_exist(["jing.settings.hosts.add", "jing.settings.hosts.remote_toggle", "jing.settings.hosts.current"], "hosts sub-ids"):
                return 1

            agent.call("act", {"node": "jing.settings.tab.backup", "action": "invoke"})
            if not must_exist([
                "jing.settings.backup.auto", "jing.settings.backup.history", "jing.settings.backup.pick",
                "jing.settings.backup.run", "jing.settings.backup.helper_cache",
            ], "backup sub-ids"):
                return 1

            agent.call("act", {"node": "jing.settings.tab.recovery", "action": "invoke"})
            # Either hint (no backups) or recovery operation buttons must be present
            ns = agent.snapshot()
            assert by_id(ns, "jing.settings.recovery.hint") is not None or by_id(ns, "jing.settings.recovery.restore_all") is not None, \
                "recovery tab lacks hint or restore controls"
            agent.call("input.inject", {"event": {"type": "key", "phase": "press", "key": "Escape"}})
            wait_for(agent.snapshot, lambda ns: by_id(ns, "jing.settings_panel") is None,
                     time.monotonic() + 5, "settings panel closed via Escape")
            print("[PASS] settings tabs & dynamic ID families match FE-00 contract")

            # 4. External actions & commands contract
            agent.call("command", {"name": "permission.set", "args": {"mode": "read_only"}})
            wait_for(agent.snapshot, lambda ns: by_id(ns, "jing.permission")["value"] == "可查看",
                     time.monotonic() + 5, "permission.set changed permission")
            agent.call("command", {"name": "permission.set", "args": {"mode": "workspace_write"}})

            agent.call("command", {"name": "model.set", "args": {"model": "deepseek-flash", "effort": "low"}})
            wait_for(agent.snapshot, lambda ns: "低" in by_id(ns, "jing.model").get("value", ""),
                     time.monotonic() + 5, "model.set changed effort to low")

            agent.call("command", {"name": "session.new", "args": {}})
            time.sleep(0.4)
            agent.call("command", {"name": "wish.submit", "args": {"text": "契约外部命令测试"}})
            wait_for(
                agent.snapshot,
                lambda ns: any(n["id"].startswith("jing.message.") and "契约测试回复完成" in str(n.get("value", "")) for n in ns),
                time.monotonic() + 10,
                "wish.submit completed fake model turn",
            )

            sl = agent.call("command", {"name": "session.list", "args": {}})
            assert "result" in sl, f"session.list failed: {sl}"

            # All FE-00 commands must be registered (no 'unknown command')
            unregistered = []
            for cmd_name in EXPECTED_COMMANDS:
                try:
                    agent.call("command", {"name": cmd_name, "args": {}})
                except RuntimeError as exc:
                    msg = str(exc)
                    if "unknown command" in msg:
                        unregistered.append(cmd_name)
            # Note: session.new/session.fork above may have created extra sessions (harmless in isolated tmp state)
            if unregistered:
                print(f"FAIL unregistered FE-00 commands: {unregistered}", file=sys.stderr)
                return 1
            print(f"[PASS] all {len(EXPECTED_COMMANDS)} FE-00 commands registered and core actions/commands work")

            print("Jing FE-11 contract & layout consistency test passed")
            return 0
        finally:
            if agent is not None:
                agent.close()
            proc.terminate()
            try:
                proc.wait(timeout=5)
            except subprocess.TimeoutExpired:
                proc.kill()
            server.shutdown()
            server.server_close()


if __name__ == "__main__":
    sys.exit(main())
