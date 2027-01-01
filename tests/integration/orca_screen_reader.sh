#!/usr/bin/env bash
# Registered in CTest via tests/integration/CMakeLists.txt.
# Runs only inside a private virtual KWin (--virtual) + private dbus-run-session
# and private XDG_RUNTIME_DIR; never touches the caller's Wayland display.
# Missing tools or unbuilt binaries print "SKIP:" (CTest marks Skipped).
set -euo pipefail

if [[ $# -lt 1 ]]; then echo "SKIP: missing preview binary argument"; exit 0; fi
preview="$1"

for tool in dbus-run-session kwin_wayland timeout gdbus orca; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "SKIP: missing required tool: $tool"
        exit 0
    }
done
if [[ ! -x "$preview" ]]; then
    echo "SKIP: test binary not built: $preview"
    exit 0
fi

tmp=$(mktemp -d /tmp/libliui-integ-XXXXXX)
cleanup() {
    rm -rf "$tmp"
}
trap cleanup EXIT
mkdir -p "$tmp/config" "$tmp/cache" "$tmp/state" "$tmp/run"
chmod 700 "$tmp/run"
sock_name="libliui-integ-$$-$RANDOM"

cat >"$tmp/session.sh" <<'EOF'
#!/bin/sh
(
    "$PREVIEW" --atspi --quit-after-ms 12000 &
    APP_PID=$!
    sleep 1
    orca --debug-file "$ORCA_LOG" --speech-system spiel &
    ORCA_PID=$!
    sleep 4
    gdbus call --session --dest org.gnome.Orca1.Service   --object-path /org/gnome/Orca1/Service/FlatReviewPresenter   --method org.gnome.Orca1.FlatReviewPresenter.SayAll true || true
    sleep 5
    kill $ORCA_PID 2>/dev/null || true
    wait $APP_PID 2>/dev/null || true
    wait $ORCA_PID 2>/dev/null || true
) >"$TEST_LOG" 2>&1
rc=$?
echo "$rc" >"$STATUS_FILE"
exit "$rc"
EOF
chmod +x "$tmp/session.sh"

set +e
timeout 35s dbus-run-session -- env \
    -u WAYLAND_DISPLAY -u WAYLAND_SOCKET -u DISPLAY -u XAUTHORITY \
    XDG_RUNTIME_DIR="$tmp/run" \
    XDG_CONFIG_HOME="$tmp/config" \
    XDG_CACHE_HOME="$tmp/cache" \
    XDG_STATE_HOME="$tmp/state" \
    STATUS_FILE="$tmp/test.status" \
    TEST_LOG="$tmp/test.log" \
    PREVIEW="$preview" \
    ORCA_LOG="$tmp/orca.log" \
    kwin_wayland --virtual --socket "$sock_name" \
    --width 1000 --height 700 \
    --no-lockscreen --no-global-shortcuts --no-kactivities \
    --exit-with-session "$tmp/session.sh" \
    >"$tmp/out.log" 2>&1
kwin_rc=$?
set -e

if [[ -f "$tmp/test.log" ]]; then
    cat "$tmp/test.log"
fi
if [[ ! -f "$tmp/test.status" ]]; then
    echo "orca_screen_reader: session did not finish (kwin rc=$kwin_rc)" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
test_rc=$(cat "$tmp/test.status")
if [[ "$test_rc" != "0" ]]; then
    echo "orca_screen_reader: test failed with rc=$test_rc" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
failed=0
while IFS= read -r marker; do
    if [[ ! -f "$tmp/orca.log" ]] || ! grep -Fq -- "$marker" "$tmp/orca.log"; then
        echo "orca_screen_reader: missing Orca log marker: $marker" >&2
        failed=1
    fi
done <<'MARKERS'
Active window is [window: 'libliui_ui · 通用控件预览'
SPEECH OUTPUT: 'libliui_ui · 通用控件预览'
SPEECH OUTPUT: '保存 取消 重置 应用 保存 取消 重置 应用'
SPEECH OUTPUT: '输入名称 输入 Ctrl K 奇门'
SPEECH OUTPUT: '天地玄黄，宇宙洪荒。
MARKERS
if [[ "$failed" -ne 0 ]]; then
    tail -40 "$tmp/orca.log" >&2 2>/dev/null || true
    exit 1
fi
if [[ "$kwin_rc" != "0" && "$kwin_rc" != "124" ]]; then
    echo "orca_screen_reader: kwin exited with rc=$kwin_rc" >&2
    tail -60 "$tmp/out.log" >&2 || true
    exit 1
fi
echo "Orca screen reader test passed"
