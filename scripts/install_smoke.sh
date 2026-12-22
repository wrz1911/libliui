#!/usr/bin/env bash
# Install a built preset into a temporary prefix and build external consumers.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
cd "$root"

presets=${*:-"static media-static file-picker-static jing-static"}
jobs=${LIBLIUI_CI_JOBS:-$(nproc)}
tmpdirs=()
cleanup() {
    for dir in "${tmpdirs[@]}"; do
        rm -rf "$dir"
    done
}
trap cleanup EXIT

for preset in $presets; do
    echo "== install smoke: $preset =="
    cmake --preset "$preset"
    cmake --build --preset "$preset" -j "$jobs"
    case "$preset" in
        dev) build_dir=build ;;
        static) build_dir=build-static ;;
        *) build_dir="build-$preset" ;;
    esac
    prefix=$(mktemp -d /tmp/libliui-install-smoke-XXXXXX)
    tmpdirs+=("$prefix")
    cmake --install "$build_dir" --prefix "$prefix"

    for mode in shared static; do
        consumer=$(mktemp -d /tmp/libliui-consumer-smoke-XXXXXX)
        tmpdirs+=("$consumer")
        static_flag=OFF
        if [ "$mode" = static ]; then
            static_flag=ON
        fi
        echo "-- external consumer: $mode --"
        cmake -S tests/install -B "$consumer" \
            -DCMAKE_PREFIX_PATH="$prefix" \
            -DCMAKE_C_COMPILER=clang \
            -DCMAKE_CXX_COMPILER=clang++ \
            -DLIBLIUI_SMOKE_STATIC="$static_flag"
        cmake --build "$consumer" -j "$jobs"
        ctest --test-dir "$consumer" --output-on-failure
    done
done
