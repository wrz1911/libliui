#!/usr/bin/env bash
# Registered in CTest via tests/integration/CMakeLists.txt.
# Runs only inside a private virtual KWin (--virtual) + private dbus-run-session
# and private XDG_RUNTIME_DIR; never touches the caller's Wayland display.
# Missing tools or unbuilt binaries print "SKIP:" (CTest marks Skipped).
set -euo pipefail

if [[ $# -lt 2 ]]; then echo "SKIP: expected <app> <injector>"; exit 0; fi
app="$1"
injector="$2"

for tool in dbus-run-session kwin_wayland timeout; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "SKIP: missing required tool: $tool"
        exit 0
    }
done
if [[ ! -x "$app" ]]; then
    echo "SKIP: test binary not built: $app"
    exit 0
fi
if [[ ! -x "$injector" ]]; then
    echo "SKIP: test binary not built: $injector"
    exit 0
fi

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
    "$TEST_APP" --mode lock --require-wayland &
    app_pid=$!
    sleep 2
    "$INJECTOR" pointer-lock 500 400 || {
        kill "$app_pid" 2>/dev/null || true
        wait "$app_pid" || true
        exit 1
    }
    wait "$app_pid"

    "$TEST_APP" --mode confine --require-wayland &
    app_pid=$!
    sleep 2
    "$INJECTOR" pointer-confine 500 400 950 400 || {
        kill "$app_pid" 2>/dev/null || true
        wait "$app_pid" || true
        exit 1
    }
    wait "$app_pid"
) >"$TEST_LOG" 2>&1
rc=$?
echo "$rc" >"$STATUS_FILE"
exit "$rc"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 45s dbus-run-session -- env \
    -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u DISPLAY -u XAUTHORITY \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    STATUS_FILE="$tmp/test.status" \
    TEST_LOG="$tmp/test.log" \
    TEST_APP="$app" \
    INJECTOR="$injector" \
    kwin_wayland --virtual --socket "$sock_name" \
    --width 1000 --height 800 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" \
    >"$tmp/out.log" 2>&1
kwin_rc=$?
set -e

if [[ -f "$tmp/test.log" ]]; then
    cat "$tmp/test.log"
fi
if [[ ! -f "$tmp/test.status" ]]; then
    echo "pointer_wayland: session did not finish (kwin rc=$kwin_rc)" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "pointer_wayland: test failed with rc=$test_rc" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
if [[ "$kwin_rc" != "0" && "$kwin_rc" != "124" ]]; then
    echo "pointer_wayland: kwin exited with rc=$kwin_rc" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
echo "pointer_wayland: passed"
