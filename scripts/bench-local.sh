#!/usr/bin/env bash
# Build and run the local CPU benchmark (RELEASE, Jing + image modules).
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

cmake --preset bench-local
cmake --build --preset bench-local --target libliui_local_opt_bench \
    -j "${LIBLIUI_CI_JOBS:-$(nproc)}"
if command -v taskset >/dev/null 2>&1; then
    exec taskset -c 0 build-bench-local/tests/benchmark/libliui_local_opt_bench "$@"
fi
exec build-bench-local/tests/benchmark/libliui_local_opt_bench "$@"
