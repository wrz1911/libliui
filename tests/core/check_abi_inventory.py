#!/usr/bin/env python3
"""Verify public C headers and shared library symbol baselines exist."""

from __future__ import annotations

import argparse
import re
import sys
from pathlib import Path


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument(
        "--root", type=Path, default=Path(__file__).resolve().parents[2]
    )
    args = parser.parse_args()
    root = args.root.resolve()

    public = {
        path.relative_to(root / "include").as_posix()
        for path in (root / "include" / "libliui").glob("*/*.h")
    }
    owners: dict[str, set[str]] = {}
    for snapshot in (root / "tests").glob("**/expected_*_abi_headers.txt"):
        for line in snapshot.read_text(encoding="utf-8").splitlines():
            if line.startswith("  libliui/"):
                owners.setdefault(line.strip(), set()).add(
                    snapshot.relative_to(root).as_posix()
                )

    missing = sorted(public - owners.keys())
    extra = sorted(owners.keys() - public)
    duplicated = sorted(
        header for header, snapshots in owners.items() if len(snapshots) > 1
    )
    for header in missing:
        print(f"missing from ABI header snapshots: {header}", file=sys.stderr)
    for header in extra:
        print(f"snapshot references missing header: {header}", file=sys.stderr)
    for header in duplicated:
        print(
            f"header appears in multiple ABI snapshots: {header} "
            f"({', '.join(sorted(owners[header]))})",
            file=sys.stderr,
        )

    shared = sorted(
        set(
            re.findall(
                r"add_library\((libliui_[A-Za-z0-9_]+)\s+SHARED\b",
                (root / "CMakeLists.txt").read_text(encoding="utf-8"),
            )
        )
    )
    symbol_baselines = {
        path.name: path.relative_to(root).as_posix()
        for path in (root / "tests").glob("**/expected_*_abi.txt")
    }
    expected_names = {
        f"expected_{target.removeprefix('libliui_')}_abi.txt"
        for target in shared
    }
    missing_baselines = sorted(expected_names - symbol_baselines.keys())
    extra_baselines = sorted(symbol_baselines.keys() - expected_names)
    for name in missing_baselines:
        print(f"missing symbol baseline for shared target: {name}",
              file=sys.stderr)
    for name in extra_baselines:
        print(
            f"symbol baseline has no shared target: "
            f"{symbol_baselines[name]}",
            file=sys.stderr,
        )

    if missing or extra or duplicated or missing_baselines or extra_baselines:
        return 1
    print(
        f"ABI header inventory matches: {len(public)} headers covered by "
        f"{len(set().union(*owners.values()))} snapshots; "
        f"{len(shared)} shared targets have symbol baselines"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
