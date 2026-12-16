#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build_dir=${1:-"$repo_dir/build"}
test_bin="$build_dir/tests/ui/libliui_ui_runtime_scale_test"

for tool in dbus-run-session kwin_wayland kscreen-doctor qdbus6; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "multi_output_dpi: missing required tool: $tool" >&2
        exit 2
    fi
done
if [[ ! -x "$test_bin" ]]; then
    echo "multi_output_dpi: building $test_bin" >&2
    cmake --build "$build_dir" --target libliui_ui_runtime_scale_test
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/libliui-multi-output-XXXXXX")
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"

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

cat >"$tmp/session.sh" <<EOF
#!/bin/sh
set -u
kscreen-doctor output.Virtual-0.scale.1.0 >"$tmp/kscreen-0.log" 2>&1
kscreen-doctor output.Virtual-1.scale.1.5 >"$tmp/kscreen-1.log" 2>&1
sleep 0.5
"$test_bin" --require-wayland --expect-scale 1.5 >"$tmp/test.log" 2>&1 &
test_pid=\$!
sleep 2
qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.loadScript \
    "$tmp/move-to-virtual-1.js" >"$tmp/kwin-script.log" 2>&1
qdbus6 org.kde.KWin /Scripting org.kde.kwin.Scripting.start \
    >>"$tmp/kwin-script.log" 2>&1
wait \$test_pid
echo \$? >"$tmp/test.status"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 35s dbus-run-session -- env \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    kwin_wayland --virtual --output-count 2 --socket "libliui-multi-output-$$" \
    --width 1200 --height 900 --no-lockscreen --no-global-shortcuts \
    --no-kactivities --exit-with-session "$tmp/session.sh" >"$tmp/kwin.log" 2>&1
kwin_rc=$?
set -e

if [[ -f "$tmp/test.log" ]]; then
    cat "$tmp/test.log"
fi
if [[ ! -f "$tmp/test.status" ]]; then
    echo "multi_output_dpi: test did not finish (kwin rc=$kwin_rc)" >&2
    tail -30 "$tmp/kwin.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "multi_output_dpi: test failed with rc=$test_rc" >&2
    cat "$tmp/kwin-script.log" >&2 || true
    tail -30 "$tmp/kwin.log" >&2 || true
    exit 1
fi
if [[ "$kwin_rc" != "0" && "$kwin_rc" != "124" ]]; then
    echo "multi_output_dpi: kwin exited with rc=$kwin_rc" >&2
    exit 1
fi
echo "multi_output_dpi: passed (Virtual-0 1.0x -> Virtual-1 1.5x)"
