#!/usr/bin/env python3
"""Verify Jing's Canvas-drawn application icon via libliui_jing_icon."""

from __future__ import annotations

import os
import struct
import subprocess
import sys
import tempfile
import zlib


def paeth(a: int, b: int, c: int) -> int:
    p = a + b - c
    pa = abs(p - a)
    pb = abs(p - b)
    pc = abs(p - c)
    if pa <= pb and pa <= pc:
        return a
    if pb <= pc:
        return b
    return c


def decode_rgba_png(data: bytes) -> tuple[int, int, bytes]:
    if data[:8] != b"\x89PNG\r\n\x1a\n":
        raise ValueError("not a PNG")
    offset = 8
    width = height = 0
    idat = bytearray()
    while offset + 8 <= len(data):
        (length,) = struct.unpack(">I", data[offset:offset + 4])
        kind = data[offset + 4:offset + 8]
        payload = data[offset + 8:offset + 8 + length]
        offset += 12 + length
        if kind == b"IHDR":
            width, height, depth, color, _, _, interlace = struct.unpack(
                ">IIBBBBB", payload
            )
            if depth != 8 or color != 6 or interlace != 0:
                raise ValueError("expected non-interlaced RGBA8 PNG")
        elif kind == b"IDAT":
            idat.extend(payload)
        elif kind == b"IEND":
            break
    raw = zlib.decompress(bytes(idat))
    stride = width * 4
    pixels = bytearray()
    prev = bytearray(stride)
    pos = 0
    for _ in range(height):
        filter_type = raw[pos]
        pos += 1
        row = bytearray(raw[pos:pos + stride])
        pos += stride
        if filter_type == 1:
            for i in range(4, stride):
                row[i] = (row[i] + row[i - 4]) & 0xFF
        elif filter_type == 2:
            for i in range(stride):
                row[i] = (row[i] + prev[i]) & 0xFF
        elif filter_type == 3:
            for i in range(stride):
                left = row[i - 4] if i >= 4 else 0
                row[i] = (row[i] + ((left + prev[i]) >> 1)) & 0xFF
        elif filter_type == 4:
            for i in range(stride):
                left = row[i - 4] if i >= 4 else 0
                upper_left = prev[i - 4] if i >= 4 else 0
                row[i] = (row[i] + paeth(left, prev[i], upper_left)) & 0xFF
        elif filter_type != 0:
            raise ValueError(f"unsupported PNG filter {filter_type}")
        pixels.extend(row)
        prev = row
    return width, height, bytes(pixels)


def pixel(pixels: bytes, width: int, x: int, y: int) -> tuple[int, int, int, int]:
    offset = (y * width + x) * 4
    return tuple(pixels[offset:offset + 4])


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_jing_icon.py <libliui_jing_icon>", file=sys.stderr)
        return 2
    sys.path.insert(0, os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
    from testkit.kwin_sandbox import ensure_isolated_display
    ensure_isolated_display()
    if not os.environ.get("WAYLAND_DISPLAY"):
        print("SKIP: no Wayland session")
        return 0
    with tempfile.TemporaryDirectory(prefix="libliui-jing-icon-") as folder:
        output = os.path.join(folder, "jing-64.png")
        completed = subprocess.run(
            [sys.argv[1], "--size", "64", "--out", output,
             "--quit-after-ms", "8000"],
            timeout=30,
            check=False,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
        if completed.returncode != 0:
            print(completed.stdout, file=sys.stderr)
            print(completed.stderr, file=sys.stderr)
            return 1
        if not os.path.exists(output):
            print("icon generator wrote no PNG", file=sys.stderr)
            return 1
        with open(output, "rb") as stream:
            data = stream.read()
    width, height, pixels = decode_rgba_png(data)
    if (width, height) != (64, 64):
        print(f"unexpected icon size {width}x{height}", file=sys.stderr)
        return 1
    # Transparent rounded corner.
    if pixel(pixels, width, 0, 0)[3] != 0:
        print("icon corner is not transparent", file=sys.stderr)
        return 1
    # Opaque interior with the fire trigram: top bar is warm gold.
    top = pixel(pixels, width, 32, 17)
    if top[3] != 255 or top[0] < top[2] + 60:
        print(f"top trigram bar is not warm: {top}", file=sys.stderr)
        return 1
    # The broken middle bar keeps a dark gap at the center (离中虚).
    gap = pixel(pixels, width, 32, 29)
    left_middle = pixel(pixels, width, 20, 29)
    if gap[0] > 200 or left_middle[0] < left_middle[2] + 40:
        print(
            f"middle broken bar layout wrong: gap={gap} left={left_middle}",
            file=sys.stderr,
        )
        return 1
    # 坎水 line at the bottom is cool blue.
    water = pixel(pixels, width, 32, 53)
    if water[3] != 255 or water[2] < water[0] + 20:
        print(f"bottom water line is not blue: {water}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
