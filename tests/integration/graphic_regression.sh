#!/usr/bin/env bash
# Registered in CTest via tests/integration/CMakeLists.txt.
# Runs only inside a private virtual KWin (--virtual) + private dbus-run-session
# and private XDG_RUNTIME_DIR; never touches the caller's Wayland display.
# Missing tools or unbuilt binaries print "SKIP:" (CTest marks Skipped).
set -euo pipefail

if [[ $# -lt 2 ]]; then echo "SKIP: expected <test_bin> <baseline>"; exit 0; fi
test_bin="$1"
baseline="$2"
mode="--check"
if [[ $# -ge 3 ]]; then
    mode="$3"
fi

for tool in dbus-run-session kwin_wayland timeout; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "SKIP: missing required tool: $tool"
        exit 0
    }
done
if [[ ! -x "$test_bin" ]]; then
    echo "SKIP: test binary not built: $test_bin"
    exit 0
fi
if [[ ! -f "$baseline" ]]; then echo "SKIP: missing baseline $baseline"; exit 0; fi

tmp=$(mktemp -d /tmp/libliui-integ-XXXXXX)
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
sock_name="libliui-integ-$$-$RANDOM"

cat >"$tmp/session.sh" <<'EOF'
#!/bin/sh
(
    set -e
    "$TEST_BIN" --require-wayland "$MODE" "$BASELINE"
) >"$TEST_LOG" 2>&1
rc=$?
echo "$rc" >"$STATUS_FILE"
exit "$rc"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 35s dbus-run-session -- env \
    -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u DISPLAY -u XAUTHORITY \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    STATUS_FILE="$tmp/test.status" \
    TEST_LOG="$tmp/test.log" \
    TEST_BIN="$test_bin" \
    BASELINE="$baseline" \
    MODE="$mode" \
    kwin_wayland --virtual --socket "$sock_name" \
    --width 1200 --height 900 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" \
    >"$tmp/out.log" 2>&1
kwin_rc=$?
set -e

if [[ -f "$tmp/test.log" ]]; then
    cat "$tmp/test.log"
fi
if [[ ! -f "$tmp/test.status" ]]; then
    echo "graphic_regression_wayland: session did not finish (kwin rc=$kwin_rc)" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "graphic_regression_wayland: test failed with rc=$test_rc" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
if [[ "$kwin_rc" != "0" && "$kwin_rc" != "124" ]]; then
    echo "graphic_regression_wayland: kwin exited with rc=$kwin_rc" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
echo "graphic_regression_wayland: passed"
