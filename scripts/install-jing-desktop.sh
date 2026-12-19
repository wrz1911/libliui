#!/usr/bin/env bash
# Install Jing's desktop entry (and optionally the autostart entry) for the
# current user. Uses the installed binary when present, otherwise the build
# binary passed as the first argument or build/libliui_jing.
# Usage: scripts/install-jing-desktop.sh [--autostart] [JING_BIN]
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)
data_home=${XDG_DATA_HOME:-"$HOME/.local/share"}
config_home=${XDG_CONFIG_HOME:-"$HOME/.config"}
autostart=0
binary=""
for argument in "$@"; do
    case "$argument" in
        --autostart) autostart=1 ;;
        *) binary="$argument" ;;
    esac
done
if [[ -z "$binary" ]]; then
    if [[ -x "$root/build/libliui_jing" ]]; then
        binary="$root/build/libliui_jing"
    elif command -v libliui_jing >/dev/null 2>&1; then
        binary=$(command -v libliui_jing)
    else
        echo "install-jing-desktop: cannot find libliui_jing; pass its path" >&2
        exit 1
    fi
fi
if [[ ! -x "$binary" ]]; then
    echo "install-jing-desktop: $binary is not executable" >&2
    exit 1
fi

install_dir="$data_home/applications"
mkdir -p "$install_dir"
sed "s|@JING_BIN@|$binary|g" \
    "$root/assets/libliui-jing.desktop.in" > "$install_dir/libliui-jing.desktop"
echo "installed $install_dir/libliui-jing.desktop"

if [[ "$autostart" == 1 ]]; then
    mkdir -p "$config_home/autostart"
    sed "s|@JING_BIN@|$binary|g" \
        "$root/assets/libliui-jing-autostart.desktop.in" \
        > "$config_home/autostart/libliui-jing.desktop"
    echo "installed $config_home/autostart/libliui-jing.desktop"
fi
