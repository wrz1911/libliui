#!/usr/bin/env bash
# Registered in CTest via tests/integration/CMakeLists.txt.
# Uses a temporary sshd instance and temporary keys; never touches system sshd.
set -euo pipefail

if [[ $# -lt 2 ]]; then
    echo "SKIP: expected <libliui_unixd> <client_test> arguments"
    exit 0
fi
daemon="$1"
client_test="$2"

for tool in sshd ssh ssh-keygen python3; do
    command -v "$tool" >/dev/null 2>&1 || {
        echo "SKIP: missing required tool: $tool"
        exit 0
    }
done
if [[ ! -x "$daemon" ]]; then
    echo "SKIP: libliui_unixd binary not built: $daemon"
    exit 0
fi
if [[ ! -x "$client_test" ]]; then
    echo "SKIP: client test binary not built: $client_test"
    exit 0
fi
sshd_bin=$(command -v sshd)

tmp=$(mktemp -d /tmp/libliui-ssh-unixd-XXXXXX)
tunnel_pid=""
daemon_pid=""
sshd_pid=""
cleanup() {
    for pid in "$tunnel_pid" "$daemon_pid" "$sshd_pid"; do
        if [ -n "$pid" ]; then
            kill "$pid" 2>/dev/null || true
        fi
    done
    for pid in "$tunnel_pid" "$daemon_pid" "$sshd_pid"; do
        if [ -n "$pid" ]; then
            wait "$pid" 2>/dev/null || true
        fi
    done
    rm -rf "$tmp"
}
trap cleanup EXIT

port=$(python3 - <<'PY'
import socket
s = socket.socket()
s.bind(("127.0.0.1", 0))
print(s.getsockname()[1])
s.close()
PY
)
ssh-keygen -q -t ed25519 -N '' -f "$tmp/host_key"
ssh-keygen -q -t ed25519 -N '' -f "$tmp/client_key"
cp "$tmp/client_key.pub" "$tmp/authorized_keys"
chmod 600 "$tmp/host_key" "$tmp/client_key" "$tmp/authorized_keys"

cat >"$tmp/sshd_config" <<EOF
Port $port
ListenAddress 127.0.0.1
HostKey $tmp/host_key
PidFile $tmp/sshd.pid
AuthorizedKeysFile $tmp/authorized_keys
UsePAM yes
PasswordAuthentication no
KbdInteractiveAuthentication no
PubkeyAuthentication yes
StrictModes no
LogLevel ERROR
EOF

"$sshd_bin" -D -e -f "$tmp/sshd_config" >"$tmp/sshd.out" 2>"$tmp/sshd.err" &
sshd_pid=$!
"$daemon" --socket "$tmp/remote.sock" >"$tmp/unixd.out" 2>"$tmp/unixd.err" &
daemon_pid=$!
for _ in $(seq 1 100); do
    [ -S "$tmp/remote.sock" ] && break
    sleep 0.05
done
sleep 0.3

ssh -p "$port" \
    -i "$tmp/client_key" \
    -o IdentitiesOnly=yes \
    -o BatchMode=yes \
    -o StrictHostKeyChecking=no \
    -o UserKnownHostsFile="$tmp/known_hosts" \
    -o ExitOnForwardFailure=yes \
    -N -L "$tmp/local.sock:$tmp/remote.sock" localhost \
    >"$tmp/ssh.out" 2>"$tmp/ssh.err" &
tunnel_pid=$!

for _ in $(seq 1 100); do
    [ -S "$tmp/local.sock" ] && break
    if ! kill -0 "$sshd_pid" 2>/dev/null; then
        cat "$tmp/sshd.err" >&2
        exit 1
    fi
    if ! kill -0 "$tunnel_pid" 2>/dev/null; then
        cat "$tmp/ssh.err" >&2
        exit 1
    fi
    sleep 0.05
done
if [ ! -S "$tmp/local.sock" ]; then
    echo "SSH streamlocal forwarding did not create a local socket" >&2
    cat "$tmp/ssh.err" >&2
    exit 1
fi

"$client_test" "$tmp/local.sock"
echo "SSH/PAM forwarding to libliui-unixd passed"
