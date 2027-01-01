#!/usr/bin/env bash
# Two virtual outputs (Virtual-0 at 1.0x and Virtual-1 at 1.5x) in an isolated
# virtual KWin; moving the window between them must update scale and layout.
set -euo pipefail

if [[ $# -lt 1 ]]; then
    echo "SKIP: missing runtime_scale test binary argument"
    exit 0
fi
test_bin="$1"

for tool in dbus-run-session kwin_wayland kscreen-doctor qdbus6 timeout; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "SKIP: missing required tool: $tool"
        exit 0
    }
done
if [[ ! -x "$test_bin" ]]; then
    echo "SKIP: test binary not built: $test_bin"
    exit 0
fi

tmp=$(mktemp -d /tmp/libliui-multi-output-XXXXXX)
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
sock_name="libliui-multi-output-$$-$RANDOM"

cat >"$tmp/move-to-virtual-1.js" <<'EOF'
let target = null;
const windows = workspace.windowList();
for (let i = 0; i < windows.length; ++i) {
    if (windows[i].caption.indexOf("runtime scale test") >= 0) {
        target = windows[i];
    }
}
let destination = null;
const screens = workspace.screens;
for (let i = 0; i < screens.length; ++i) {
    if (screens[i].name === "Virtual-1") {
        destination = screens[i];
    }
}
if (target && destination) {
    workspace.sendClientToScreen(target, destination);
}
EOF

cat >"$tmp/session.sh" <<'EOF'
#!/bin/sh
(
    set -e
    kscreen-doctor output.Virtual-0.scale.1.0
    kscreen-doctor output.Virtual-1.scale.1.5
    sleep 0.5
    "$TEST_BIN" --require-wayland --expect-scale 1.5 &
    test_pid=$!
    sleep 2
    qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript "$SCRIPT_JS"
    qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.start
    wait "$test_pid"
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
    SCRIPT_JS="$tmp/move-to-virtual-1.js" \
    kwin_wayland --virtual --output-count 2 --socket "$sock_name" \
    --width 1200 --height 900 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" \
    >"$tmp/out.log" 2>&1
kwin_rc=$?
set -e

cat "$tmp/test.log" 2>/dev/null || true
if [[ ! -f "$tmp/test.status" ]]; then
    echo "multi_output_dpi: test did not finish (kwin rc=$kwin_rc)" >&2
    tail -40 "$tmp/out.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "multi_output_dpi: test failed with rc=$test_rc" >&2
    tail -40 "$tmp/out.log" >&2 || true
    exit 1
fi
if [[ "$kwin_rc" != "0" && "$kwin_rc" != "124" ]]; then
    echo "multi_output_dpi: kwin exited with rc=$kwin_rc" >&2
    exit 1
fi
echo "multi_output_dpi: passed (Virtual-0 1.0x -> Virtual-1 1.5x)"
