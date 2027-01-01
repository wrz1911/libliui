#!/usr/bin/env bash
# Run a small Wayland/Canvas/UI subset against Weston's headless backend
# with the lavapipe software Vulkan ICD. Intended for CI containers without
# a display or GPU. The test process must actually run, not silently SKIP.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

preset=${1:-jing}
build_dir=${LIBLIUI_HEADLESS_BUILD_DIR:-"$root/build-$preset"}

for tool in weston cmake ctest; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "ci_headless_wayland: missing required tool: $tool" >&2
        exit 2
    fi
done

icd=${LIBLIUI_HEADLESS_VK_ICD:-}
if [[ -z "$icd" ]]; then
    for candidate in \
        /usr/share/vulkan/icd.d/lvp_icd.json \
        /usr/share/vulkan/icd.d/lvp_icd.x86_64.json; do
        if [[ -f "$candidate" ]]; then
            icd=$candidate
            break
        fi
    done
fi
if [[ -z "$icd" || ! -f "$icd" ]]; then
    echo "ci_headless_wayland: lavapipe ICD not found (install vulkan-swrast)" >&2
    exit 2
fi

tmp=$(mktemp -d /tmp/libliui-headless-wayland-XXXXXX)
runtime="$tmp/run"
mkdir -p "$runtime"
chmod 700 "$runtime"
weston_pid=
cleanup() {
    if [[ -n "$weston_pid" ]]; then
        kill "$weston_pid" 2>/dev/null || true
        wait "$weston_pid" 2>/dev/null || true
    fi
    rm -rf "$tmp"
}
trap cleanup EXIT

export XDG_RUNTIME_DIR="$runtime"
weston --backend=headless --socket=libliui-ci-headless \
    --width=800 --height=600 --fake-seat >"$tmp/weston.log" 2>&1 &
weston_pid=$!

for _ in $(seq 1 100); do
    if [[ -S "$runtime/libliui-ci-headless" ]]; then
        break
    fi
    if ! kill -0 "$weston_pid" 2>/dev/null; then
        echo "ci_headless_wayland: weston exited before creating its socket" >&2
        tail -40 "$tmp/weston.log" >&2 || true
        exit 1
    fi
    sleep 0.1
done
if [[ ! -S "$runtime/libliui-ci-headless" ]]; then
    echo "ci_headless_wayland: weston did not create its socket" >&2
    tail -40 "$tmp/weston.log" >&2 || true
    exit 1
fi
# Let the desktop shell advertise xdg_wm_base and the seat.
sleep 1

unset WAYLAND_SOCKET DISPLAY
export WAYLAND_DISPLAY=libliui-ci-headless
export VK_ICD_FILENAMES="$icd"

echo "ci_headless_wayland: build headless test targets (preset=$preset)"
cmake --build --preset "$preset" --target \
    libliui_core_canvas_wayland_test \
    libliui_core_input_wayland_test \
    libliui_ui_button_wayland_test

echo "ci_headless_wayland: run Canvas/UI Wayland tests (ICD=$icd)"
if ! ctest --test-dir "$build_dir" \
        -R '^(core\.canvas_wayland|core\.input_wayland|ui\.button_wayland)$' \
        --output-on-failure | tee "$tmp/ctest.log"; then
    exit 1
fi

if grep -Eq '\*\*\*Skipped|The following tests did not run' "$tmp/ctest.log"; then
    echo "ci_headless_wayland: tests were skipped; headless Wayland was not available" >&2
    exit 1
fi
if ! grep -q '100% tests passed' "$tmp/ctest.log"; then
    echo "ci_headless_wayland: expected three passing Wayland tests" >&2
    exit 1
fi

echo "ci_headless_wayland: passed"
