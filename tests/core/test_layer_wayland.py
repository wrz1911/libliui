#!/usr/bin/env python3
"""Run layer-shell Wayland test in an isolated virtual KWin sandbox."""

from __future__ import annotations

import subprocess
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from testkit.kwin_sandbox import ensure_isolated_display


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} <layer-test-binary>", file=sys.stderr)
        return 2
    ensure_isolated_display()
    proc = subprocess.run(
        [sys.argv[1], "--require-wayland"],
        stdin=subprocess.DEVNULL,
        timeout=25,
        check=False,
    )
    return proc.returncode


if __name__ == "__main__":
    raise SystemExit(main())
