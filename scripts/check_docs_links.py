#!/usr/bin/env python3
"""Check relative Markdown links in the repository."""

from __future__ import annotations

import re
import sys
from pathlib import Path

LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)")


def main() -> int:
    root = Path(__file__).resolve().parent.parent
    def is_source_doc(path: Path) -> bool:
        rel = path.relative_to(root)
        parts = rel.parts
        if any(part == "build" or part.startswith("build-") or part.startswith("cmake-build-") for part in parts[:-1]):
            return False
        if len(parts) >= 4 and parts[:3] == ("packaging", "arch", "src"):
            return False
        if len(parts) >= 4 and parts[:3] == ("packaging", "arch", "pkg"):
            return False
        return True
    files = sorted(path for path in root.rglob("*.md") if is_source_doc(path))
    missing: list[tuple[Path, str]] = []
    checked = 0
    for markdown in files:
        for match in LINK_RE.finditer(markdown.read_text(encoding="utf-8")):
            target = match.group(1).strip("<>")
            if target.startswith(("http://", "https://", "mailto:", "#")):
                continue
            target = target.split("#", 1)[0]
            if not target:
                continue
            checked += 1
            if not (markdown.parent / target).resolve().exists():
                missing.append((markdown, target))
    print(f"checked files={len(files)} links={checked} missing={len(missing)}")
    for markdown, target in missing:
        print(f"missing: {markdown.relative_to(root)} -> {target}")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
