#!/usr/bin/env bash
# Verify the SSH/PAM account path to libliui-unixd without touching system sshd
# configuration. Uses temporary host/client keys, a temporary sshd on localhost,
# and sshd's UsePAM=yes stack.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build=${1:-"$root/build"}
daemon="$build/libliui_unixd"
client_test="$build/tests/unixd/libliui_unix_client_test"

for tool in sshd ssh ssh-keygen python3; do
    command -v "$tool" >/dev/null || {
        echo "missing required tool: $tool" >&2
        exit 2
    }
done
test -x "$daemon" || { echo "missing $daemon" >&2; exit 2; }
test -x "$client_test" || { echo "missing $client_test" >&2; exit 2; }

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

/usr/bin/sshd -D -e -f "$tmp/sshd_config" >"$tmp/sshd.out" 2>"$tmp/sshd.err" &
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
