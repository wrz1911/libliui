#!/usr/bin/env bash
# Build and run the GPU stencil path-mask benchmark (RELEASE, Wayland).
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

if [[ -z "${WAYLAND_DISPLAY:-}" && -z "${WAYLAND_SOCKET:-}" ]]; then
    echo "bench-canvas requires WAYLAND_DISPLAY or WAYLAND_SOCKET" >&2
    exit 2
fi

cmake --preset bench-local
cmake --build --preset bench-local --target libliui_canvas_stencil_bench \
    -j "${LIBLIUI_CI_JOBS:-$(nproc)}"
exec build-bench-local/tests/benchmark/libliui_canvas_stencil_bench "$@"
