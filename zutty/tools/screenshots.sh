#!/bin/bash
# Takes the store screenshots in the simulator, with a real SSH server and the simulated switch from tests/.
# Run as root (sshd). Usage: tools/screenshots.sh [build-dir] [out-dir] [tour script]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
T="$(mktemp -d)"
trap 'kill $(jobs -p) 2>/dev/null; rm -rf "$T"' EXIT
export HOME="$T/home" ZUTTY_SSH_DIR="$T/home/.ssh"
mkdir -p "$OUT" "$HOME/.ssh" "$HOME/.config/zutty-zero" /run/sshd
chmod 755 "$T"
ssh-keygen -q -t ed25519 -N "" -C zutty -f "$HOME/.ssh/id_ed25519"
ssh-keygen -q -t ed25519 -N "" -f "$T/host"
cp tools/demo-colors.sh "$T/demo"
printf '#!/bin/bash\ncd %s\nPS1="\\[\\e[32m\\]admin@panel\\[\\e[0m\\]:~\\$ " exec bash --norc --noprofile -i\n' "$T" > "$T/shell"
chmod +x "$T/shell"
printf 'ListenAddress 127.0.0.1\nPort 42122\nHostKey %s\nAuthorizedKeysFile %s\nPidFile none\nStrictModes no\nPermitRootLogin yes\nUsePAM no\nPrintMotd no\nPrintLastLog no\nForceCommand %s\n' "$T/host" "$HOME/.ssh/id_ed25519.pub" "$T/shell" > "$T/conf"
/usr/sbin/sshd -D -f "$T/conf" 2>/dev/null &
printf '[127.0.0.1]:42122 %s\n' "$(cut -d' ' -f1,2 "$T/host.pub")" > "$HOME/.ssh/known_hosts"
python3 - "$HOME/.config/zutty-zero/sessions.json" "$(id -un)" <<'EOF'
import json, sys
json.dump({"sessions": [
    {"name": "Control panel", "kind": "SSH", "host": "127.0.0.1", "port": 42122, "user": sys.argv[2], "key": "id_ed25519"},
    {"name": "Core switch", "kind": "SSH", "host": "192.0.2.10", "user": "admin", "old_devices": True, "tunnels": ["L 8080 localhost:80"]},
    {"name": "Drive, cabinet 4", "kind": "Serial", "baud": 38400, "parity": "e"},
    {"name": "PLC test port", "kind": "Raw", "host": "192.0.2.40", "port": 2000},
    {"name": "Router", "kind": "Telnet", "host": "192.0.2.1", "port": 23}],
    "usb": {"kind": "Serial", "baud": 19200}}, open(sys.argv[1], "w"))
EOF
python3 tests/serial_device.py "$T/ttyUSB0" 19200 &
sleep 0.6
ZUTTY_PORTS="$T/ttyUSB0=CP210x adapter" ZUTTY_HEADLESS=1 ZUTTY_SCRIPT="${3:-tools/tour.script}" ZUTTY_SHOT_DIR="$OUT" timeout 60 "$BUILD/zutty-zero" >"$T/log" 2>&1 || echo "exit $?"
grep -E " [EW] " "$T/log" || true
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
