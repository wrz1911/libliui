#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build=${1:-"$root/build"}
app="$build/tests/integration/libliui_hdr_raw_verify_test"

for tool in dbus-run-session kwin_wayland cmake; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "missing required tool: $tool" >&2
        exit 2
    fi
done

cmake --build "$build" --target libliui_hdr_raw_verify_test >/dev/null

tmp=$(mktemp -d /tmp/libliui-hdr-raw-XXXXXX)
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
cat >"$tmp/session.sh" <<'EOF'
#!/bin/sh
set -e
"$TEST_APP" --mode scrgb --level 1.0 --require-wayland
"$TEST_APP" --mode scrgb --level 0.5 --require-wayland
"$TEST_APP" --mode bt2100 --level 1.0 --require-wayland
"$TEST_APP" --mode bt2100 --level 0.5 --require-wayland
"$TEST_APP" --mode display-p3 --level 1.0 --require-wayland
"$TEST_APP" --mode display-p3 --level 0.5 --require-wayland
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 35s dbus-run-session -- env \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    TEST_APP="$app" \
    kwin_wayland --virtual --socket "libliui-hdr-raw-$$" \
    --width 1000 --height 800 --no-lockscreen --no-global-shortcuts \
    --no-kactivities --exit-with-session "$tmp/session.sh" \
    >"$tmp/out.log" 2>&1
rc=$?
set -e
if [ "$rc" -ne 0 ]; then
    tail -120 "$tmp/out.log"
    echo "HDR raw verification failed (kwin exit code $rc)" >&2
else
    grep '^mode=' "$tmp/out.log" || true
fi
exit "$rc"
