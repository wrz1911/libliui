#!/usr/bin/env python3
"""Smoke test for lap's run/session/capture/stop commands."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import time
from pathlib import Path


def check_temp_cleanup(lap: str, app: str) -> bool:
    """lap stop --cleanup-temp removes the auto temp dir created by lap run."""
    with tempfile.TemporaryDirectory(prefix="libliui-lap-clean-") as directory:
        env = os.environ.copy()
        env["TMPDIR"] = directory
        run = subprocess.run(
            [lap, "run", "--app", app, "--timeout", "20"],
            env=env,
            capture_output=True,
            text=True,
            timeout=40,
        )
        if run.returncode != 0:
            print(run.stderr, file=sys.stderr)
            print("lap run with automatic temp dir failed", file=sys.stderr)
            return False
        try:
            launched = json.loads(run.stdout)
        except json.JSONDecodeError as error:
            print(f"lap run returned invalid JSON: {error}", file=sys.stderr)
            return False
        temp_dir = launched.get("temp_dir")
        pid_file = launched.get("pid_file")
        socket_path = launched.get("socket")
        if (
            not isinstance(temp_dir, str)
            or not Path(temp_dir).is_dir()
            or not isinstance(pid_file, str)
            or not isinstance(socket_path, str)
        ):
            print(f"lap run did not report an automatic temp dir: {launched}",
                  file=sys.stderr)
            return False
        try:
            called = subprocess.run(
                [lap, "call", "describe", "--socket", socket_path],
                env=env,
                capture_output=True,
                text=True,
                timeout=30,
            )
            if called.returncode != 0:
                print(called.stderr, file=sys.stderr)
                print("lap call through automatic temp dir failed",
                      file=sys.stderr)
                return False
            stop = subprocess.run(
                [
                    lap,
                    "stop",
                    "--pid-file",
                    pid_file,
                    "--cleanup-temp",
                ],
                env=env,
                capture_output=True,
                text=True,
                timeout=30,
            )
            if stop.returncode != 0:
                print(stop.stderr, file=sys.stderr)
                print("lap stop --cleanup-temp failed", file=sys.stderr)
                return False
            try:
                stopped = json.loads(stop.stdout)
            except json.JSONDecodeError as error:
                print(f"lap stop returned invalid JSON: {error}",
                      file=sys.stderr)
                return False
            if not stopped.get("temp_removed") or Path(temp_dir).exists():
                print(f"lap stop left the temp dir behind: {stopped}",
                      file=sys.stderr)
                return False
            return True
        finally:
            if Path(pid_file).exists():
                subprocess.run(
                    [lap, "stop", "--pid-file", pid_file],
                    env=env,
                    capture_output=True,
                    text=True,
                    timeout=30,
                )


def check_failed_run_cleanup(lap: str) -> bool:
    """A failed lap run removes its auto temp dir after printing diagnostics."""
    with tempfile.TemporaryDirectory(prefix="libliui-lap-fail-") as directory:
        env = os.environ.copy()
        env["TMPDIR"] = directory
        failed = subprocess.run(
            [lap, "run", "--app", "/bin/false", "--timeout", "1"],
            env=env,
            capture_output=True,
            text=True,
            timeout=15,
        )
        if failed.returncode == 0:
            print("lap run unexpectedly succeeded with /bin/false",
                  file=sys.stderr)
            return False
        leftovers = list(Path(directory).glob("libliui-lap-*"))
        if leftovers:
            print(f"failed lap run left temporary directories: {leftovers}",
                  file=sys.stderr)
            return False
        return True


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_lap_persistent.py <lap> <recipe-app>",
              file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    lap = sys.argv[1]
    app = sys.argv[2]
    if not check_temp_cleanup(lap, app):
        return 1
    if not check_failed_run_cleanup(lap):
        return 1
    with tempfile.TemporaryDirectory(prefix="libliui-lap-run-") as directory:
        socket_path = os.path.join(directory, "app.sock")
        pid_file = os.path.join(directory, "app.pid")
        capture = os.path.join(directory, "frame.png")
        session_capture = os.path.join(directory, "session-frame.png")
        run = subprocess.run(
            [
                lap, "run", "--app", app, "--socket", socket_path,
                "--pid-file", pid_file, "--timeout", "20",
            ],
            capture_output=True, text=True, timeout=40,
        )
        if run.returncode != 0:
            print(run.stderr, file=sys.stderr)
            print("lap run failed", file=sys.stderr)
            return 1
        launched = json.loads(run.stdout)
        if not {"observe", "render"} <= set(launched.get("capabilities", [])):
            print(f"unexpected capabilities: {launched}", file=sys.stderr)
            return 1
        if not os.path.exists(pid_file):
            print("lap run did not write a PID file", file=sys.stderr)
            return 1
        try:
            pid_state = json.loads(Path(pid_file).read_text(encoding="utf-8"))
        except (OSError, json.JSONDecodeError) as error:
            print(f"lap run wrote an unreadable PID state: {error}",
                  file=sys.stderr)
            return 1
        if (
            not isinstance(pid_state, dict)
            or pid_state.get("pid") != launched.get("pid")
            or not isinstance(pid_state.get("start_time_ticks"), int)
            or pid_state.get("socket") != socket_path
        ):
            print(f"lap run wrote incomplete PID state: {pid_state}",
                  file=sys.stderr)
            return 1
        stopped = False
        try:
            session_input = "\n".join([
                json.dumps({"method": "describe"}),
                json.dumps({"method": "observe.snapshot"}),
                json.dumps({"capture": session_capture}),
            ]) + "\n"
            session = subprocess.run(
                [lap, "session", "--socket", socket_path],
                input=session_input, capture_output=True, text=True,
                timeout=30,
            )
            if session.returncode != 0:
                print(session.stderr, file=sys.stderr)
                print("lap session failed", file=sys.stderr)
                return 1
            responses = [json.loads(line) for line in session.stdout.splitlines()
                         if line.strip()]
            if [item.get("method") for item in responses[:2]] != [
                "describe", "observe.snapshot"
            ]:
                print(f"unexpected session responses: {responses}",
                      file=sys.stderr)
                return 1
            if not responses[1].get("result", {}).get("nodes"):
                print("lapping session returned no World nodes",
                      file=sys.stderr)
                return 1
            if not responses[2].get("capture", {}).get("width") or \
                    not Path(session_capture).read_bytes().startswith(
                        b"\x89PNG\r\n\x1a\n"):
                print("lap session capture did not produce a PNG",
                      file=sys.stderr)
                return 1
            captured = subprocess.run(
                [lap, "capture", "--socket", socket_path,
                 "--output", capture],
                capture_output=True, text=True, timeout=30,
            )
            if captured.returncode != 0:
                print(captured.stderr, file=sys.stderr)
                print("lap capture failed", file=sys.stderr)
                return 1
            capture_info = json.loads(captured.stdout)
            if snapshot_dimensions(capture_info) <= 0 or not Path(capture).read_bytes().startswith(
                b"\x89PNG\r\n\x1a\n"
            ):
                print("lap capture produced no valid PNG", file=sys.stderr)
                return 1
            stop = subprocess.run(
                [lap, "stop", "--pid-file", pid_file],
                capture_output=True, text=True, timeout=30,
            )
            if stop.returncode != 0:
                print(stop.stderr, file=sys.stderr)
                print("lap stop failed", file=sys.stderr)
                return 1
            stopped = True
            if os.path.exists(pid_file):
                print("lap stop left the PID file behind", file=sys.stderr)
                return 1
        finally:
            if not stopped:
                subprocess.run(
                    [lap, "stop", "--pid-file", pid_file],
                    capture_output=True, text=True, timeout=30,
                )
        # The app should be gone (the PID file may be removed by stop).
        if stopped:
            time.sleep(0.05)
            try:
                os.kill(int(launched["pid"]), 0)
            except ProcessLookupError:
                pass
            except PermissionError:
                pass
            else:
                # A zombie or slow shutdown is still a leaked process for the test.
                return 1
    return 0


def snapshot_dimensions(capture: dict) -> int:
    value = capture.get("capture", {})
    return int(value.get("width", 0)) * int(value.get("height", 0))


if __name__ == "__main__":
    sys.exit(main())
