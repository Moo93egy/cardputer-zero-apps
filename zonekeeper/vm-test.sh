#!/usr/bin/env bash
# After the smoke test, in the same VM: the keys turned the server on. Does it answer on the network, without root
# rights, after a restart, and does it end when it is switched off? Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
LOG="$OUT/vm-test.txt"

# Asks for ns.home.arpa (type A) and prints the last 4 bytes, the address. Neither dig nor Python are in the VM.
cat > /tmp/zk-ask.sh <<'S'
IP=$(ip -4 -o addr show scope global | awk '{sub("/.*", "", $4); print $4; exit}')
exec 3<>/dev/udp/$IP/53
printf '\0\7\1\0\0\1\0\0\0\0\0\0\2ns\4home\4arpa\0\0\1\0\1' >&3
got=$(timeout 5 dd bs=512 count=1 <&3 2>/dev/null | od -An -v -tu1 | tr -s ' \n' ' ' | sed 's/ *$//')
want=" $(echo $IP | tr . ' ')"
case "$got" in *"$want") echo "answer: $IP" ;; *) echo "no answer:$got"; exit 1 ;; esac
S
ask() {
  echo "== $1" | tee -a "$LOG"
  $CZ ssh "bash -c '$(sed "s/'/'\\\\''/g" /tmp/zk-ask.sh)'" | tee -a "$LOG"
}
ask "turned on with the keys"
$CZ ssh 'P=$(systemctl show -p MainPID --value zonekeeper); grep -E "^(Uid|VmRSS|CapEff|NoNewPrivs)" /proc/$P/status; ls -l /run/zonekeeper.sock
  [ "$(awk "/^Uid/{print \$2}" /proc/$P/status)" != 0 ]' | tee -a "$LOG"
$CZ ssh 'systemctl stop zonekeeper.service; systemctl start zonekeeper.service; sleep 3'
ask "after a restart of the service, with the saved settings"
$CZ ssh 'kill $(cat /tmp/cz-app.pid) 2>/dev/null; sleep 1; systemctl is-active zonekeeper' | tee -a "$LOG"
ask "without the app"
$CZ ssh 'journalctl -u zonekeeper --no-pager | tail -20' | tee -a "$LOG"
