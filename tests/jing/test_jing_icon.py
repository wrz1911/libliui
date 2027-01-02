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
        cases = [
            ("app", 64, os.path.join(folder, "app-64.png")),
            ("tray", 64, os.path.join(folder, "tray-64.png")),
            ("app", 16, os.path.join(folder, "app-16.png")),
        ]
        for kind, size, path in cases:
            completed = subprocess.run(
                [sys.argv[1], "--kind", kind, "--size", str(size),
                 "--out", path, ],
                timeout=30,
                check=False,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                text=True,
            )
            if completed.returncode != 0 or not os.path.exists(path):
                print(f"icon generator failed for {kind} {size}: {completed.stdout} {completed.stderr}", file=sys.stderr)
                return 1

        failures = []

        def expect(cond, message):
            if not cond:
                failures.append(message)

        # --- App icon 64x64: tiled ink base + celadon ring + warm sky + jade ridge ---
        w, h, px = decode_rgba_png(open(cases[0][2], "rb").read())
        expect((w, h) == (64, 64), f"app size {w}x{h}")
        expect(pixel(px, w, 0, 0)[3] == 0, "app rounded corner must be transparent")
        base = pixel(px, w, 32, 2)
        expect(base[3] == 255 and base[2] > base[0] + 15 and base[0] < 40,
               f"app top base should be dark ink-blue: {base}")
        ring_top = pixel(px, w, 32, 12)
        expect(ring_top[3] == 255 and ring_top[1] > ring_top[0] + 50,
               f"top celadon ring expected: {ring_top}")
        sky = pixel(px, w, 32, 20)
        expect(sky[3] == 255 and sky[0] > 230 and sky[0] > sky[2] + 50,
               f"inner upper sky should be warm gold: {sky}")
        ridge = pixel(px, w, 32, 44)
        expect(ridge[3] == 255 and ridge[1] > ridge[0] + 40 and ridge[1] < 160,
               f"inner lower ridge should be deep jade: {ridge}")
        ring_bottom = pixel(px, w, 32, 54)
        expect(ring_bottom[3] == 255 and ring_bottom[1] > ring_bottom[0] + 60,
               f"bottom celadon ring expected: {ring_bottom}")

        # --- Tray icon 64x64: borderless ring (top center outside circle is transparent) ---
        tw, th, tpx = decode_rgba_png(open(cases[1][2], "rb").read())
        expect((tw, th) == (64, 64), f"tray size {tw}x{th}")
        expect(pixel(tpx, tw, 0, 0)[3] == 0 and pixel(tpx, tw, 32, 0)[3] == 0,
               "tray icon has no tile background outside emblem")
        t_ring = pixel(tpx, tw, 32, 6)
        expect(t_ring[3] == 255 and t_ring[1] > t_ring[0] + 50,
               f"tray top celadon ring expected: {t_ring}")
        t_sky = pixel(tpx, tw, 32, 20)
        expect(t_sky[3] == 255 and t_sky[0] > 230 and t_sky[0] > t_sky[2] + 40,
               f"tray sky expected warm: {t_sky}")
        t_ridge = pixel(tpx, tw, 32, 48)
        expect(t_ridge[3] == 255 and t_ridge[1] > t_ridge[0] + 40 and t_ridge[1] < 160,
               f"tray ridge expected jade: {t_ridge}")

        # --- Small app 16x16: must still keep warm inner and jade outer ring ---
        sw, sh, spx = decode_rgba_png(open(cases[2][2], "rb").read())
        expect((sw, sh) == (16, 16), f"small app size {sw}x{sh}")
        expect(pixel(spx, sw, 0, 0)[3] == 0, "16px app corner transparent")
        s_sky = pixel(spx, sw, 8, 5)
        expect(s_sky[0] > s_sky[2] + 40, f"16px sky warm: {s_sky}")

        if failures:
            for message in failures:
                print("FAIL:", message, file=sys.stderr)
            return 1
        print("jing.icon: new framed-landscape app and borderless tray icons verified")
        return 0


if __name__ == "__main__":
    raise SystemExit(main())
