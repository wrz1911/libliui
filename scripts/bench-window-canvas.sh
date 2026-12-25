#!/usr/bin/env bash
# Build and run the real-window Canvas path benchmark.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

if [[ -z "${WAYLAND_DISPLAY:-}" && -z "${WAYLAND_SOCKET:-}" ]]; then
    echo "bench-window-canvas requires WAYLAND_DISPLAY or WAYLAND_SOCKET" >&2
    exit 2
fi

cmake --preset bench-local >/dev/null
cmake --build --preset bench-local --target libliui_window_canvas_bench \
    -j "${LIBLIUI_CI_JOBS:-$(nproc)}"

paths="${LIBLIUI_WINDOW_BENCH_PATHS:-64}"
frames="${LIBLIUI_WINDOW_BENCH_FRAMES:-30}"
# Whitespace-separated modes: reuse recreate new capture-sync capture-async
# material-filter material-paint material-create.
modes="${LIBLIUI_WINDOW_BENCH_MODES:-reuse recreate new}"
for mode in ${modes}; do
    build-bench-local/tests/benchmark/libliui_window_canvas_bench \
        "$mode" "$paths" "$frames"
done
