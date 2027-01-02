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

    # Offline local docs and libliui_log / libliui_core pkg-config closure guards.
    test -f "$prefix/share/doc/libliui/README.md"
    test -f "$prefix/share/doc/libliui/llms.txt"
    test -f "$prefix/share/doc/libliui/docs/LLM-API-INDEX.md"
    test -x "$prefix/bin/libliui-lap"
    pc_prefix_dir="$prefix/lib/pkgconfig"
    if [ -d "$pc_prefix_dir" ]; then
        pcdir_real="$pc_prefix_dir"
        if [ -d "$prefix/share/pkgconfig" ]; then pcdir_real="$pc_prefix_dir:$prefix/share/pkgconfig"; fi
        pc_check=$(mktemp -d /tmp/libliui-pc-smoke-XXXXXX)
        tmpdirs+=("$pc_check")
        printf '#include <libliui/core/log.h>\nint main(){ libliui_log_min_level_set(1); return 0; }\n' > "$pc_check/pc_core.cpp"
        # libliui_core must bring libliui_log via Requires (no explicit libliui_log on command line)
        PKG_CONFIG_PATH="$pcdir_real" clang++ -std=c++26 "$pc_check/pc_core.cpp" \
            $(PKG_CONFIG_PATH="$pcdir_real" pkg-config --cflags --libs libliui_core) \
            -Wl,-rpath,"$prefix/lib" -o "$pc_check/pc_core"
        # Every non-static installed .pc must produce a non-broken -L/-l link line
        for pc in "$pc_prefix_dir"/libliui*.pc; do
            [ -f "$pc" ] || continue
            case "$pc" in *_static.pc) continue ;; esac
            name=$(basename "$pc" .pc)
            out_flags=$(PKG_CONFIG_PATH="$pcdir_real" pkg-config --libs "$name")
            case "$out_flags" in *"-L -l"*|*" -L "*) echo "corrupt pc flags for $name: $out_flags" >&2; exit 1 ;; esac
        done
    fi
done
