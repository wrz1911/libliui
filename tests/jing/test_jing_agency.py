#!/usr/bin/env python3
"""External Agent acceptance for Jing's World, model loop and tool approval (testkit)."""

from __future__ import annotations

import json
import os
import sqlite3
import subprocess
import sys
import tempfile
import time
import traceback
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit import (
    FakeModelServer,
    LapWorld,
    VirtualKWinSandbox,
    wait_sql_row,
)


def connect_unix_ready(path: str, timeout: float = 8.0) -> None:
    import socket
    deadline = time.monotonic() + timeout
    while time.monotonic() < deadline:
        s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
        s.settimeout(1.0)
        try:
            s.connect(path)
            s.close()
            return
        except OSError:
            s.close()
            time.sleep(0.03)
    raise TimeoutError(f"no Unix socket listener at {path}")


def tool_msg(call_id: str, name: str, arguments: dict) -> dict:
    return {"tool_calls": [{"id": call_id, "name": name, "arguments": arguments}]}


def make_model_handler(command: str, remote_file: str, remote_dir: str):
    file_stage = {"n": 0}

    def handler(request: dict, index: int, ctx: dict) -> dict:
        last_user = ""
        for item in reversed(request.get("messages", [])):
            if item.get("role") == "user":
                last_user = str(item.get("content", ""))
                break

        stage = None
        if "远端文件测试" in last_user:
            stage = file_stage["n"]
            file_stage["n"] += 1
        if stage == 0:
            return tool_msg("call-jing-remote-file-open", "fs_open", {
                "path": remote_file, "read": True, "write": True,
                "create": True, "truncate": True,
            })
        if stage == 1:
            return tool_msg("call-jing-remote-file-write", "fs_write", {
                "handle": "file-1", "offset": 0, "data": "remote-provider-ok",
            })
        if stage == 2:
            return tool_msg("call-jing-remote-file-read", "fs_read", {
                "handle": "file-1", "offset": 0, "length": 64,
            })
        if stage == 3:
            return tool_msg("call-jing-remote-file-list", "fs_list", {
                "path": remote_dir, "limit": 10,
            })
        if stage is not None:
            tool_text = "\n".join(
                str(m.get("content", "")) for m in request.get("messages", [])
                if m.get("role") == "tool"
            )
            ok = "remote-provider-ok" in tool_text and "remote-file.txt" in tool_text
            return {"content": "远端文件测试完成" if ok else "远端文件测试失败"}
        if "取消测试" in last_user:
            return tool_msg("call-jing-cancel", "shell", {"command": "printf cancel-ok"})
        if "排队消息恢复" in last_user:
            return {"content": "恢复完成"}
        if index == 1:
            return tool_msg("call-jing-e2e", "shell", {"command": command})
        content = "愿望已经执行。\n" + "\n".join(f"完成记录 {i}" for i in range(1, 81))
        return {"content": content}

    return handler


