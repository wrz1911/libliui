#!/usr/bin/env python3
"""Smoke test for the local LAP client through a real reference app."""

from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
from pathlib import Path


def main() -> int:
    if len(sys.argv) != 3:
        print("usage: test_lap_client.py <lap> <ui-preview-app>",
              file=sys.stderr)
        return 2
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    lap = sys.argv[1]
    app = sys.argv[2]
    with tempfile.TemporaryDirectory(prefix="libliui-lap-test-") as directory:
        capture = Path(directory) / "window.png"
        result = subprocess.run(
            [
                lap,
                "probe",
                "--app",
                app,
                "--timeout",
                "20",
                "--capture",
                str(capture),
            ],
            capture_output=True,
            text=True,
            timeout=40,
        )
        if result.returncode != 0:
            print(result.stderr, file=sys.stderr)
            print("lap probe failed", file=sys.stderr)
            return 1
        probe = json.loads(result.stdout)
        if probe.get("protocol") != "libliui-agency/0.2":
            print(f"unexpected protocol: {probe.get('protocol')}",
                  file=sys.stderr)
            return 1
        capabilities = probe.get("capabilities", [])
        if not {"observe", "render"} <= set(capabilities):
            print(f"missing LAP capabilities: {capabilities}", file=sys.stderr)
            return 1
        summary = probe.get("summary", {})
        if int(summary.get("node_count", 0)) <= 0 or "roles" not in summary:
            print(f"compact probe summary missing node stats: {probe}", file=sys.stderr)
            return 1
        if "snapshot" in probe or "describe" in probe:
            print("compact probe unexpectedly embedded full snapshot/describe", file=sys.stderr)
            return 1
        full = subprocess.run(
            [lap, "probe", "--app", app, "--timeout", "20", "--full"],
            capture_output=True,
            text=True,
            timeout=40,
        )
        if full.returncode != 0:
            print(full.stderr, file=sys.stderr)
            print("lap probe --full failed", file=sys.stderr)
            return 1
        full_probe = json.loads(full.stdout)
        snapshot = full_probe.get("snapshot", {})
        if not snapshot.get("nodes"):
            print("lap probe --full returned no World nodes", file=sys.stderr)
            return 1
        capture_meta = probe.get("capture", {})
        if int(capture_meta.get("width", 0)) <= 0 or \
                int(capture_meta.get("height", 0)) <= 0:
            print("lap probe returned no frame dimensions", file=sys.stderr)
            return 1
        if not capture.exists() or not capture.read_bytes().startswith(
                b"\x89PNG\r\n\x1a\n"):
            print("lap probe did not write a PNG capture", file=sys.stderr)
            return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
