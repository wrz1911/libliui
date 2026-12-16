#!/usr/bin/env bash
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build=${1:-"$root/build"}
app="$build/tests/integration/libliui_pointer_e2e_test"
injector="$build/tests/integration/libliui_fake_input_injector"

for tool in dbus-run-session kwin_wayland cmake; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "missing required tool: $tool" >&2
        exit 2
    fi
done

cmake --build "$build" --target libliui_pointer_e2e_test \
    libliui_fake_input_injector >/dev/null

tmp=$(mktemp -d /tmp/libliui-pointer-e2e-XXXXXX)
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
cat >"$tmp/session.sh" <<'EOF'
#!/bin/sh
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
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 45s dbus-run-session -- env \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    TEST_APP="$app" \
    INJECTOR="$injector" \
    kwin_wayland --virtual --socket "libliui-pointer-e2e-$$" \
    --width 1000 --height 800 --no-lockscreen --no-global-shortcuts \
    --no-kactivities --exit-with-session "$tmp/session.sh" \
    >"$tmp/out.log" 2>&1
rc=$?
set -e
if [ "$rc" -ne 0 ]; then
    tail -120 "$tmp/out.log"
    echo "pointer e2e failed (kwin exit code $rc)" >&2
fi
exit "$rc"
