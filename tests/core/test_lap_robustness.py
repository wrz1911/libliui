#!/usr/bin/env python3
"""Unit tests for lap's retry and BGRA->PNG robustness fixes."""

from __future__ import annotations

import base64
import importlib.machinery
import importlib.util
import struct
import sys
import time
import zlib
from pathlib import Path


def load_lap(path: str):
    loader = importlib.machinery.SourceFileLoader("lap_under_test", path)
    spec = importlib.util.spec_from_loader(loader.name, loader)
    module = importlib.util.module_from_spec(spec)
    loader.exec_module(module)
    return module


def decode_png_rgba(png: bytes) -> tuple[int, int, bytearray]:
    assert png.startswith(b"\x89PNG\r\n\x1a\n")
    offset = 8
    width = height = 0
    idat = bytearray()
    while offset < len(png):
        (length,) = struct.unpack(">I", png[offset:offset + 4])
        kind = png[offset + 4:offset + 8]
        data = png[offset + 8:offset + 8 + length]
        offset += 12 + length
        if kind == b"IHDR":
            width, height = struct.unpack(">II", data[:8])
        elif kind == b"IDAT":
            idat.extend(data)
    raw = zlib.decompress(bytes(idat))
    pixels = bytearray()
    stride = width * 4
    for y in range(height):
        start = y * (stride + 1)
        assert raw[start] == 0
        pixels.extend(raw[start + 1:start + 1 + stride])
    return width, height, pixels


class FakeRenderClient:
    def __init__(self, responses):
        self.responses = iter(responses)

    def call(self, method, params=None):
        assert method == "render.snapshot"
        item = next(self.responses)
        if isinstance(item, Exception):
            raise item
        return item


def main() -> int:
    if len(sys.argv) != 2:
        print("usage: test_lap_robustness.py <lap>", file=sys.stderr)
        return 2
    lap = load_lap(sys.argv[1])

    # A permanent render failure must not be retried as if it were a provider
    # that is still warming up.
    permanent = lap.JsonRpcError(
        -32000, "renderer is not attached to this world"
    )
    started = time.monotonic()
    try:
        lap.render_snapshot(FakeRenderClient([permanent]),
                            time.monotonic() + 2.0)
    except lap.JsonRpcError:
        pass
    else:
        print("permanent render error was not raised", file=sys.stderr)
        return 1
    if time.monotonic() - started > 0.5:
        print("permanent render error was retried", file=sys.stderr)
        return 1

    # A provider that is not ready is retried and then succeeds.
    warm = lap.JsonRpcError(
        -32000, "render provider is not ready; retry request"
    )
    ready = {
        "width": 1,
        "height": 1,
        "encoding": "bgra8",
        "image_base64": base64.b64encode(b"\x00\x10\x20\xff").decode(),
    }
    result, data, width, height = lap.render_snapshot(
        FakeRenderClient([warm, ready]), time.monotonic() + 2.0
    )
    if data != b"\x00\x10\x20\xff" or width != 1 or height != 1:
        print("warm-up retry returned the wrong frame", file=sys.stderr)
        return 1

    # Opaque fast path and mixed-alpha fallback must both preserve the
    # BGRA -> unpremultiplied RGBA conversion.
    bgra = bytes([
        10, 20, 30, 255,       # opaque BGR
        20, 40, 60, 128,       # semi-transparent BGR
        0, 0, 0, 0,            # transparent
        1, 2, 3, 255,
    ])
    import tempfile
    with tempfile.TemporaryDirectory() as directory:
        target = Path(directory) / "frame.png"
        lap.write_bgra_png(str(target), 2, 2, bgra)
        png = target.read_bytes()
    width, height, pixels = decode_png_rgba(png)
    if width != 2 or height != 2:
        print("PNG dimensions changed", file=sys.stderr)
        return 1
    if bytes(pixels[0:4]) != bytes([30, 20, 10, 255]):
        print(f"opaque BGRA conversion is wrong: {pixels[0:4]}",
              file=sys.stderr)
        return 1
    # 20/40/60 with alpha 128 -> unpremultiplied r,g,b
    expected = [min(255, (c * 255 + 64) // 128)
                for c in (60, 40, 20)]
    if bytes(pixels[4:8]) != bytes(expected + [128]):
        print(f"alpha BGRA conversion is wrong: {pixels[4:8]}",
              file=sys.stderr)
        return 1
    if bytes(pixels[8:12]) != bytes([0, 0, 0, 0]):
        print("transparent pixel changed", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
