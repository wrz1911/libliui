#!/usr/bin/env bash
# Verify the SSH password/PAM code path to libliui-unixd without touching the
# host's sshd/PAM configuration or system accounts.
#
# The test runs sshd inside a private user+mount namespace where the current
# user is mapped to namespace root and a temporary PAM service uses pam_permit.
# It exercises OpenSSH's PasswordAuthentication + UsePAM path and SSH
# streamlocal forwarding; it does not verify a real system password or the
# host's PAM policy.
set -euo pipefail

root=$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)
build=${1:-"$root/build"}
daemon="$build/libliui_unixd"
client_test="$build/tests/unixd/libliui_unix_client_test"

for tool in sshd ssh ssh-keygen ssh-keyscan sshpass unshare mount awk \
    newuidmap newgidmap python3; do
    command -v "$tool" >/dev/null || {
        echo "missing required tool: $tool" >&2
        exit 2
    }
done
test -x "$daemon" || { echo "missing $daemon" >&2; exit 2; }
test -x "$client_test" || { echo "missing $client_test" >&2; exit 2; }
test -e /usr/lib/security/pam_permit.so || {
    echo "missing pam_permit.so" >&2
    exit 2
}

user=$(id -un)
uid=$(id -u)
gid=$(id -g)
read -r subuid_start subuid_count <<<"$(awk -F: -v u="$user" \
    '$1 == u { print $2, $3; exit }' /etc/subuid)"
read -r subgid_start subgid_count <<<"$(awk -F: -v u="$user" \
    '$1 == u { print $2, $3; exit }' /etc/subgid)"
if [ -z "${subuid_start:-}" ] || [ -z "${subgid_start:-}" ] ||
    [ "${subuid_count:-0}" -lt 1 ] || [ "${subgid_count:-0}" -lt 1 ]; then
    echo "no /etc/subuid or /etc/subgid range for $user" >&2
    exit 2
fi

tmp=$(mktemp -d /tmp/libliui-ssh-unixd-password-XXXXXX)
tunnel_pid=""
daemon_pid=""
sshd_pid=""
unshare_pid=""
cleanup() {
    for pid in "$tunnel_pid" "$daemon_pid" "$sshd_pid" "$unshare_pid"; do
        if [ -n "$pid" ]; then
            kill "$pid" 2>/dev/null || true
        fi
    done
    for pid in "$tunnel_pid" "$daemon_pid" "$sshd_pid" "$unshare_pid"; do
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
cat >"$tmp/pam_sshd" <<'PAM'
auth required pam_permit.so
account required pam_permit.so
session required pam_permit.so
password required pam_permit.so
PAM
mkdir -p "$tmp/run/sshd" "$tmp/empty"
cat >"$tmp/sshd_config" <<CFG
Port $port
ListenAddress 127.0.0.1
HostKey $tmp/host_key
PidFile $tmp/sshd.pid
UsePAM yes
PasswordAuthentication yes
KbdInteractiveAuthentication no
PubkeyAuthentication no
PermitRootLogin yes
StrictModes no
LogLevel ERROR
UseDNS no
AuthorizedKeysFile none
AllowTcpForwarding yes
AllowStreamLocalForwarding yes
CFG

sshd_bin=$(command -v sshd)
# The bind mounts below live only in this private mount namespace. The
# namespace root is the current host user; no host account or file is changed.
unshare -U \
    --map-users "0:$uid:1" --map-users "1:$subuid_start:$subuid_count" \
    --map-groups "0:$gid:1" --map-groups "1:$subgid_start:$subgid_count" \
    -m --propagation private \
    bash -c "mount --make-rprivate / &&
        mount --bind '$tmp/run' /run &&
        mount --bind '$tmp/empty' /usr/share/empty.sshd &&
        mount --bind '$tmp/empty' /run/sshd &&
        mount --bind '$tmp/pam_sshd' /etc/pam.d/sshd &&
        exec '$sshd_bin' -f '$tmp/sshd_config'" \
    >"$tmp/sshd.out" 2>"$tmp/sshd.err" &
unshare_pid=$!

started=0
for _ in $(seq 1 100); do
    if [ -s "$tmp/sshd.pid" ] &&
        ssh-keyscan -p "$port" 127.0.0.1 >/dev/null 2>&1; then
        started=1
        break
    fi
    if ! kill -0 "$unshare_pid" 2>/dev/null && [ ! -s "$tmp/sshd.pid" ]; then
        break
    fi
    sleep 0.05
done
if [ "$started" -ne 1 ] || [ ! -s "$tmp/sshd.pid" ]; then
    echo "sshd password/PAM test listener did not start" >&2
    cat "$tmp/sshd.err" >&2
    exit 1
fi
sshd_pid=$(cat "$tmp/sshd.pid")

"$daemon" --socket "$tmp/remote.sock" \
    >"$tmp/unixd.out" 2>"$tmp/unixd.err" &
daemon_pid=$!
for _ in $(seq 1 100); do
    [ -S "$tmp/remote.sock" ] && break
    sleep 0.05
done
if [ ! -S "$tmp/remote.sock" ]; then
    echo "libliui-unixd socket missing" >&2
    cat "$tmp/unixd.err" >&2
    exit 1
fi

sshpass -p "libliui-test-password" ssh -p "$port" \
    -o PreferredAuthentications=password -o PubkeyAuthentication=no \
    -o PasswordAuthentication=yes -o StrictHostKeyChecking=no \
    -o UserKnownHostsFile="$tmp/known_hosts" -o LogLevel=ERROR \
    -o ExitOnForwardFailure=yes \
    -N -L "$tmp/local.sock:$tmp/remote.sock" root@127.0.0.1 \
    >"$tmp/ssh.out" 2>"$tmp/ssh.err" &
tunnel_pid=$!

for _ in $(seq 1 100); do
    [ -S "$tmp/local.sock" ] && break
    if ! kill -0 "$tunnel_pid" 2>/dev/null; then
        echo "SSH password forwarding failed" >&2
        cat "$tmp/ssh.err" >&2
        exit 1
    fi
    sleep 0.05
done
if [ ! -S "$tmp/local.sock" ]; then
    echo "SSH password forwarding did not create a local socket" >&2
    cat "$tmp/ssh.err" >&2
    exit 1
fi

"$client_test" "$tmp/local.sock"
echo "SSH password/PAM forwarding to libliui-unixd passed (namespace PAM test)"
