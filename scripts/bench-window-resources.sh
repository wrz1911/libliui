#!/usr/bin/env bash
# Build and run the real-window static Gradient/Image benchmark.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

if [[ -z "${WAYLAND_DISPLAY:-}" && -z "${WAYLAND_SOCKET:-}" ]]; then
    echo "bench-window-resources requires WAYLAND_DISPLAY or WAYLAND_SOCKET" >&2
    exit 2
fi

cmake --preset bench-local >/dev/null
cmake --build --preset bench-local --target libliui_window_resource_bench \
    -j "${LIBLIUI_CI_JOBS:-$(nproc)}"

panels="${LIBLIUI_WINDOW_BENCH_PANELS:-8}"
frames="${LIBLIUI_WINDOW_BENCH_FRAMES:-30}"
for mode in gradient-reuse gradient-recreate image-reuse image-recreate; do
    build-bench-local/tests/benchmark/libliui_window_resource_bench \
        "$mode" "$panels" "$frames"
done
