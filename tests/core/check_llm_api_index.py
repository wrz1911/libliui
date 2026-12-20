#!/usr/bin/env python3
"""Generate or check the public API index used by LLM entry docs."""

from __future__ import annotations

import argparse
import sys
from pathlib import Path

INDEX_PATH = Path("docs/LLM-API-INDEX.md")


def collect(root: Path) -> tuple[list[tuple[str, str, list[str]]], list[str]]:
    modules: list[tuple[str, str, list[str]]] = []
    for baseline in sorted((root / "tests").rglob("expected_*_abi.txt")):
        symbols = sorted(
            {
                line.strip()
                for line in baseline.read_text(encoding="utf-8").splitlines()
                if line.strip() and not line.lstrip().startswith("#")
            }
        )
        if not symbols:
            continue
        stem = baseline.name.removesuffix("_abi.txt").removeprefix("expected_")
        modules.append(
            (
                f"libliui_{stem}",
                baseline.relative_to(root).as_posix(),
                symbols,
            )
        )
    modules.sort(key=lambda item: item[0])

    headers = sorted(
        path.relative_to(root).as_posix()
        for path in (root / "include" / "libliui").rglob("*")
        if path.is_file() and path.suffix in (".h", ".hpp")
    )
    return modules, headers


def render(root: Path) -> str:
    modules, headers = collect(root)
    symbol_count = sum(len(symbols) for _, _, symbols in modules)
    lines = [
        "# libliui 公开 API 索引",
        "",
        "> 自动生成，请勿手改；更新命令：",
        "> `python3 tests/core/check_llm_api_index.py --write`",
        "",
        "本文件列出公开 C ABI 符号基线与 `include/libliui` 下的公开头文件，",
        "用于发现长尾入口。自然语言规范词仍在",
        "[LLM-LEXICON.md](LLM-LEXICON.md)，行为与 ABI 约束以各契约文档为准；",
        "当前公共 ABI/API 是实验性的。",
        "",
        f"共 {len(modules)} 个共享库、{symbol_count} 个 C 符号、"
        f"{len(headers)} 个公开头文件。",
        "",
        "## 共享库 C 符号",
        "",
    ]
    for target, source, symbols in modules:
        lines.extend(
            [
                f"### `{target}`",
                "",
                f"来源：`{source}`",
                "",
                "```text",
                *symbols,
                "```",
                "",
            ]
        )
    lines.extend(["## 公开头文件", "", "```text", *headers, "```", ""])
    return "\n".join(lines)


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root",
        type=Path,
        default=Path(__file__).resolve().parents[2],
        help="repository root",
    )
    parser.add_argument(
        "--write",
        action="store_true",
        help="regenerate docs/LLM-API-INDEX.md",
    )
    parser.add_argument(
        "--check",
        action="store_true",
        help="fail if docs/LLM-API-INDEX.md is stale",
    )
    args = parser.parse_args()
    if args.write == args.check:
        parser.error("specify exactly one of --write or --check")
    root = args.root.resolve()
    target = root / INDEX_PATH
    rendered = render(root)
    if args.write:
        target.parent.mkdir(parents=True, exist_ok=True)
        target.write_text(rendered, encoding="utf-8")
        print(f"wrote {INDEX_PATH.as_posix()}")
        return 0
    try:
        actual = target.read_text(encoding="utf-8")
    except OSError as error:
        print(f"cannot read {INDEX_PATH}: {error}", file=sys.stderr)
        return 1
    if actual != rendered:
        print(
            f"{INDEX_PATH} is stale; run "
            "`python3 tests/core/check_llm_api_index.py --write`",
            file=sys.stderr,
        )
        return 1
    modules, headers = collect(root)
    print(
        f"LLM API index matches: {len(modules)} libraries, "
        f"{sum(len(s) for _, _, s in modules)} symbols, "
        f"{len(headers)} headers"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
