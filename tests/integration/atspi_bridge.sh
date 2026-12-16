#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build_dir=${1:-"$repo_dir/build"}
test_bin="$build_dir/tests/ui/libliui_ui_atspi_bridge_test"

if ! command -v dbus-run-session >/dev/null 2>&1; then
    echo "atspi_bridge: missing required tool: dbus-run-session" >&2
    exit 2
fi
if [[ ! -x "$test_bin" ]]; then
    echo "atspi_bridge: building $test_bin" >&2
    cmake --build "$build_dir" --target libliui_ui_atspi_bridge_test
fi

exec dbus-run-session -- "$test_bin"
