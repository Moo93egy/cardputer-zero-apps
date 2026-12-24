#!/usr/bin/env bash
# After the smoke test, in the same VM: plays a clip with subtitles from the card.
# USB drives are not tested here: the VM's kernel starts without USB and exFAT/NTFS modules (test-env/vm/build_initramfs.sh).
# Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
trap '$CZ ssh "cat /tmp/zlc.log; dmesg | tail -n 15" > "$OUT/play.log" || true; tail -n 60 "$OUT/play.log"' EXIT

start() { $CZ ssh "kill \$(cat /tmp/cz-app.pid) 2>/dev/null; sleep 3; ZLC_HOME=/tmp/zlc-home ZLC_AO=null nohup /usr/share/APPLaunch/bin/zlc $1 >/tmp/zlc.log 2>&1 & echo \$! >/tmp/cz-app.pid"; }
wait_for() { # seconds, text that has to be in the log
  for _ in $(seq "$1"); do $CZ ssh "grep -q '$2' /tmp/zlc.log" && return 0; sleep 1; done
  echo "not in the log within $1 s: $2"; return 1; }
alive() { $CZ ssh 'kill -0 $(cat /tmp/cz-app.pid)'; }

$CZ ssh 'cat > /root/sample.mkv' < tests/media/sample.mkv
start /root/sample.mkv
wait_for 30 "player: playing"; sleep 5; $CZ screenshot "$OUT/play-1-card.png"; alive
