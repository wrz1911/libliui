#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build_dir=${1:-"$repo_dir/build"}
target_scale=${2:-1.5}
test_bin="$build_dir/tests/ui/libliui_ui_runtime_scale_test"

for tool in dbus-run-session kwin_wayland kscreen-doctor; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "runtime_scale: missing required tool: $tool" >&2
        exit 2
    fi
done

if [[ ! -x "$test_bin" ]]; then
    echo "runtime_scale: building $test_bin" >&2
    cmake --build "$build_dir" --target libliui_ui_runtime_scale_test
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/libliui-runtime-scale-XXXXXX")
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"

cat >"$tmp/session.sh" <<EOF
#!/bin/sh
set -u
"$test_bin" --require-wayland --expect-scale "$target_scale" >"$tmp/test.log" 2>&1 &
pid=\$!
sleep 2
kscreen-doctor "output.Virtual-0.scale.$target_scale" >"$tmp/kscreen.log" 2>&1
echo \$? >"$tmp/kscreen.status"
wait \$pid
echo \$? >"$tmp/test.status"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 30s dbus-run-session -- env \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    kwin_wayland --virtual --socket "libliui-runtime-scale-$$" --width 1200 --height 900 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" >"$tmp/kwin.log" 2>&1
kwin_rc=$?
set -e

if [[ -f "$tmp/test.log" ]]; then
    cat "$tmp/test.log"
fi
if [[ ! -f "$tmp/test.status" ]]; then
    echo "runtime_scale: test did not finish (kwin rc=$kwin_rc)" >&2
    if [[ -f "$tmp/kscreen.status" ]]; then
        echo "runtime_scale: kscreen-doctor rc=$(cat "$tmp/kscreen.status")" >&2
    fi
    tail -30 "$tmp/kwin.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
kscreen_rc=$(cat "$tmp/kscreen.status" 2>/dev/null || echo 1)
if [[ "$kscreen_rc" != "0" ]]; then
    echo "runtime_scale: kscreen-doctor failed with rc=$kscreen_rc" >&2
    cat "$tmp/kscreen.log" >&2 || true
    exit 1
fi
if [[ "$test_rc" != "0" ]]; then
    echo "runtime_scale: integration test failed with rc=$test_rc" >&2
    tail -30 "$tmp/kwin.log" >&2 || true
    exit 1
fi
if [[ "$kwin_rc" != "0" ]]; then
    echo "runtime_scale: kwin exited with rc=$kwin_rc" >&2
    if [[ "$kwin_rc" != "124" ]]; then
        exit 1
    fi
fi
echo "runtime_scale: passed (scale=$target_scale)"
