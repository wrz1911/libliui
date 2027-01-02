#!/usr/bin/env python3
"""FE-11 contract & layout-snapshot consistency acceptance for Jing (testkit).

Verifies with isolated JING_STATE_DIR, private VirtualKWinSandbox and fake model:
1. FE-00 core stable World IDs exist with valid bounds;
2. Clicking World bounds centers via real pointer injection drives widgets;
3. Menu/panel dynamic ID families and settings sub-tabs expose contracted IDs;
4. External actions/commands work and all FE-00 commands are registered.
"""

from __future__ import annotations

import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit import FakeModelServer, LapWorld, VirtualKWinSandbox

EXPECTED_COMMANDS = [
    "wish.submit", "wish.cancel",
    "approval.allow", "approval.deny", "approval.allow_turn", "approval.remember",
    "session.new", "session.open", "session.list",
    "session.fork", "session.fork_from", "session.export", "session.workspace",
    "session.search", "session.read", "artifact.read",
    "model.set", "permission.set",
    "desktop.windows", "desktop.activate_window",
]


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_contract.py <jing>", file=sys.stderr)
        return 2
    import os
    import subprocess

    try:
        with VirtualKWinSandbox() as sb, FakeModelServer(
            default_text="契约测试回复完成", models=["deepseek-flash"]
        ) as model, tempfile.TemporaryDirectory(prefix="jing-fe11-contract-") as tmp:
            sock_path = os.path.join(tmp, "agency.sock")
            env = sb.wrapped_env()
            env.update({
                "JING_STATE_DIR": os.path.join(tmp, "state"),
                "JING_WORKSPACE": os.path.join(tmp, "ws"),
                "JING_ENDPOINT": model.endpoint,
                "JING_API_KEY": "contract-key",
                "JING_MODEL": "deepseek-flash",
                "JING_DESKTOP_NOTIFY": "0",
            })
            proc = subprocess.Popen(
                [sys.argv[1], "--agency", sock_path, "--quit-after-ms", "45000"],
                env=env, stdin=subprocess.DEVNULL,
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
            )
            try:
                sb.assert_process_on_sandbox(proc.pid)
                with LapWorld(sock_path, timeout=15.0, connect_timeout=10.0) as w:
                    w.wait_for(lambda ns: w.node("jing.window", ns) and w.node("jing.wish", ns), timeout=10, desc="main window ready")

                    core_ids = [
                        "jing.window", "jing.new_chat", "jing.settings", "jing.permission",
                        "jing.model", "jing.send", "jing.chat", "jing.log", "jing.status",
                        "jing.wish", "jing.session", "jing.search", "jing.desktop_control",
                        "jing.jobs", "jing.right.collapse",
                    ]
                    w.assert_ids_present(core_ids, label="core FE-00 IDs")
                    print("[PASS] core stable IDs present with valid bounds")

                    w.click_node("jing.wish")
                    w.wait_node("jing.wish", match=lambda n: n.get("state", {}).get("focused") is True, timeout=5)
                    w.click_node("jing.permission")
                    w.wait_node("jing.permission_menu", timeout=5)
                    for m in ("read_only", "workspace_write", "full_access"):
                        assert w.node(f"jing.permission.{m}") is not None, f"missing jing.permission.{m}"
                    w.key("Escape")
                    w.wait_node("jing.permission_menu", present=False, timeout=5)

                    w.click_node("jing.model")
                    w.wait_node("jing.model_menu", timeout=5)
                    ns = w.nodes()
                    assert any(n["id"].startswith("jing.model_option.") for n in ns), "missing model_option items"
                    assert any(n["id"].startswith("jing.effort_option.") for n in ns), "missing effort_option items"
                    w.key("Escape")
                    w.wait_node("jing.model_menu", present=False, timeout=5)
                    print("[PASS] clicking World bounds centers drives screen widgets (layout snapshot consistent)")

                    w.click_node("jing.settings")
                    w.wait_node("jing.settings_panel", timeout=5)
                    tab_ids = [f"jing.settings.tab.{k}" for k in ("account", "workspace", "hosts", "backup", "recovery")]
                    w.assert_ids_present(tab_ids + ["jing.settings.close"], label="settings tabs & close")

                    tabs_to_check = [
                        ("account", ["jing.settings.auth_mode.auto", "jing.settings.auth_mode.account",
                                     "jing.settings.auth_mode.key", "jing.settings.web_chat", "jing.settings.account.action"]),
                        ("workspace", ["jing.settings.workspace.pick", "jing.settings.workspace.path"]),
                        ("hosts", ["jing.settings.hosts.add", "jing.settings.hosts.remote_toggle", "jing.settings.hosts.current"]),
                        ("backup", ["jing.settings.backup.auto", "jing.settings.backup.history", "jing.settings.backup.pick",
                                    "jing.settings.backup.run", "jing.settings.backup.helper_cache"]),
                    ]
                    for tab, ids in tabs_to_check:
                        w.act(f"jing.settings.tab.{tab}")
                        w.assert_ids_present(ids, label=f"{tab} settings sub-ids")

                    w.act("jing.settings.tab.recovery")
                    w.wait_for(
                        lambda s: w.node("jing.settings.recovery.hint", s) is not None or w.node("jing.settings.recovery.restore_all", s) is not None,
                        timeout=5, desc="recovery tab hint or restore controls",
                    )
                    w.key("Escape")
                    w.wait_node("jing.settings_panel", present=False, timeout=5)
                    print("[PASS] settings tabs & dynamic ID families match FE-00 contract")

                    w.command("permission.set", {"mode": "read_only"})
                    w.wait_value("jing.permission", "可查看", timeout=5)
                    w.command("permission.set", {"mode": "workspace_write"})
                    w.command("model.set", {"model": "deepseek-flash", "effort": "low"})
                    w.wait_for(lambda s: "低" in str((w.node("jing.model", s) or {}).get("value", "")), timeout=5, desc="effort low")

                    w.command("session.new", {})
                    import time
                    time.sleep(0.4)
                    sub = w.command("wish.submit", {"text": "契约外部命令测试"})
                    assert sub.get("submitted") is not False, f"wish.submit failed: {sub}"
                    w.wait_for(
                        lambda s: any(n["id"].startswith("jing.message.") and "契约测试回复完成" in str(n.get("value", "")) for n in s),
                        timeout=10, desc="fake model turn completed",
                    )
                    sl_raw = w.command("session.list", {}, raw=True)
                    assert isinstance(sl_raw, dict) and "result" in sl_raw, f"session.list failed: {sl_raw}"

                    unregistered = []
                    from testkit import JsonRpcError, LapError
                    for cmd_name in EXPECTED_COMMANDS:
                        try:
                            w.command(cmd_name, {})
                        except JsonRpcError as exc:
                            if "unknown command" in str(exc):
                                unregistered.append(cmd_name)
                        except LapError as exc:
                            if "unknown command" in str(exc):
                                unregistered.append(cmd_name)
                    assert not unregistered, f"unregistered FE-00 commands: {unregistered}"
                    print(f"[PASS] all {len(EXPECTED_COMMANDS)} FE-00 commands registered and core actions/commands work")
                    print("Jing FE-11 contract & layout consistency test passed")
            finally:
                if proc.poll() is None:
                    proc.terminate()
                    try:
                        proc.wait(timeout=5)
                    except subprocess.TimeoutExpired:
                        proc.kill()
                        proc.wait(timeout=5)
    except Exception as error:
        import traceback
        traceback.print_exc()
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
