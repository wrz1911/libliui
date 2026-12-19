#!/usr/bin/env bash
# Build and run the real-window CanvasAgency sync benchmark.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

if [[ -z "${WAYLAND_DISPLAY:-}" && -z "${WAYLAND_SOCKET:-}" ]]; then
    echo "bench-canvas-agency requires WAYLAND_DISPLAY or WAYLAND_SOCKET" >&2
    exit 2
fi

cmake --preset bench-local >/dev/null
cmake --build --preset bench-local --target libliui_canvas_agency_bench \
    -j "${LIBLIUI_CI_JOBS:-$(nproc)}"

if (($# > 0)); then
    counts=("$@")
else
    counts=(0 16 64 256 1024)
fi
for count in "${counts[@]}"; do
    build-bench-local/tests/benchmark/libliui_canvas_agency_bench "$count"
done
