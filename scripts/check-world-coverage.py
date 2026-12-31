#!/usr/bin/env python3
"""Validate the static World projection coverage manifest.

This checks source wiring markers, named commands and CTest declarations. It
does not replace runtime Agency/AT-SPI tests and does not prove semantic
coverage of every control.
"""
from __future__ import annotations

import json
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def read(path: Path) -> str:
    try:
        return path.read_text(encoding="utf-8")
    except OSError as error:
        print(f"cannot read {path}: {error}", file=sys.stderr)
        sys.exit(2)


def main() -> int:
    manifest_path = ROOT / "docs" / "WORLD-COVERAGE.json"
    manifest = json.loads(read(manifest_path))
    if manifest.get("schema") != 1:
        print("unsupported WORLD-COVERAGE schema", file=sys.stderr)
        return 2
    test_blob = "\n".join(
        read(path)
        for path in [
            ROOT / "CMakeLists.txt",
            *sorted((ROOT / "tests").rglob("CMakeLists.txt")),
            *sorted((ROOT / "tests").rglob("*.py")),
        ]
    )
    failures = 0
    for app in manifest.get("apps", []):
        label = app.get("label", app.get("id", "?"))
        sources = app.get("sources", [app["source"]])
        if isinstance(sources, str):
            sources = [sources]
        missing_sources = [src for src in sources if not (ROOT / src).is_file()]
        if missing_sources:
            print(f"{label}: missing sources {missing_sources}", file=sys.stderr)
            failures += len(missing_sources)
            continue
        source_text = "\n".join(read(ROOT / src) for src in sources)
        missing = []
        for key in ("projection", "host", "input", "time", "render"):
            for marker in app.get(key, []):
                if marker not in source_text:
                    missing.append(f"{key}:{marker}")
        for command in app.get("commands", []):
            if f'.name = "{command}"' not in source_text:
                missing.append(f"command:{command}")
        for test in app.get("tests", []):
            if test not in test_blob:
                missing.append(f"test:{test}")
        state = "ok" if not missing else "MISSING"
        print(f"{label:<28} {state}")
        for item in missing:
            print(f"  missing {item}", file=sys.stderr)
            failures += 1
    if failures:
        print(f"world coverage check failed: {failures} missing items", file=sys.stderr)
        return 1
    print(f"world coverage check passed: {len(manifest.get('apps', []))} apps")
    return 0


if __name__ == "__main__":
    sys.exit(main())
