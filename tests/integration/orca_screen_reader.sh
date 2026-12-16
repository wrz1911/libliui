#!/usr/bin/env bash
set -euo pipefail

repo_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build_dir=${1:-"$repo_dir/build"}
preview="$build_dir/libliui_ui_preview_demo"

for tool in dbus-run-session kwin_wayland gdbus orca; do
    if ! command -v "$tool" >/dev/null 2>&1; then
        echo "orca_screen_reader: missing required tool: $tool" >&2
        exit 2
    fi
done
if [[ ! -x "$preview" ]]; then
    cmake --build "$build_dir" --target libliui_ui_preview_demo
fi

tmp=$(mktemp -d /tmp/libliui-orca-XXXXXX)
cleanup() {
    if [[ "${ORCA_SCREEN_READER_KEEP:-0}" == 1 ]]; then
        echo "orca_screen_reader: kept $tmp" >&2
    else
        rm -rf "$tmp"
    fi
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"

cat > "$tmp/session.sh" <<EOF
#!/bin/sh
"$preview" --atspi --quit-after-ms 12000 &
APP_PID=\$!
sleep 1
orca --debug-file "$tmp/orca.log" --speech-system spiel &
ORCA_PID=\$!
sleep 4
gdbus call --session --dest org.gnome.Orca1.Service \
  --object-path /org/gnome/Orca1/Service/FlatReviewPresenter \
  --method org.gnome.Orca1.FlatReviewPresenter.SayAll true \
  > "$tmp/call.log" 2>&1 || true
sleep 5
kill \$ORCA_PID 2>/dev/null || true
wait \$APP_PID 2>/dev/null || true
wait \$ORCA_PID 2>/dev/null || true
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 30s dbus-run-session -- env \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    kwin_wayland --virtual --socket "libliui-orca-$$" \
    --width 1000 --height 700 --no-lockscreen --no-global-shortcuts \
    --no-kactivities --exit-with-session "$tmp/session.sh" \
    > "$tmp/session.log" 2>&1
session_rc=$?
set -e

failed=0
if [[ $session_rc -ne 0 ]]; then
    echo "orca_screen_reader: KWin session exited with $session_rc" >&2
    tail -40 "$tmp/session.log" >&2
    failed=1
fi

check_log() {
    if ! grep -Fq -- "$1" "$tmp/orca.log"; then
        echo "orca_screen_reader: missing Orca log marker: $1" >&2
        failed=1
    fi
}

check_log "Active window is [window: 'libliui_ui · 通用控件预览'"
check_log "SPEECH OUTPUT: 'libliui_ui · 通用控件预览'"
check_log "SPEECH OUTPUT: '保存 取消 重置 应用 保存 取消 重置 应用'"
check_log "SPEECH OUTPUT: '输入名称 输入 Ctrl K 奇门'"
check_log "SPEECH OUTPUT: '天地玄黄，宇宙洪荒。"

if [[ $failed -ne 0 ]]; then
    echo "orca_screen_reader: failed (log: $tmp/orca.log)" >&2
    exit 1
fi
echo "Orca screen reader test passed"
