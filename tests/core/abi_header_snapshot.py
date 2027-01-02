#!/usr/bin/env python3
"""Generate or check a canonical snapshot of libliui's public C headers.

Only declarations whose source file is include/libliui/<surface>/*.h are included.
The snapshot covers function prototypes, typedefs, enum values and record
layout (size, alignment, field types and offsets). It deliberately excludes
include/export macros and C++ wrapper headers, whose ABI is source-only.
"""

from __future__ import annotations

import argparse
import difflib
import re
import shutil
import subprocess
import sys
import tempfile
from pathlib import Path


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[2])
    parser.add_argument("--clang", default="clang")
    parser.add_argument("--surface", default="core",
                        choices=["core", "ui", "agency", "agency_host",
                                 "ui_agency", "canvas_agency", "image", "net",
                                 "unix", "clipboard",
                                 "desktop", "tray", "icons", "media"],
                        help="public include surface to snapshot")
    mode = parser.add_mutually_exclusive_group()
    mode.add_argument("--write", type=Path, help="write the snapshot to this path")
    mode.add_argument("--check", type=Path, help="compare the snapshot with this baseline")
    return parser.parse_args()


def main() -> int:
    args = parse_args()
    root = args.root.resolve()
    include_root = root / "include"
    header_root = include_root / "libliui" / args.surface
    headers = sorted(header_root.glob("*.h"), key=lambda path: path.name)
    if not headers:
        print(f"error: no public headers under {header_root}", file=sys.stderr)
        return 2

    try:
        import clang.cindex as ci
    except Exception as error:  # pragma: no cover - environment dependent
        print(f"error: Python clang bindings unavailable: {error}", file=sys.stderr)
        return 2

    clang = shutil.which(args.clang)
    if clang is None:
        print(f"error: clang executable not found: {args.clang}", file=sys.stderr)
        return 2
    try:
        resource_dir = subprocess.check_output(
            [clang, "-print-resource-dir"], text=True, stderr=subprocess.PIPE
        ).strip()
    except subprocess.CalledProcessError as error:
        print(f"error: cannot query clang resource dir: {error.stderr}", file=sys.stderr)
        return 2

    includes = "\n".join(
        f'#include "libliui/{args.surface}/{header.name}"' for header in headers
    )
    macros: dict[str, list[tuple[str, str]]] = {}
    for header in headers:
        relative = header.relative_to(include_root).as_posix()
        found = []
        for match in re.finditer(
            r"^\s*#\s*define\s+(LIBLIUI_[A-Za-z0-9_]+)\s+(.+?)\s*$",
            header.read_text(encoding="utf-8"),
            re.MULTILINE,
        ):
            name, value = match.group(1), match.group(2)
            if name in {"LIBLIUI_API", "LIBLIUI_CALL", "LIBLIUI_UI_API",
                        "LIBLIUI_AGENCY_API", "LIBLIUI_AGENCY_ATSPI_API",
                        "LIBLIUI_AGENCY_HOST_API",
                        "LIBLIUI_UI_AGENCY_API",
                        "LIBLIUI_CANVAS_AGENCY_API",
                        "LIBLIUI_UI_CALENDAR_API",
                        "LIBLIUI_IMAGE_API", "LIBLIUI_NET_API",
                        "LIBLIUI_UNIX_API",
                        "LIBLIUI_DESKTOP_API",
                        "LIBLIUI_TRAY_API",
                        "LIBLIUI_ICONS_API", "LIBLIUI_MEDIA_CORE_API",
                        "LIBLIUI_MEDIA_AUDIO_DECODE_API",
                        "LIBLIUI_MEDIA_PLAYER_API",
                        "LIBLIUI_MEDIA_LOCAL_API",
                        "LIBLIUI_MEDIA_AUDIO_OUTPUT_API",
                        "LIBLIUI_MEDIA_UI_API",
                        "LIBLIUI_MEDIA_PROVIDERS_API"}:
                continue
            found.append((name, " ".join(value.split())))
        macros[relative] = sorted(found)
    with tempfile.TemporaryDirectory(prefix="libliui-abi-") as temporary:
        source = Path(temporary) / "public_headers.c"
        source.write_text(includes + "\n", encoding="utf-8")
        index = ci.Index.create()
        translation_unit = index.parse(
            str(source),
            args=[
                "-std=c11",
                f"-I{include_root}",
                f"-isystem{resource_dir}/include",
            ],
            options=ci.TranslationUnit.PARSE_SKIP_FUNCTION_BODIES,
        )
        errors = [diagnostic for diagnostic in translation_unit.diagnostics
                  if diagnostic.severity >= ci.Diagnostic.Error]
        if errors:
            for diagnostic in errors:
                print(
                    f"{diagnostic.location}: {diagnostic.severity}: {diagnostic.spelling}",
                    file=sys.stderr,
                )
            return 1

        public_root = header_root.resolve()

        def public_header(cursor: ci.Cursor) -> str | None:
            location = cursor.location
            if location.file is None:
                return None
            try:
                path = Path(location.file.name).resolve()
            except OSError:
                return None
            if path.parent != public_root:
                return None
            return path.relative_to(include_root).as_posix()

        records: dict[str, dict[str, object]] = {}
        for cursor in translation_unit.cursor.get_children():
            header = public_header(cursor)
            if header is None:
                continue
            entry = records.setdefault(header, {})
            kind = cursor.kind
            if kind == ci.CursorKind.FUNCTION_DECL:
                if cursor.spelling:
                    entry.setdefault("functions", []).append(cursor)
            elif kind in (ci.CursorKind.STRUCT_DECL, ci.CursorKind.UNION_DECL):
                if not cursor.spelling:
                    continue
                key = "structs" if kind == ci.CursorKind.STRUCT_DECL else "unions"
                current = entry.setdefault(key, {})
                previous = current.get(cursor.spelling)
                if previous is None or (cursor.is_definition() and not previous.is_definition()):
                    current[cursor.spelling] = cursor
            elif kind == ci.CursorKind.ENUM_DECL:
                if not cursor.spelling:
                    continue
                current = entry.setdefault("enums", {})
                previous = current.get(cursor.spelling)
                if previous is None or (cursor.is_definition() and not previous.is_definition()):
                    current[cursor.spelling] = cursor
            elif kind == ci.CursorKind.TYPEDEF_DECL:
                if cursor.spelling:
                    current = entry.setdefault("typedefs", {})
                    current.setdefault(cursor.spelling, cursor)
            elif kind == ci.CursorKind.VAR_DECL:
                if cursor.spelling:
                    entry.setdefault("variables", []).append(cursor)

    output: list[str] = [
        "# libliui public C header ABI snapshot",
        "# Generated by tests/core/abi_header_snapshot.py; do not edit by hand.",
        "headers:",
    ]
    output.extend(f"  {header.relative_to(include_root).as_posix()}" for header in headers)

    for header in headers:
        relative = header.relative_to(include_root).as_posix()
        entry = records.get(relative, {})
        lines: list[str] = []
        for name, value in macros.get(relative, []):
            lines.append(f"macro {name} = {value}")
        for name, cursor in sorted(entry.get("enums", {}).items()):
            size = cursor.type.get_size()
            align = cursor.type.get_align()
            lines.append(f"enum {name} underlying={cursor.enum_type.spelling} "
                         f"size={size} align={align}")
            for constant in cursor.get_children():
                if constant.kind == ci.CursorKind.ENUM_CONSTANT_DECL:
                    lines.append(f"  {constant.spelling} = {constant.enum_value}")
        for name, cursor in sorted(entry.get("structs", {}).items()):
            size = cursor.type.get_size()
            align = cursor.type.get_align()
            if not cursor.is_definition() or size < 0:
                lines.append(f"struct {name} incomplete")
                continue
            lines.append(f"struct {name} size={size} align={align}")
            for field in cursor.get_children():
                if field.kind != ci.CursorKind.FIELD_DECL:
                    continue
                offset = field.get_field_offsetof()
                if field.is_bitfield():
                    lines.append(f"  field {field.spelling} : {field.type.spelling} "
                                 f"@bit={offset} width={field.get_bitfield_width()}")
                else:
                    lines.append(f"  field {field.spelling} : {field.type.spelling} "
                                 f"@byte={offset // 8}")
        for name, cursor in sorted(entry.get("unions", {}).items()):
            size = cursor.type.get_size()
            align = cursor.type.get_align()
            if not cursor.is_definition() or size < 0:
                lines.append(f"union {name} incomplete")
                continue
            lines.append(f"union {name} size={size} align={align}")
            for field in cursor.get_children():
                if field.kind != ci.CursorKind.FIELD_DECL:
                    continue
                offset = field.get_field_offsetof()
                if field.is_bitfield():
                    lines.append(f"  field {field.spelling} : {field.type.spelling} "
                                 f"@bit={offset} width={field.get_bitfield_width()}")
                else:
                    lines.append(f"  field {field.spelling} : {field.type.spelling} "
                                 f"@byte={offset // 8}")
        for name, cursor in sorted(entry.get("typedefs", {}).items()):
            lines.append(f"typedef {name} = {cursor.underlying_typedef_type.spelling}")
        for cursor in sorted(entry.get("functions", []), key=lambda item: item.spelling):
            lines.append(f"function {cursor.spelling} : {cursor.type.spelling}")
        for cursor in sorted(entry.get("variables", []), key=lambda item: item.spelling):
            lines.append(f"variable {cursor.spelling} : {cursor.type.spelling}")
        if lines:
            output.append(f"header {relative}")
            output.extend(f"  {line}" for line in lines)

    snapshot = "\n".join(output) + "\n"
    if args.write is not None:
        args.write.write_text(snapshot, encoding="utf-8")
        print(f"wrote {args.write} ({len(headers)} headers)")
        return 0
    if args.check is not None:
        if not args.check.exists():
            print(f"error: baseline not found: {args.check}", file=sys.stderr)
            return 2
        expected = args.check.read_text(encoding="utf-8")
        if snapshot != expected:
            diff = difflib.unified_diff(
                expected.splitlines(keepends=True),
                snapshot.splitlines(keepends=True),
                fromfile=str(args.check),
                tofile="generated",
            )
            sys.stdout.writelines(diff)
            return 1
        print(f"ABI header snapshot matches {args.check}")
        return 0
    sys.stdout.write(snapshot)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
