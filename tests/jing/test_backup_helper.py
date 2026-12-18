#!/usr/bin/env python3
"""Exercise the btrfs helper inside an unprivileged user namespace."""

from __future__ import annotations

import os
import shlex
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def filesystem_type(path: Path) -> str:
    result = subprocess.run(
        ["findmnt", "-n", "-o", "FSTYPE", "-T", str(path)],
        capture_output=True,
        text=True,
    )
    return result.stdout.strip() if result.returncode == 0 else ""


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_backup_helper.py <helper>", file=sys.stderr)
        return 2
    helper = Path(sys.argv[1]).resolve()
    home = Path.home()
    help_result = subprocess.run(
        [str(helper), "--help"],
        capture_output=True,
        text=True,
    )
    usage = help_result.stdout
    if (
        help_result.returncode != 0
        or "snapshot-prune" not in usage
        or "prune <snapshot-root>" not in usage
        or "serve <uid>" not in usage
    ):
        print(
            f"helper does not advertise snapshot-prune/prune: {usage!r}",
            file=sys.stderr,
        )
        return 1
    if shutil.which("unshare") is None or shutil.which("btrfs") is None:
        print("SKIP: unshare or btrfs is unavailable")
        return 0
    if filesystem_type(home) != "btrfs":
        print("SKIP: the home filesystem is not btrfs")
        return 0
    base = Path(tempfile.mkdtemp(prefix=".libliui-jing-helper-", dir=home))
    source = base / "source"
    snapshots = base / "snapshots"
    passwd = base / "passwd"
    client = base / "client.py"
    source.mkdir()
    lines = Path("/etc/passwd").read_text(encoding="utf-8").splitlines()
    mapped = []
    for line in lines:
        fields = line.split(":")
        if fields and fields[0] == "root":
            fields[5] = str(home)
            line = ":".join(fields)
        mapped.append(line)
    passwd.write_text("\n".join(mapped) + "\n", encoding="utf-8")
    client.write_text(
        r'''
import json
import socket
import sys
import time

socket_name = sys.argv[1].encode()

def call(obj):
    sock = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    sock.connect(b"\0" + socket_name)
    sock.sendall(json.dumps(obj).encode("utf-8") + b"\n")
    data = b""
    while not data.endswith(b"\n"):
        chunk = sock.recv(65536)
        if not chunk:
            break
        data += chunk
    sock.close()
    return json.loads(data.decode("utf-8"))

for attempt in range(100):
    try:
        ping = call({"ping": True})
        break
    except Exception:
        if attempt == 99:
            raise
        time.sleep(0.05)
if not ping.get("ok"):
    raise SystemExit(2)
result = call({"args": ["list", sys.argv[2]]})
if (
    not result.get("ok")
    or result.get("exit_code") != 0
    or sys.argv[3] not in result.get("output", "")
):
    raise SystemExit(3)
if not call({"shutdown": True}).get("ok"):
    raise SystemExit(4)
''',
        encoding="utf-8",
    )

    quote = shlex.quote
    script = f"""
set -e
mount --bind {quote(str(passwd))} /etc/passwd
export PKEXEC_UID=0
if {quote(str(helper))} snapshot {quote(str(source))} {quote(str(snapshots))} manual >/dev/null 2>&1; then
    echo "snapshot unexpectedly accepted a non-subvolume" >&2
    exit 20
fi
{quote(str(helper))} ensure-subvolume {quote(str(source))} >/dev/null
{quote(str(helper))} snapshot {quote(str(source))} {quote(str(snapshots))} manual
{quote(str(helper))} list {quote(str(snapshots))}
"""
    try:
        result = subprocess.run(
            [
                "unshare",
                "-Ur",
                "--mount",
                "--propagation",
                "private",
                "bash",
                "-c",
                script,
            ],
            capture_output=True,
            text=True,
            timeout=30,
        )
        if result.returncode != 0:
            combined = (result.stdout + result.stderr).strip()
            if (
                "权限不足" in combined
                or "Operation not permitted" in combined
                or "unshare failed" in combined
            ):
                print("SKIP: user namespaces or bind mounts are unavailable")
                return 0
            print(f"helper integration failed: {combined}", file=sys.stderr)
            return 1
        output = result.stdout.splitlines()
        if len(output) < 2:
            print(f"unexpected helper output: {output!r}", file=sys.stderr)
            return 1
        snapshot = Path(output[0].strip())
        listed = output[1].strip()
        if not snapshot.is_dir() or snapshot.name != listed:
            print(
                f"snapshot listing mismatch: {snapshot!r} / {listed!r}",
                file=sys.stderr,
            )
            return 1
        if snapshot.stat().st_ino != 256:
            print("snapshot destination is not a btrfs subvolume",
                  file=sys.stderr)
            return 1
        print("backup helper: ensure-subvolume, snapshot, list verified")
        daemon_script = f"""
set -e
mount --bind {quote(str(passwd))} /etc/passwd
export PKEXEC_UID=0
{quote(str(helper))} serve 0 15 >/dev/null 2>&1 &
daemon=$!
python3 {quote(str(client))} {quote("libliui-jing-backup-0")} {quote(str(snapshots))} {quote(snapshot.name)}
wait $daemon
"""
        daemon_result = subprocess.run(
            [
                "unshare",
                "-Ur",
                "--mount",
                "--propagation",
                "private",
                "bash",
                "-c",
                daemon_script,
            ],
            capture_output=True,
            text=True,
            timeout=30,
        )
        if daemon_result.returncode != 0:
            print(
                "helper daemon integration failed: "
                + (daemon_result.stdout + daemon_result.stderr).strip(),
                file=sys.stderr,
            )
            return 1
        print("backup helper: serve ping/list/shutdown verified")
        return 0
    finally:
        if snapshots.exists():
            for child in snapshots.iterdir():
                try:
                    child.rmdir()
                except OSError:
                    pass
        for directory in (snapshots, source):
            if directory.exists():
                try:
                    directory.rmdir()
                except OSError:
                    pass
        if passwd.exists():
            try:
                passwd.unlink()
            except OSError:
                pass
        if client.exists():
            try:
                client.unlink()
            except OSError:
                pass
        if base.exists():
            try:
                base.rmdir()
            except OSError:
                pass


if __name__ == "__main__":
    raise SystemExit(main())
