#!/usr/bin/env bash
# Wayland/KWin runtime scale change on an isolated virtual output: launches the
# app at 1.0x, changes Virtual-0 scale via kscreen-doctor, expects live re-layout.
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "SKIP: missing runtime_scale test binary argument"
    exit 0
fi
test_bin="$1"
target_scale="1.5"
if [[ $# -ge 2 ]]; then
    target_scale="$2"
fi

for tool in dbus-run-session kwin_wayland kscreen-doctor timeout; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "SKIP: missing required tool: $tool"
        exit 0
    }
done
if [[ ! -x "$test_bin" ]]; then
    echo "SKIP: test binary not built: $test_bin"
    exit 0
fi

tmp=$(mktemp -d /tmp/libliui-runtime-scale-XXXXXX)
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
sock_name="libliui-runtime-scale-$$-$RANDOM"

cat >"$tmp/session.sh" <<'EOF'
#!/bin/sh
"$TEST_BIN" --require-wayland --expect-scale "$TARGET_SCALE" >"$TEST_LOG" 2>&1 &
app_pid=$!
sleep 2
kscreen-doctor "output.Virtual-0.scale.$TARGET_SCALE" >"$KSCREEN_LOG" 2>&1 || true
wait "$app_pid"
rc=$?
echo "$rc" >"$STATUS_FILE"
exit "$rc"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 30s dbus-run-session -- env \
    -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u DISPLAY -u XAUTHORITY \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    STATUS_FILE="$tmp/test.status" \
    TEST_LOG="$tmp/test.log" \
    KSCREEN_LOG="$tmp/kscreen.log" \
    TEST_BIN="$test_bin" \
    TARGET_SCALE="$target_scale" \
    kwin_wayland --virtual --socket "$sock_name" \
    --width 1200 --height 900 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" \
    >"$tmp/kwin.log" 2>&1
kwin_rc=$?
set -e

cat "$tmp/test.log" 2>/dev/null || true
if [[ ! -f "$tmp/test.status" ]]; then
    echo "runtime_scale: test did not finish (kwin rc=$kwin_rc)" >&2
    cat "$tmp/kscreen.log" >&2 || true
    tail -40 "$tmp/kwin.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "runtime_scale: test failed with rc=$test_rc" >&2
    cat "$tmp/kscreen.log" >&2 || true
    exit 1
fi
echo "runtime_scale: passed (scale=$target_scale)"
