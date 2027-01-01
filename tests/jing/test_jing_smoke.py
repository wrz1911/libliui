#!/usr/bin/env python3
"""Start Jing with a local OpenAI-compatible fake model and one wish (testkit)."""

from __future__ import annotations

import os
import subprocess
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit import FakeModelServer, VirtualKWinSandbox


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_smoke.py <jing>", file=sys.stderr)
        return 2
    try:
        with VirtualKWinSandbox() as sb, FakeModelServer(default_text="我听见了你的愿望。") as model:
            with tempfile.TemporaryDirectory(prefix="libliui-jing-smoke-") as state:
                env = sb.wrapped_env()
                env.update({
                    "JING_ENDPOINT": model.endpoint,
                    "JING_API_KEY": "test-key",
                    "JING_MODEL": "fake-model",
                    "JING_STATE_DIR": state,
                    "JING_DESKTOP_NOTIFY": "0",
                    "JING_WORKSPACE": os.path.join(state, "workspace"),
                })
                proc = subprocess.Popen(
                    [sys.argv[1], "--wish", "你好，景", "--quit-after-ms", "2500"],
                    env=env,
                    stdin=subprocess.DEVNULL,
                    stdout=subprocess.PIPE,
                    stderr=subprocess.PIPE,
                    text=True,
                )
                try:
                    # Prove child runs on the virtual sandbox display, never wayland-1.
                    sb.assert_process_on_sandbox(proc.pid)
                    out, err = proc.communicate(timeout=20)
                finally:
                    if proc.poll() is None:
                        proc.kill()
                        proc.wait(timeout=5)
                assert proc.returncode == 0, f"Jing exited {proc.returncode}: {err[-800:]}"
                assert model.requests, "Jing did not send a model request"
                first = model.requests[0]["body"]
                assert first.get("tools") and first.get("model") == "fake-model", (
                    f"unexpected first model request model/tools: {first.get('model')}"
                )
    except Exception as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
