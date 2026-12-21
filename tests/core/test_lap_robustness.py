#!/usr/bin/env python3
"""Unit tests for lap's retry and BGRA->PNG robustness fixes."""

from __future__ import annotations

import base64
import importlib.machinery
import importlib.util
import json
import os
import struct
import subprocess
import sys
import tempfile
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

    # Opaque middle with transparent sides must use the segmented fast path.
    with tempfile.TemporaryDirectory() as directory:
        target = Path(directory) / "middle.png"
        lap.write_bgra_png(
            str(target), 3, 1,
            bytes([10, 20, 30, 0, 20, 40, 60, 255, 30, 60, 90, 0]))
        png = target.read_bytes()
    _, _, middle_pixels = decode_png_rgba(png)
    if bytes(middle_pixels) != bytes([
            30, 20, 10, 0, 60, 40, 20, 255, 90, 60, 30, 0]):
        print("segmented opaque row conversion is wrong", file=sys.stderr)
        return 1

    # Opaque pixels separated by a translucent hole exercise the fallback.
    with tempfile.TemporaryDirectory() as directory:
        target = Path(directory) / "hole.png"
        lap.write_bgra_png(
            str(target), 3, 1,
            bytes([10, 20, 30, 255, 20, 40, 60, 128, 30, 60, 90, 255]))
        png = target.read_bytes()
    _, _, hole_pixels = decode_png_rgba(png)
    expected_hole = [min(255, (c * 255 + 64) // 128)
                     for c in (60, 40, 20)]
    if bytes(hole_pixels[4:8]) != bytes(expected_hole + [128]):
        print("non-contiguous alpha fallback is wrong", file=sys.stderr)
        return 1

    class FakeStream:
        def __init__(self, line: str = "") -> None:
            self.line = line
            self.sizes: list[int] = []

        def readline(self, size: int = -1) -> str:
            self.sizes.append(size)
            return self.line

    class FakeSocket:
        def __init__(self, stream: FakeStream) -> None:
            self.stream = stream
            self.sent: list[bytes] = []

        def settimeout(self, timeout: float) -> None:
            pass

        def makefile(self, *args, **kwargs) -> FakeStream:
            return self.stream

        def sendall(self, data: bytes) -> None:
            self.sent.append(data)

    fake_socket = FakeSocket(
        FakeStream('{"jsonrpc":"2.0","id":1,"result":{}}\n')
    )
    client = lap.LapClient(fake_socket, 1.0)
    try:
        client.call(
            "large.request",
            {"data": "x" * (lap.MAX_REQUEST_BYTES + 1)},
        )
    except lap.LapError as error:
        if "input limit" not in str(error):
            print(f"request limit error is unclear: {error}",
                  file=sys.stderr)
            return 1
    else:
        print("oversize LAP request was sent", file=sys.stderr)
        return 1
    if fake_socket.sent:
        print("oversize LAP request reached sendall", file=sys.stderr)
        return 1

    long_stream = FakeStream("x" * (lap.MAX_RESPONSE_CHARS + 1))
    client = lap.LapClient(FakeSocket(long_stream), 1.0)
    try:
        client.call("oversize.response")
    except lap.LapError as error:
        if "output limit" not in str(error):
            print(f"response limit error is unclear: {error}",
                  file=sys.stderr)
            return 1
    else:
        print("oversize LAP response was accepted", file=sys.stderr)
        return 1
    if not long_stream.sizes or long_stream.sizes[-1] != (
        lap.MAX_RESPONSE_CHARS + 1
    ):
        print("LAP response readline was not bounded", file=sys.stderr)
        return 1

    # A PID file must identify the original process, not just a reused PID
    # whose command line happens to contain --agency.
    with tempfile.TemporaryDirectory() as directory:
        child = subprocess.Popen(
            [sys.executable, "-c", "import time; time.sleep(30)", "--agency"],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.DEVNULL,
        )
        try:
            start_time = lap.process_start_time(child.pid)
            if start_time is None:
                print("cannot read dummy process start time", file=sys.stderr)
                return 1
            state_path = Path(directory) / "app.pid"
            state_path.write_text(
                json.dumps(
                    {
                        "version": lap.PID_STATE_VERSION,
                        "pid": child.pid,
                        "start_time_ticks": start_time + 1,
                        "socket": os.path.join(directory, "app.sock"),
                    }
                ),
                encoding="utf-8",
            )
            stopped = subprocess.run(
                [
                    sys.executable,
                    str(Path(sys.argv[1]).resolve()),
                    "stop",
                    "--pid-file",
                    str(state_path),
                ],
                capture_output=True,
                text=True,
                timeout=10,
            )
            if stopped.returncode == 0:
                print("lap stop accepted a reused PID", file=sys.stderr)
                return 1
            if "does not match" not in stopped.stderr:
                print(
                    f"lap stop identity error is unclear: {stopped.stderr}",
                    file=sys.stderr,
                )
                return 1
            if child.poll() is not None:
                print("lap stop killed the wrong process", file=sys.stderr)
                return 1
        finally:
            child.terminate()
            try:
                child.wait(timeout=5)
            except subprocess.TimeoutExpired:
                child.kill()
                child.wait()
    return 0


if __name__ == "__main__":
    sys.exit(main())
