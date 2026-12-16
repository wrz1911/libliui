#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build_dir="$repo_dir/build"
update=0
for argument in "$@"; do
    case "$argument" in
        --update)
            update=1
            ;;
        *)
            build_dir="$argument"
            ;;
    esac
done
baseline="$repo_dir/tests/ui/expected_graphic_signature.txt"
test_bin="$build_dir/tests/ui/libliui_ui_graphic_regression_test"

for tool in dbus-run-session kwin_wayland; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "graphic_regression: missing required tool: $tool" >&2
        exit 2
    fi
done
if [[ ! -x "$test_bin" ]]; then
    echo "graphic_regression: building $test_bin" >&2
    cmake --build "$build_dir" --target libliui_ui_graphic_regression_test
fi

tmp=$(mktemp -d "${TMPDIR:-/tmp}/libliui-graphic-XXXXXX")
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"

mode="--check"
if [[ "$update" -eq 1 ]]; then
    mode="--write"
fi
baseline_arg="\"$baseline\""
cat >"$tmp/session.sh" <<EOF
#!/bin/sh
set -u
"$test_bin" --require-wayland $mode $baseline_arg >"$tmp/test.log" 2>&1
echo \$? >"$tmp/test.status"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 30s dbus-run-session -- env \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    kwin_wayland --virtual --socket "libliui-graphic-$$" --width 1200 --height 900 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" >"$tmp/kwin.log" 2>&1
kwin_rc=$?
set -e

if [[ -f "$tmp/test.log" ]]; then
    cat "$tmp/test.log"
fi
if [[ ! -f "$tmp/test.status" ]]; then
    echo "graphic_regression: test did not finish (kwin rc=$kwin_rc)" >&2
    tail -30 "$tmp/kwin.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "graphic_regression: test failed with rc=$test_rc" >&2
    tail -30 "$tmp/kwin.log" >&2 || true
    exit 1
fi
if [[ "$kwin_rc" != "0" && "$kwin_rc" != "124" ]]; then
    echo "graphic_regression: kwin exited with rc=$kwin_rc" >&2
    exit 1
fi
if [[ "$update" -eq 1 ]]; then
    echo "graphic_regression: baseline updated"
else
    echo "graphic_regression: passed"
fi
