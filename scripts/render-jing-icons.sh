#!/usr/bin/env bash
# Regenerate Jing's application and tray icon PNGs with libliui_jing_icon.
# Usage: scripts/render-jing-icons.sh [icon-binary] [output-dir]
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
binary=${1:-}
out=${2:-"$root/assets/jing-icon"}

if [[ -z "$binary" ]]; then
    for candidate in "$root/build/libliui_jing_icon" \
                     "$root/build-jing-release/libliui_jing_icon" \
                     "$root/build-jing-image/libliui_jing_icon"; do
        if [[ -x "$candidate" ]]; then
            binary="$candidate"
            break
        fi
    done
fi

if [[ -z "$binary" || ! -x "$binary" ]]; then
    echo "render-jing-icons: libliui_jing_icon not found; build target libliui_jing_icon first" >&2
    exit 1
fi

exec "$binary" --all --out-dir "$out"
