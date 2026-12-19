#!/usr/bin/env bash
# Install Jing's generated icons into the user's hicolor icon theme so the
# libliui-jing desktop entry, Wayland toplevel icon and tray IconName resolve.
# Usage: scripts/install-jing-icon.sh [icon-dir]
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
source_dir=${1:-"$root/assets/jing-icon"}
data_home=${XDG_DATA_HOME:-"$HOME/.local/share"}
sizes=(16 22 24 32 48 64 96 128 256 512)

for size in "${sizes[@]}"; do
    source_png="$source_dir/libliui-jing-$size.png"
    if [[ ! -f "$source_png" ]]; then
        echo "install-jing-icon: missing $source_png" >&2
        exit 1
    fi
    target_dir="$data_home/icons/hicolor/${size}x${size}/apps"
    install -d "$target_dir"
    install -m 0644 "$source_png" "$target_dir/libliui-jing.png"
    echo "installed $target_dir/libliui-jing.png"
done
