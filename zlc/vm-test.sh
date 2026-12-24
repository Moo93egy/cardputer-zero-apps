#!/usr/bin/env bash
# After the smoke test, in the same VM: plays a clip from the card, then a pretend USB drive is plugged in, its clip is
# played, and the drive is pulled out. Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
trap '$CZ ssh "cat /tmp/zlc.log" > "$OUT/play.log" || true; tail -n 40 "$OUT/play.log"' EXIT
start() { $CZ ssh "kill \$(cat /tmp/cz-app.pid) 2>/dev/null; sleep 2; ZLC_HOME=/tmp/zlc-home ZLC_AO=null nohup /usr/share/APPLaunch/bin/zlc '$1' >/tmp/zlc.log 2>&1 & echo \$! >/tmp/cz-app.pid"; }
check() { $CZ ssh "kill -0 \$(cat /tmp/cz-app.pid) && grep -q '$1' /tmp/zlc.log"; }
$CZ ssh 'cat > /root/sample.mkv' < tests/media/sample.mkv
start /root/sample.mkv
sleep 9; $CZ screenshot "$OUT/play-1-card.png"
check "player: playing"

if ! $CZ ssh 'modprobe scsi_debug dev_size_mb=64 && sleep 2 && ls /dev/sda && command -v mkfs.ext4'; then
  echo "no pretend USB drive in this kernel, skipping that part"
  exit 0
fi
$CZ ssh 'mkfs.ext4 -q -F -L TESTSTICK /dev/sda'
sleep 6; $CZ screenshot "$OUT/play-2-drive.png"
$CZ ssh 'cat /tmp/zlc.log; grep sda /proc/mounts' | tee "$OUT/drive.log"
grep -q "/dev/sda.*ext4" "$OUT/drive.log"
at=$($CZ ssh "grep ^/dev/sda /proc/mounts | cut -d' ' -f2" | tr -d '\r')
$CZ ssh "cat > '$at/stick.mkv'" < tests/media/sample.mkv
start "$at/stick.mkv"
sleep 5; $CZ screenshot "$OUT/play-3-stick.png"
check "player: playing"
$CZ ssh 'echo 1 > /sys/block/sda/device/delete'
sleep 18; $CZ screenshot "$OUT/play-4-pulled.png"
check "is gone"
