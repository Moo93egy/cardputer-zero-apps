#!/bin/bash
# Starts real servers on free local ports (OpenSSH, dropbear or a second sshd with outdated encryption, telnetd) and a
# simulated serial device, then runs the tests against them. Needs openssh-server, telnetd-ssl, socat, python3; run as root.
# Usage: tests/run.sh [build-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
T="$(mktemp -d)"
trap 'kill $(jobs -p) 2>/dev/null; sleep 0.2; rm -rf "$T"' EXIT
export HOME="$T/home" ZUTTY_SSH_DIR="$T/home/.ssh" T_DIR="$T" T_KEY=test_key T_USER="$(id -un)" T_SSH_PORT=42022 T_OLD_PORT=42023 T_TELNET_PORT=42024 T_RAW_PORT=42025 T_FREE_PORT=42026
mkdir -p "$HOME/.ssh" /run/sshd
chmod 755 "$T"
ssh-keygen -q -t ed25519 -N "" -f "$HOME/.ssh/test_key"
ssh-keygen -q -t ed25519 -N "" -f "$T/host_ed"
ssh-keygen -q -t ed25519 -N "" -f "$T/other"
ssh-keygen -q -t rsa -b 2048 -N "" -f "$T/host_rsa"
export T_WRONG_KEY="$(cut -d' ' -f1,2 "$T/other.pub")"
printf '#!/bin/bash\nexport PS1="ready\\$ "\nif [ -n "${SSH_ORIGINAL_COMMAND:-}" ]; then exec bash -c "$SSH_ORIGINAL_COMMAND"; fi\nexec bash --norc --noprofile -i\n' > "$T/shell"
cat > "$T/raw" <<'EOF'
#!/usr/bin/env python3
import sys
out = sys.stdout.buffer
out.write(b"RAW HELLO\r\n"), out.flush()
for l in iter(sys.stdin.buffer.readline, b""):
    out.write(b"got [" + l.replace(b"\r", b"\\r").replace(b"\n", b"\\n") + b"]\r\n"), out.flush()
EOF
chmod +x "$T/shell" "$T/raw"
config() { printf 'ListenAddress 127.0.0.1\nPort %s\nHostKey %s\nAuthorizedKeysFile %s\nPidFile none\nStrictModes no\nPermitRootLogin yes\nPasswordAuthentication no\nUsePAM no\nPrintMotd no\nPrintLastLog no\nForceCommand %s\n' "$1" "$2" "$HOME/.ssh/test_key.pub" "$T/shell"; }
config $T_SSH_PORT "$T/host_ed" > "$T/new.conf"
{ config $T_OLD_PORT "$T/host_rsa"; printf 'KexAlgorithms diffie-hellman-group1-sha1\nCiphers 3des-cbc,aes128-cbc\nMACs hmac-sha1\nHostKeyAlgorithms ssh-rsa\n'; } > "$T/old.conf"
/usr/sbin/sshd -D -e -f "$T/new.conf" 2>"$T/sshd.log" &
/usr/sbin/sshd -D -e -f "$T/old.conf" 2>"$T/old.log" &
socat TCP-LISTEN:$T_TELNET_PORT,bind=127.0.0.1,reuseaddr,fork EXEC:"/usr/sbin/in.telnetd -h -L $T/shell",nofork 2>"$T/telnet.log" &
socat TCP-LISTEN:$T_RAW_PORT,bind=127.0.0.1,reuseaddr,fork EXEC:"$T/raw" 2>/dev/null &
python3 tests/serial_device.py "$T/ttyUSB0" 19200 2>"$T/serial.log" &
for i in $(seq 50); do [ -e "$T/ttyUSB0" ] && (exec 3<>/dev/tcp/127.0.0.1/$T_OLD_PORT) 2>/dev/null && break; sleep 0.1; done
R=0
P=()
for t in unit ssh tcp serial; do T_ONLY=$t "$BUILD/zutty_tests" >"$T/$t.out" 2>&1 & P+=($!); done
for p in "${P[@]}"; do wait "$p" || R=1; done
cat "$T"/*.out
[ $R = 0 ] || tail -n 5 "$T"/*.log
exit $R