def run_case(jing_bin: str, unixd_bin: str | None) -> None:
    with VirtualKWinSandbox() as sb, tempfile.TemporaryDirectory(prefix="libliui-jing-agency-") as directory:
        socket_path = os.path.join(directory, "jing.sock")
        daemon_socket = os.path.join(directory, "unixd.sock")
        output_path = Path(directory) / "tool-result"
        command = f"printf e2e-ok; printf e2e-ok > {output_path}"
        remote_file = os.path.join(directory, "remote-file.txt")
        db_path = os.path.join(directory, "state", "jing.sqlite3")

        daemon = None
        if unixd_bin:
            daemon = subprocess.Popen(
                [unixd_bin, "--socket", daemon_socket],
                stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL,
                cwd=directory, start_new_session=True,
            )
            connect_unix_ready(daemon_socket, 8.0)

        model = FakeModelServer(handler=make_model_handler(command, remote_file, directory))
        env = sb.wrapped_env()
        env.update({
            "JING_ENDPOINT": model.endpoint,
            "JING_API_KEY": "test-key",
            "JING_MODEL": "deepseek-flash",
            "JING_STATE_DIR": os.path.join(directory, "state"),
            "JING_DESKTOP_NOTIFY": "0",
            "JING_WORKSPACE": os.path.join(directory, "workspace"),
        })
        args = [jing_bin, "--agency", socket_path, "--quit-after-ms", "60000"]
        if daemon is not None:
            args += ["--unix-socket", daemon_socket]

        err_file = open(os.path.join(directory, "jing-stderr.log"), "wb")
        process = subprocess.Popen(
            args, env=env, stdin=subprocess.DEVNULL,
            stdout=err_file, stderr=subprocess.STDOUT,
        )
        w: LapWorld | None = None
        try:
            sb.assert_process_on_sandbox(process.pid)
            w = LapWorld(socket_path, timeout=20.0, connect_timeout=10.0)
            hello = w.hello
            assert hello.get("app", {}).get("name") == "景", f"unexpected app: {hello}"
            assert hello.get("capabilities") == ["observe", "act", "input", "command", "time", "render"], (
                f"unexpected grant: {hello}"
            )

            w.wait_render_artifact(timeout=8)
            w.check_png(timeout=8)

            w.wait_node("jing.window", match=lambda n: n.get("role") == "window", timeout=8)
            w.wait_node("jing.wish", match=lambda n: {"focus", "set_text", "set_text_selection"} <= set(n.get("actions", [])), timeout=8)

            eight = ["jing.new_chat", "jing.fork", "jing.export", "jing.settings",
                     "jing.permission", "jing.model", "jing.desktop_control", "jing.send"]
            nodes = w.wait_for(
                lambda ns: all((w.node(i, ns) and "invoke" in w.node(i, ns).get("actions", [])) for i in eight)
                and w.node("jing.sessions", ns) is not None,
                timeout=8, desc="sidebar and composer World controls",
            )
            dc = w.node("jing.desktop_control", nodes)
            pc = w.node("jing.permission", nodes)
            assert (
                dc.get("name") == "屏幕和键鼠控制"
                and dc.get("value") == "关闭"
                and dc.get("state", {}).get("checked") is False
                and "invoke" in dc.get("actions", [])
                and dc["bounds"][0] < pc["bounds"][0]
            ), f"desktop control default state mismatch: {dc}"
            w.assert_no_overlap(["jing.desktop_control", "jing.permission", "jing.model", "jing.send"])
            assert any(str(n.get("id", "")).startswith("jing.session.") and n.get("id") != "jing.session" for n in nodes), (
                "Jing session list nodes missing"
            )

            # Settings panel & tabs
            w.act("jing.settings")
            w.wait_for(
                lambda ns: (w.node("jing.settings_panel", ns) or {}).get("role") == "dialog"
                and w.node("jing.settings.tab.workspace", ns) is not None,
                timeout=8, desc="settings panel nodes",
            )
            w.act("jing.settings.tab.workspace")
            w.wait_node("jing.settings.tab.workspace", match=lambda n: n.get("state", {}).get("selected") is True, timeout=8)
            w.wait_for(
                lambda ns: bool((w.node("jing.settings.workspace.path", ns) or {}).get("value"))
                and "invoke" in ((w.node("jing.settings.workspace.pick", ns) or {}).get("actions") or []),
                timeout=8, desc="workspace settings controls",
            )
            w.act("jing.settings.tab.hosts")
            hosts_nodes = w.wait_all(["jing.settings.hosts.item.0", "jing.settings.hosts.current"], timeout=8)
            if daemon is None:
                local_item = w.node("jing.settings.hosts.item.0", hosts_nodes)
                hosts_cur = w.node("jing.settings.hosts.current", hosts_nodes)
                assert local_item.get("state", {}).get("selected") is True and "本机" in hosts_cur.get("value", ""), (
                    f"hosts tab default should be 本机: {hosts_cur} {local_item}"
                )

            w.act("jing.settings.tab.backup")
            backup_auto = w.wait_node("jing.settings.backup.auto", timeout=8)
            original_auto = backup_auto.get("value")
            w.act("jing.settings.backup.auto")
            w.wait_for(lambda ns: (w.node("jing.settings.backup.auto", ns) or {}).get("value") != original_auto, timeout=8, desc="backup auto toggled")
            w.act("jing.settings.backup.auto")
            w.wait_for(lambda ns: (w.node("jing.settings.backup.auto", ns) or {}).get("value") == original_auto, timeout=8, desc="backup auto restored")

            for tab_key, expect_id in [
                ("hosts", "jing.settings.hosts.item.0"),
                ("backup", "jing.settings.snapshots.create"),
                ("backup", "jing.settings.state.root"),
                ("recovery", "jing.settings.recovery.hint"),
            ]:
                w.act("jing.settings.tab." + tab_key)
                w.wait_node(expect_id, timeout=8)

            w.act("jing.settings_panel", "close")
            w.wait_node("jing.settings_panel", present=False, timeout=8)
            w.act("jing.settings")
            w.wait_node("jing.settings_panel", timeout=8)
            w.key("Escape")
            w.wait_node("jing.settings_panel", present=False, timeout=8)

            # Permission & model menus
            for mode, label in [("read_only", "可查看"), ("workspace_write", "工作区内修改")]:
                w.act("jing.permission")
                w.wait_node("jing.permission_menu", timeout=8)
                w.act(f"jing.permission.{mode}")
                w.wait_value("jing.permission", label, timeout=8)

            w.act("jing.model")
            w.wait_all(["jing.model_menu", "jing.model_option.deepseek-flash"], timeout=8)
            w.act("jing.model_option.deepseek-flash")
            w.wait_value("jing.model", "deepseek-flash · 高", timeout=8)
            w.wait_node("jing.model_menu", present=False, timeout=8)

            assert w.command("permission.set", {"mode": "workspace_write"}).get("mode") == "workspace_write", "permission.set failed"
            assert w.command("model.set", {"model": "deepseek-flash", "effort": "high"}).get("model") == "deepseek-flash", "model.set failed"

            # Wish text, focus, selection, text and IME injection
            text0 = "来自外部 Agent 的愿望"
            w.act("jing.wish", "set_text", {"text": text0})
            w.wait_value("jing.wish", text0, timeout=8)
            w.act("jing.wish", "focus")
            w.wait_node("jing.wish", match=lambda n: n.get("state", {}).get("focused") is True, timeout=8)
            w.act("jing.wish", "set_text_selection", {"caret": 0, "anchor": 3})
            w.wait_node("jing.wish", match=lambda n: n.get("text", {}).get("caret") == 0 and n.get("text", {}).get("anchor") == 3, timeout=8)
            wb = len(text0.encode("utf-8"))
            w.act("jing.wish", "set_text_selection", {"caret": wb, "anchor": wb})
            w.wait_node("jing.wish", match=lambda n: n.get("text", {}).get("caret") == wb and n.get("text", {}).get("anchor") == wb, timeout=8)
            w.type_text("!")
            w.wait_value("jing.wish", text0 + "!", timeout=8)
            w.ime(preedit="ni", preedit_cursor=2)
            w.ime(commit="好")
            w.wait_value("jing.wish", text0 + "!好", timeout=8)

            assert not any(nid.startswith("jing.tab.") for nid in w.ids()), "legacy tab nodes still present"
            cmd_names = {c.get("name") for c in w.describe().get("commands", [])}
            assert {"wish.submit", "approval.allow", "approval.allow_turn", "approval.remember", "approval.deny"} <= cmd_names, (
                f"Jing commands missing: {cmd_names}"
            )

            # Submit wish, approve shell, verify streamed output and reply
            assert w.command("wish.submit", {"text": "外部提愿"}).get("submitted") is True, "wish.submit failed"
            w.wait_for(lambda ns: any(n["id"].startswith("jing.message.") and n.get("value") == "外部提愿" for n in ns), timeout=8, desc="user message")
            w.wait_node("jing.approval", match=lambda n: n.get("value") == command and "allow" in (n.get("actions") or []), timeout=8)
            w.wait_for(
                lambda ns: all(
                    (w.node(bid, ns) or {}).get("role") == "button"
                    and "invoke" in ((w.node(bid, ns) or {}).get("actions") or [])
                    for bid in ("jing.approval.allow", "jing.approval.deny", "jing.approval.allow_turn", "jing.approval.remember")
                ),
                timeout=8, desc="approval buttons",
            )
            w.act("jing.approval.allow")
            w.wait_for(
                lambda ns: any(n["id"].startswith("jing.message.") and n.get("name") == "shell · stdout" and n.get("value") == "e2e-ok" for n in ns),
                timeout=8, desc="streamed shell stdout",
            )
            w.wait_for(
                lambda ns: any(n["id"].startswith("jing.message.") and str(n.get("value", "")).startswith("愿望已经执行。") for n in ns),
                timeout=8, desc="assistant completion",
            )

            # Scrolling via wheel and page scroll actions
            chat_ns = w.wait_for(
                lambda ns: (w.node("jing.chat", ns) and (w.node("jing.chat", ns).get("numeric") or {}).get("max", 0) > 0),
                timeout=8, desc="scrollable chat node",
            )
            chat = w.node("jing.chat", chat_ns)
            cb = chat["bounds"]
            before_scroll = chat["numeric"]["value"]
            w.inject({"type": "pointer", "phase": "scroll", "x": cb[0] + cb[2] * 0.5, "y": cb[1] + cb[3] * 0.5, "scroll_y": -48.0, "wheel": True})
            w.wait_for(lambda ns: (w.node("jing.chat", ns).get("numeric") or {}).get("value", 0) < before_scroll, timeout=8, desc="wheel scroll")
            after_wheel = w.node("jing.chat")["numeric"]["value"]
            w.act("jing.chat", "scroll", {"type": 4})
            w.wait_for(lambda ns: (w.node("jing.chat", ns).get("numeric") or {}).get("value", 0) < after_wheel, timeout=8, desc="page up scroll")
            w.act("jing.chat", "scroll", {"type": 5})
            w.wait_for(lambda ns: (w.node("jing.chat", ns).get("numeric") or {}).get("value", 0) > 0, timeout=8, desc="page down scroll")

            assert output_path.exists(), "approved shell command did not run"
            operation = wait_sql_row(
                db_path,
                "SELECT tool, command, workspace_root, result_seq, pid, boot_id FROM operations ORDER BY id DESC LIMIT 1",
                pred=lambda r: bool(r[3]), timeout=8,
            )
            assert operation is not None, "operation ledger row missing"
            assert operation[0] == "shell" and operation[1] == command
            assert operation[2] == os.path.join(directory, "workspace") and operation[3]
            assert (unixd_bin is not None or operation[4]) and operation[5], f"operation ledger mismatch: {operation!r}"
            assert len(model.requests) == 2, f"unexpected model request count: {len(model.requests)}"

            # Session list / new / open / search / read
            session_data = w.command("session.list")
            original_session = session_data["current"]
            assert original_session and len(session_data["sessions"]) >= 1, f"session.list missing current: {session_data}"
            new_id = w.command("session.new")["id"]
            assert new_id and new_id != original_session, f"session.new failed: {new_id}"
            opened = w.command("session.open", {"id": original_session})
            assert opened.get("id") == original_session, f"session.open failed: {opened}"
            w.wait_node("jing.session", match=lambda n: n.get("description") == original_session, timeout=8)
            w.wait_for(lambda ns: any(n["id"].startswith("jing.message.") and n.get("value") == "外部提愿" for n in ns), timeout=8, desc="session history restored")

            hits = w.command("session.search", {"query": "外部提愿", "session_id": original_session}).get("hits", [])
            assert any(h.get("session_id") == original_session and h.get("seq") for h in hits), f"session.search no hit: {hits}"
            entries = w.command("session.read", {"session_id": original_session, "after_seq": 0, "limit": 10}).get("entries", [])
            assert any(e.get("text") == "外部提愿" for e in entries), f"session.read wrong entries: {entries}"
            external_seq = next(e.get("seq") for e in entries if e.get("text") == "外部提愿")

            # Cancel, queued message recovery and abort semantics
            assert w.command("wish.submit", {"text": "取消测试"}).get("submitted") is True
            w.wait_node("jing.approval", match=lambda n: n.get("value") == "printf cancel-ok", timeout=8)
            assert w.command("wish.submit", {"text": "排队消息恢复"}).get("submitted") is True
            assert w.command("wish.cancel").get("aborting") is True
            w.wait_value("jing.wish", "排队消息恢复", timeout=8)
            assert not any(n["id"].startswith("jing.message.") and n.get("value") == "排队消息恢复" for n in w.nodes()), (
                "queued message was committed before abort"
            )
            assert w.command("wish.submit", {"text": "排队消息恢复"}).get("submitted") is True
            w.wait_for(lambda ns: any(n["id"].startswith("jing.message.") and n.get("value") == "恢复完成" for n in ns), timeout=8, desc="turn after abort")

            # Search box FTS + pointer click jump
            w.act("jing.search", "focus")
            search_nodes = w.wait_node("jing.search", match=lambda n: n.get("state", {}).get("focused") is True, timeout=8)
            w.type_text("取消测试")
            w.wait_value("jing.search", "取消测试", timeout=8)
            w.wait_node("jing.search", match=lambda n: "FTS 搜索结果 1 条" in n.get("description", ""), timeout=8)
            w.wait_for(
                lambda ns: w.node("jing.search_results", ns) is not None
                and any(n["id"].startswith("jing.search_result.") for n in ns)
                and w.node("jing.sessions", ns) is None,
                timeout=8, desc="search result nodes",
            )
            w.wait_for(
                lambda ns: any(
                    n["id"].startswith("jing.search_result.")
                    and any(ch + " · 事件" in n.get("description", "") for ch in ("聊天", "控制流"))
                    for n in ns
                ),
                timeout=8, desc="search channel target description",
            )
            sb_bounds = search_nodes["bounds"] if isinstance(search_nodes, dict) else w.node("jing.search")["bounds"]
            rx, ry = sb_bounds[0] + 60.0, sb_bounds[1] + 42.0 + 30.0
            w.pointer_seq(rx, ry, [("move", {}), ("press", {"button": "left"}), ("release", {"button": "left"})])
            w.wait_value("jing.status", "已定位到搜索结果", timeout=8)

            # Fork from external_seq (strictly before selected entry)
            fork_data = w.command("session.fork_from", {"entry_seq": external_seq})
            assert fork_data.get("id") and fork_data["id"] != original_session and fork_data.get("prefill") == "外部提愿", (
                f"session.fork_from failed: {fork_data}"
            )
            fork_id = fork_data["id"]
            w.wait_node("jing.session", match=lambda n: n.get("description") == fork_id, timeout=8)
            w.wait_value("jing.wish", "外部提愿", timeout=8)
            fork_entries = w.command("session.read", {"session_id": fork_id, "after_seq": 0, "limit": 100})["entries"]
            assert not any(e.get("seq") >= external_seq for e in fork_entries), f"fork copied selected message: {fork_entries}"
            sessions = w.command("session.list")["sessions"]
            fork_summary = next((it for it in sessions if it.get("id") == fork_id), None)
            assert fork_summary is not None and fork_summary.get("parent_id") == original_session, f"fork parent missing: {fork_summary}"

            # Automatic git backup on turn completion
            backup_target = os.path.join(directory, "git-backup.git")
            (Path(directory) / "workspace").mkdir(parents=True, exist_ok=True)
            (Path(directory) / "workspace" / "backup-test.txt").write_text("automatic backup\n", encoding="utf-8")
            sdb = sqlite3.connect(db_path)
            try:
                now = int(time.time() * 1000)
                for k, v in (("git_backup_path", backup_target), ("git_backup_enabled", "1")):
                    sdb.execute(
                        "INSERT INTO app_settings(key, value, updated_at) VALUES(?, ?, ?) "
                        "ON CONFLICT(key) DO UPDATE SET value = excluded.value, updated_at = excluded.updated_at",
                        (k, v, now),
                    )
                sdb.commit()
            finally:
                sdb.close()
            w.command("wish.submit", {"text": "自动备份测试"})
            backup = wait_sql_row(
                db_path,
                "SELECT kind, target, source, ref FROM backups WHERE kind = 'git' ORDER BY id DESC LIMIT 1",
                timeout=10,
            )
            assert backup is not None and backup[1] == backup_target and backup[2] == os.path.join(directory, "workspace") and backup[3], (
                f"automatic git backup missing: {backup!r}"
            )
            inspected = subprocess.run(
                ["git", "--git-dir=" + backup_target, "show", backup[3] + ":backup-test.txt"],
                capture_output=True, text=True,
            )
            assert inspected.returncode == 0 and "automatic backup" in inspected.stdout, f"git backup content missing: {inspected.stderr}"

            if daemon is not None:
                assert w.command("wish.submit", {"text": "远端文件测试"}).get("submitted") is True
                deadline = time.monotonic() + 10
                while time.monotonic() < deadline:
                    if Path(remote_file).exists() and Path(remote_file).read_text(encoding="utf-8") == "remote-provider-ok":
                        break
                    time.sleep(0.05)
                else:
                    raise AssertionError("remote unixd file tools did not create expected file content")
                w.wait_for(
                    lambda ns: any(n["id"].startswith("jing.message.") and n.get("value") == "远端文件测试完成" for n in ns),
                    timeout=8, desc="remote file tool completion",
                )
        except Exception:
            err_log = Path(directory) / "jing-stderr.log"
            if err_log.exists():
                tail = err_log.read_text(encoding="utf-8", errors="replace")[-3000:]
                if tail.strip():
                    print("--- jing stderr tail ---\n" + tail, file=sys.stderr)
            raise
        finally:
            if w is not None:
                w.close()
            model.close()
            for p in (process, daemon):
                if p is not None and p.poll() is None:
                    p.terminate()
                    try:
                        p.wait(timeout=3)
                    except subprocess.TimeoutExpired:
                        p.kill()
                        p.wait(timeout=3)
            err_file.close()


def main() -> int:
    if len(sys.argv) not in (2, 3):
        print("usage: test_jing_agency.py <jing> [<libliui-unixd>]", file=sys.stderr)
        return 2
    try:
        run_case(sys.argv[1], sys.argv[2] if len(sys.argv) == 3 else None)
    except Exception:
        traceback.print_exc()
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
