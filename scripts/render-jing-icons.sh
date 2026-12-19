#!/usr/bin/env bash
# Regenerate Jing's application icon PNGs with the public libliui Canvas path.
# Usage: scripts/render-jing-icons.sh [icon-binary] [output-dir]
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
binary=${1:-"$root/build/libliui_jing_icon"}
out=${2:-"$root/assets/jing-icon"}
sizes=(16 22 24 32 48 64 96 128 256 512)

if [[ ! -x "$binary" ]]; then
    echo "render-jing-icons: missing $binary (build libliui_jing_icon first)" >&2
    exit 1
fi
mkdir -p "$out"
for size in "${sizes[@]}"; do
    "$binary" --size "$size" --out "$out/libliui-jing-$size.png"
done
