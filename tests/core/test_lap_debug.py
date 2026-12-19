#!/usr/bin/env python3
"""Smoke test for the optional GDB debug sidecar of lap."""

from __future__ import annotations

import json
import os
import shutil
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_lap_debug.py <lap> <recipe-app>", file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    if shutil.which("gdb") is None:
        print("SKIP: gdb not installed")
        return 0
    lap = sys.argv[1]
    app = sys.argv[2]
    with tempfile.TemporaryDirectory(prefix="libliui-lap-debug-") as directory:
        socket_path = os.path.join(directory, "app.sock")
        capture = Path(directory) / "debug.png"
        process = subprocess.Popen(
            [app, "--agency", socket_path],
            stdin=subprocess.DEVNULL,
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            deadline = time.monotonic() + 12
            while not os.path.exists(socket_path) and time.monotonic() < deadline:
                if process.poll() is not None:
                    print(process.stderr.read(), file=sys.stderr)
                    print("recipe app exited before LAP socket",
                          file=sys.stderr)
                    return 1
                time.sleep(0.05)
            if not os.path.exists(socket_path):
                print("recipe app did not open its LAP socket",
                      file=sys.stderr)
                return 1
            result = subprocess.run(
                [
                    lap,
                    "debug",
                    "--pid",
                    str(process.pid),
                    "--socket",
                    socket_path,
                    "--capture",
                    str(capture),
                    "--pretty",
                ],
                capture_output=True,
                text=True,
                timeout=60,
            )
            if result.returncode != 0:
                print(result.stderr, file=sys.stderr)
                print("lap debug failed", file=sys.stderr)
                return 1
            payload = json.loads(result.stdout)
            if not payload.get("ok"):
                print(f"lap debug was not ok: {payload}", file=sys.stderr)
                return 1
            process_info = payload.get("process", {})
            if int(process_info.get("pid", 0)) != process.pid:
                print("lap debug reported the wrong PID", file=sys.stderr)
                return 1
            snapshot = payload.get("lap", {}).get("snapshot", {})
            if not snapshot.get("nodes"):
                print("lap debug returned no World nodes", file=sys.stderr)
                return 1
            gdb = payload.get("gdb", {})
            backtrace = gdb.get("backtrace", "")
            if not gdb.get("ok") or not ("#0" in backtrace or "Thread" in backtrace):
                print(f"GDB backtrace unavailable: {gdb}", file=sys.stderr)
                return 1
            if not capture.exists() or not capture.read_bytes().startswith(
                    b"\x89PNG\r\n\x1a\n"):
                print("lap debug did not write a PNG capture",
                      file=sys.stderr)
                return 1
        finally:
            process.terminate()
            try:
                process.wait(timeout=3)
            except subprocess.TimeoutExpired:
                process.kill()
    return 0


if __name__ == "__main__":
    sys.exit(main())
