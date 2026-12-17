#!/usr/bin/env bash
# Build the release media/UI benchmark and print per-operation timings.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

iterations=${1:-200}
cmake --preset bench
cmake --build --preset bench --target libliui_media_bench -j "${LIBLIUI_CI_JOBS:-$(nproc)}"
if command -v taskset >/dev/null 2>&1; then
    exec taskset -c 0 build-bench/tests/media/libliui_media_bench --iterations "$iterations"
fi
exec build-bench/tests/media/libliui_media_bench --iterations "$iterations"
