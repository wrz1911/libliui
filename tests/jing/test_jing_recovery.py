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

from test_jing_agency import Agent, connect_with_retry, wait_for


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_recovery.py <jing>", file=sys.stderr)
        return 2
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
                {"protocol": "libliui-agency/0.1", "profile": "agent"},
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

            # Default settings window geometry and tab positions.
            click(100.0, 725.0, 1.0)
            click(794.0, 173.0, 0.8)
            click(300.0, 287.0, 1.0)
            click(300.0, 287.0, 0.5)
            click(384.0, 545.0, 1.0)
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
                    "SELECT tool, command, args, finished_at "
                    "FROM operations WHERE tool = 'restore'"
                ).fetchall()
                pre_restore = database.execute(
                    "SELECT kind, ref FROM backups "
                    "WHERE message = 'pre-restore'"
                ).fetchall()
            finally:
                database.close()
            if (
                not operations
                or operations[0][0] != "restore"
                or not operations[0][3]
                or not pre_restore
                or pre_restore[0][0] != "git"
            ):
                print(
                    f"recovery ledger/safety backup missing: "
                    f"{operations!r} {pre_restore!r}",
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
