#!/usr/bin/env bash
# After the smoke test, in the same VM: does the Modbus server answer, and may an ordinary user use port 502, raw
# Ethernet and the port's addresses, as on the Zero? Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"

# Reads holding register 0 of unit 1: the "Speed setpoint" of the example, 750 (02 ee).
READ='timeout 10 bash -c "exec 3<>/dev/tcp/192.168.0.10/502; printf \"\\0\\1\\0\\0\\0\\6\\1\\3\\0\\0\\0\\1\" >&3; head -c 11 <&3 | od -An -tx1"'
WANT=' 00 01 00 00 00 05 01 03 02 02 ee'

check() {
  local got; got=$($CZ ssh "$READ" | tr -d '\r')
  echo "$1:$got" | tee -a "$OUT/vm-test.txt"
  [ "$got" = "$WANT" ]
}
check "server started with the keys"
$CZ ssh 'kill $(cat /tmp/cz-app.pid); sleep 3; ip -br address; getcap /usr/share/APPLaunch/bin/fieldrack' | tee -a "$OUT/vm-test.txt"

# The same as an ordinary user, driven by a script: first the PROFINET device, then the Modbus server.
$CZ ssh 'id tester >/dev/null 2>&1 || useradd -m -G video,input tester
cat > /tmp/fieldrack.script <<S
wait 1500
type n
key down
key down
key enter
wait 300
key enter
wait 300
key down
key enter
wait 500
key enter
wait 4000
key esc
wait 300
key enter
wait 300
key enter
wait 1500
key esc
wait 300
type n
wait 300
key enter
wait 300
key enter
wait 300
key down
key enter
wait 500
key enter
wait 30000
quit
S
chmod 644 /tmp/fieldrack.script
su tester -c "FIELDRACK_SCRIPT=/tmp/fieldrack.script FIELDRACK_SHOT_DIR=/tmp /usr/share/APPLaunch/bin/fieldrack" >/tmp/fieldrack-user.log 2>&1 &
sleep 20; cat /tmp/fieldrack-user.log' | tee -a "$OUT/vm-test.txt"
check "server started by an ordinary user"
! grep -iE "not permitted|permission|denied" "$OUT/vm-test.txt"
