#!/usr/bin/env bash
# Build and test the repository with the preset matrix.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

presets=${LIBLIUI_CI_PRESETS:-"dev static image image-static net net-static icons icons-static media media-static jing file-picker file-picker-static"}
jobs=${LIBLIUI_CI_JOBS:-$(nproc)}
# Bound ctest parallelism separately: nproc inside containers can report host CPUs.
test_jobs=${LIBLIUI_CI_TEST_JOBS:-4}

for preset in $presets; do
    echo "== preset: $preset =="
    cmake --preset "$preset"
    cmake --build --preset "$preset" -j "$jobs"
    ctest --preset "$preset" --output-on-failure -j "$test_jobs"
done

echo "== docs and whitespace =="
python3 scripts/check_docs_links.py
python3 scripts/check-docs-hygiene.py
python3 scripts/check-world-coverage.py
if command -v git >/dev/null 2>&1 && git rev-parse --is-inside-work-tree >/dev/null 2>&1; then
    git diff --check
fi
