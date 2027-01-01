#!/usr/bin/env python3
"""End-to-end file recovery through the Settings recovery tab."""

from __future__ import annotations

import os
import sqlite3
import subprocess
import sys
import tempfile
import time
from pathlib import Path

import os
import sys
sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
from testkit import Agent, connect_with_retry, wait_for


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_recovery.py <jing>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    binary = sys.argv[1]
    with tempfile.TemporaryDirectory(prefix="jing-recovery-ui-") as temporary:
        root = Path(temporary)
        state = root / "state"
        workspace = root / "workspace"
        repository = root / "backup.git"
        state.mkdir()
        workspace.mkdir()
        (workspace / "a.txt").write_text("one\n", encoding="utf-8")
        subprocess.run(
            ["git", "init", "--bare", str(repository)],
            check=True,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        subprocess.run(
            [
                "git", "-C", str(workspace),
                "--git-dir=" + str(repository),
                "--work-tree=" + str(workspace),
                "add", "-A",
            ],
            check=True,
        )
        subprocess.run(
            [
                "git", "-C", str(workspace),
                "--git-dir=" + str(repository),
                "--work-tree=" + str(workspace),
                "-c", "user.name=Jing", "-c", "user.email=jing@localhost",
                "commit", "-m", "backup",
            ],
            check=True,
            stdout=subprocess.DEVNULL,
        )
        commit = subprocess.check_output(
            ["git", "--git-dir=" + str(repository), "rev-parse", "HEAD"],
            text=True,
        ).strip()
        socket_path = str(root / "agency.sock")
        environment = os.environ.copy()
        environment.update(
            {
                "JING_STATE_DIR": str(state),
                "JING_DESKTOP_NOTIFY": "0",
                "JING_WORKSPACE": str(workspace),
                "JING_ENDPOINT": "http://127.0.0.1:1/unused",
                "JING_API_KEY": "test",
            }
        )
        process = subprocess.Popen(
            [
                binary,
                "--agency",
                socket_path,
                "--quit-after-ms",
                "30000",
            ],
            env=environment,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        agent = None
        try:
            connection = connect_with_retry(socket_path, time.monotonic() + 8)
            agent = Agent(connection)
            agent.call(
                "session.hello",
                {"protocol": "libliui-agency/0.3", "profile": "agent"},
            )
            wait_for(
                agent.snapshot,
                lambda nodes: any(
                    node.get("id") == "jing.window" for node in nodes
                ),
                time.monotonic() + 8,
                "window",
            )
            database = sqlite3.connect(str(state / "jing.sqlite3"))
            try:
                database.execute(
                    "INSERT INTO backups(kind, source, target, ref, "
                    "message, session_id, created_at) "
                    "VALUES('git', ?, ?, ?, ?, '', ?)",
                    (
                        str(workspace),
                        str(repository),
                        commit,
                        "ui backup",
                        int(time.time() * 1000),
                    ),
                )
                database.commit()
            finally:
                database.close()
            (workspace / "a.txt").write_text("two\n", encoding="utf-8")

            def click(x: float, y: float, delay: float = 0.35) -> None:
                for phase, payload in (
                    ("move", {}),
                    ("press", {"button": "left"}),
                    ("release", {"button": "left"}),
                ):
                    agent.call(
                        "input.inject",
                        {
                            "event": {
                                "type": "pointer",
                                "phase": phase,
                                "x": x,
                                "y": y,
                                **payload,
                            }
                        },
                    )
                time.sleep(delay)

            def click_node(nid: str, delay: float = 0.6) -> None:
                nodes = agent.snapshot()
                target = next((n for n in nodes if n.get("id") == nid), None)
                if target is None:
                    raise AssertionError(f"missing World node {nid}")
                b = target["bounds"]
                click(b[0] + b[2] * 0.5, b[1] + b[3] * 0.5, delay)

            # Locate controls via World bounds rather than hard-coded pixels (FE-04+ layout evolves).
            click_node("jing.settings", 1.0)
            click_node("jing.settings.tab.recovery", 0.8)
            click_node("jing.settings.recovery.backup.0", 1.0)
            # Select the first file row (default selection or toggle it on).
            try:
                click_node("jing.settings.recovery.file.0", 0.5)
            except AssertionError:
                pass
            click_node("jing.settings.recovery.restore_selected", 0.8)
            # FE-10 恢复覆盖确认对话框：确认后才执行覆盖恢复。
            wait_for(
                agent.snapshot,
                lambda nodes: any(n.get("id") == "jing.confirm_dialog.ok" for n in nodes),
                time.monotonic() + 8,
                "recovery overwrite confirmation dialog",
            )
            click_node("jing.confirm_dialog.ok", 1.0)
            deadline = time.monotonic() + 10
            while time.monotonic() < deadline:
                if (workspace / "a.txt").read_text(encoding="utf-8") == "one\n":
                    break
                time.sleep(0.1)
            if (workspace / "a.txt").read_text(encoding="utf-8") != "one\n":
                print("selected file was not restored", file=sys.stderr)
                return 1
            database = sqlite3.connect(
                "file:" + str(state / "jing.sqlite3") + "?mode=ro",
                uri=True,
            )
            try:
                operations = database.execute(
                    "SELECT tool, command, args, finished_at, "
                    "call_id, session_id "
                    "FROM operations WHERE tool = 'restore'"
                ).fetchall()
                pre_restore = database.execute(
                    "SELECT kind, ref FROM backups "
                    "WHERE message = 'pre-restore'"
                ).fetchall()
                backup_links = database.execute(
                    "SELECT role FROM backup_links "
                    "WHERE call_id = ? AND session_id = ?",
                    (operations[0][4], operations[0][5])
                    if operations else ("", ""),
                ).fetchall()
            finally:
                database.close()
            if (
                not operations
                or operations[0][0] != "restore"
                or not operations[0][3]
                or {row[0] for row in backup_links}
                != {"restored", "pre_restore"}
                or not pre_restore
                or pre_restore[0][0] != "git"
            ):
                print(
                    f"recovery ledger/safety backup missing: "
                    f"{operations!r} {pre_restore!r} "
                    f"{backup_links!r}",
                    file=sys.stderr,
                )
                return 1

            state_backup_root = root / "state-backups"
            state_backup_root.mkdir()
            (state / "blobs").mkdir(exist_ok=True)
            (state / "blobs" / "state-blob").write_text(
                "state blob\n", encoding="utf-8"
            )
            (state / "tools").mkdir(exist_ok=True)
            (state / "tools" / "state-tool.sh").write_text(
                "echo state\n", encoding="utf-8"
            )
            (state / "deepseek-account.json").write_text(
                '{"token":"not-backed-up"}\n', encoding="utf-8"
            )
            settings_database = sqlite3.connect(
                str(state / "jing.sqlite3")
            )
            try:
                now = int(time.time() * 1000)
                settings_database.execute(
                    "INSERT INTO app_settings(key, value, updated_at) "
                    "VALUES('state_backup_path', ?, ?) "
                    "ON CONFLICT(key) DO UPDATE SET "
                    "value = excluded.value, updated_at = excluded.updated_at",
                    (str(state_backup_root), now),
                )
                settings_database.commit()
            finally:
                settings_database.close()
            # Backup tab (state section) and its "立即备份" button (via World bounds).
            click_node("jing.settings.tab.backup", 0.8)
            click_node("jing.settings.state.run", 1.0)
            state_backup = None
            state_deadline = time.monotonic() + 10
            while time.monotonic() < state_deadline:
                query_database = sqlite3.connect(
                    "file:" + str(state / "jing.sqlite3") + "?mode=ro",
                    uri=True,
                )
                try:
                    state_backup = query_database.execute(
                        "SELECT target FROM backups "
                        "WHERE kind = 'state' ORDER BY id DESC LIMIT 1"
                    ).fetchone()
                finally:
                    query_database.close()
                if state_backup is not None:
                    break
                time.sleep(0.1)
            if state_backup is None:
                print("state backup was not created", file=sys.stderr)
                return 1
            state_backup_path = Path(state_backup[0])
            if (
                not (state_backup_path / "jing.sqlite3").is_file()
                or not (state_backup_path / "README.txt").is_file()
                or not (state_backup_path / "blobs" / "state-blob").is_file()
                or not (state_backup_path / "tools" / "state-tool.sh").is_file()
                or (state_backup_path / "deepseek-account.json").exists()
            ):
                print(
                    f"state backup contents mismatch: {state_backup_path}",
                    file=sys.stderr,
                )
                return 1
        finally:
            if agent is not None:
                agent.close()
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
                process.wait(timeout=3)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
