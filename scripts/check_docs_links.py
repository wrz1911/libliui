#!/usr/bin/env python3
"""Check relative Markdown links (and active #anchors) in repository docs.

Scope:
- All *.md outside build/CMake scratch directories (including docs/history/);
- Root llms.txt (treated as Markdown link index).
Anchor policy:
- Active docs must resolve #fragment to an existing heading slug or explicit anchor;
- docs/history/ files are immutable archives: links originating in or pointing into
  docs/history/ are checked for target file existence only (anchors preserved as-is).
"""

from __future__ import annotations

import re
import sys
import urllib.parse
from pathlib import Path

LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)\s]+)(?:\s+\"[^\"]*\")?\)")
HEADING_RE = re.compile(r"^(#{1,6})\s+(.+?)\s*#*$")
EXPLICIT_ID_RE = re.compile(r'<a\s+(?:id|name)=["\']([^"\']+)["\']|id=["\']([^"\']+)["\']')
FENCE_RE = re.compile(r"^\s*(```|~~~)")


def github_slug(text: str) -> str:
    # Strip trailing custom-id marker if present
    text = re.sub(r"\{#[^}]+\}\s*$", "", text).strip()
    # Strip inline HTML tags and markdown formatting
    text = re.sub(r"<[^>]+>", "", text)
    text = text.replace("`", "").replace("*", "")
    text = text.lower()
    out = []
    for ch in text:
        if ch.isalnum() or ch in (" ", "-", "_"):
            out.append(ch)
    return "".join(out).replace(" ", "-")


def anchors_of(path: Path, cache: dict[Path, set[str]]) -> set[str]:
    if path in cache:
        return cache[path]
    result: set[str] = set()
    try:
        text = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        cache[path] = result
        return result
    counts: dict[str, int] = {}
    in_fence = False
    for line in text.splitlines():
        if FENCE_RE.match(line):
            in_fence = not in_fence
            continue
        if in_fence:
            continue
        for m in EXPLICIT_ID_RE.finditer(line):
            aid = m.group(1) or m.group(2)
            if aid:
                result.add(aid)
        hm = HEADING_RE.match(line)
        if hm:
            heading = hm.group(2)
            cid = re.search(r"\{#([^}]+)\}\s*$", heading)
            if cid:
                result.add(cid.group(1))
            slug = github_slug(heading)
            n = counts.get(slug, 0)
            counts[slug] = n + 1
            result.add(slug if n == 0 else f"{slug}-{n}")
    cache[path] = result
    return result


def main() -> int:
    root = Path(__file__).resolve().parent.parent

    def is_source_doc(path: Path) -> bool:
        rel = path.relative_to(root)
        parts = rel.parts
        if any(
            part == "build" or part.startswith("build-") or part.startswith("cmake-build-")
            for part in parts[:-1]
        ):
            return False
        if len(parts) >= 4 and parts[:3] == ("packaging", "arch", "src"):
            return False
        if len(parts) >= 4 and parts[:3] == ("packaging", "arch", "pkg"):
            return False
        if parts[0] in ("third_party",) and "LICENSE" in path.name:
            return True
        return True

    files = sorted(p for p in root.rglob("*.md") if is_source_doc(p))
    llms = root / "llms.txt"
    if llms.is_file():
        files.append(llms)

    missing: list[tuple[str, str]] = []
    checked = 0
    cache: dict[Path, set[str]] = {}
    for markdown in files:
        rel_src = markdown.relative_to(root).as_posix()
        src_in_history = "docs/history/" in f"/{rel_src}"
        text = markdown.read_text(encoding="utf-8", errors="replace")
        for match in LINK_RE.finditer(text):
            raw_target = match.group(1).strip().strip("<>")
            if raw_target.startswith(("http://", "https://", "mailto:")):
                continue
            checked += 1
            if not raw_target or raw_target == "#":
                continue
            parts = raw_target.split("#", 1)
            rel_part = parts[0]
            frag = urllib.parse.unquote(parts[1]) if len(parts) > 1 else ""
            target_path = markdown if rel_part == "" else (markdown.parent / urllib.parse.unquote(rel_part)).resolve()
            if not target_path.exists():
                missing.append((rel_src, raw_target))
                continue
            target_in_history = "docs/history/" in f"/{target_path.relative_to(root).as_posix()}/"
            if frag and not src_in_history and not target_in_history and target_path.suffix in (".md", ".txt"):
                if frag not in anchors_of(target_path, cache):
                    missing.append((rel_src, raw_target + "  [bad anchor]"))
    print(f"checked files={len(files)} links={checked} missing={len(missing)}")
    for src, target in missing:
        print(f"missing: {src} -> {target}")
    return 1 if missing else 0


if __name__ == "__main__":
    sys.exit(main())
