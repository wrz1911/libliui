#!/usr/bin/env bash
# AT-SPI bridge test on a private session bus (never touches desktop bus).
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "SKIP: missing atspi_bridge test binary argument"
    exit 0
fi
test_bin="$1"

if ! command -v dbus-run-session >/dev/null 2>&1; then
    echo "SKIP: missing required tool: dbus-run-session"
    exit 0
fi
if [[ ! -x "$test_bin" ]]; then
    echo "SKIP: test binary not built: $test_bin"
    exit 0
fi

exec env -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u DISPLAY -u XAUTHORITY \
    dbus-run-session -- "$test_bin"
