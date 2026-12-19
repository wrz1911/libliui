#!/usr/bin/env python3
"""Verify Jing's single-instance lock on a shared state directory."""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
import time


def run_rpc(jing, env, stdin):
    return subprocess.run(
        [jing, "--mode", "rpc"],
        env=env,
        stdin=stdin,
        stdout=subprocess.PIPE,
        stderr=subprocess.PIPE,
        text=True,
        timeout=15,
    )


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_instance.py <jing>", file=sys.stderr)
        return 2
    with tempfile.TemporaryDirectory(prefix="libliui-jing-instance-") as folder:
        state = os.path.join(folder, "state")
        env = os.environ.copy()
        env.update(
            {
                "JING_STATE_DIR": state,
                "JING_DESKTOP_NOTIFY": "0",
                "JING_WORKSPACE": os.path.join(folder, "workspace"),
                "JING_MODEL": "fake-model",
                "JING_API_KEY": "test-key",
            }
        )
        first = subprocess.Popen(
            [sys.argv[1], "--mode", "rpc"],
            env=env,
            stdin=subprocess.PIPE,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        try:
            lock_path = os.path.join(state, "jing.lock")
            deadline = time.monotonic() + 8
            while time.monotonic() < deadline:
                if os.path.exists(lock_path):
                    break
                if first.poll() is not None:
                    print(
                        "first Jing exited early: "
                        + first.stderr.read(),
                        file=sys.stderr,
                    )
                    return 1
                time.sleep(0.05)
            if not os.path.exists(lock_path):
                print("first Jing did not create jing.lock", file=sys.stderr)
                return 1
            with open(lock_path, "r", encoding="utf-8") as stream:
                owner = stream.read().strip()
            if owner != str(first.pid):
                print(
                    f"lock owner pid {owner!r} != {first.pid}",
                    file=sys.stderr,
                )
                return 1

            second = run_rpc(sys.argv[1], env, subprocess.DEVNULL)
            if second.returncode == 0:
                print("second Jing was not rejected", file=sys.stderr)
                return 1
            if "已在运行" not in second.stderr:
                print(
                    f"second Jing stderr unexpected: {second.stderr!r}",
                    file=sys.stderr,
                )
                return 1
        finally:
            if first.stdin is not None:
                first.stdin.close()
            try:
                first.wait(timeout=6)
            except subprocess.TimeoutExpired:
                first.kill()
                first.wait(timeout=4)

        third = run_rpc(sys.argv[1], env, subprocess.DEVNULL)
        if third.returncode != 0:
            print(
                f"third Jing failed after release: {third.stderr!r}",
                file=sys.stderr,
            )
            return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
