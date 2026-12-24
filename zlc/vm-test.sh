#!/usr/bin/env bash
# After the smoke test, in the same VM: plays a clip from the card, then a USB drive with an exFAT and an NTFS partition is
# plugged in, a clip on it is played, and the drive is pulled out. Once without udisks2, once with it.
# Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
DISK=$(mktemp --suffix=.img); truncate -s 128M "$DISK"
trap '$CZ ssh "cat /tmp/zlc.log; dmesg | tail -n 15" > "$OUT/play.log" || true; tail -n 60 "$OUT/play.log"; rm -f "${DISK:?}"' EXIT

# The app writes to the card, so that the drive can be pulled out under it.
start() { $CZ ssh "kill \$(cat /tmp/cz-app.pid) 2>/dev/null; sleep 3; ZLC_HOME=/tmp/zlc-home ZLC_AO=null nohup /usr/share/APPLaunch/bin/zlc $1 >/tmp/zlc.log 2>&1 & echo \$! >/tmp/cz-app.pid"; }
wait_for() { # seconds, text in the log
  for _ in $(seq "$1"); do $CZ ssh "grep -q '$2' /tmp/zlc.log" && return 0; sleep 1; done
  echo "not in the log within $1 s: $2"; return 1; }
alive() { $CZ ssh 'kill -0 $(cat /tmp/cz-app.pid)'; }
usb() { # plug or pull
  python3 - "$1" "$DISK" <<'PY'
import sys, time
sys.path.insert(0, "../test-env")
import cz
q = cz.qmp()
if sys.argv[1] == "plug":
    q.cmd("blockdev-add", driver="raw", **{"node-name": "stick", "file": {"driver": "file", "filename": sys.argv[2]}})
    q.cmd("device_add", driver="usb-storage", id="stick0", bus="usb.0", drive="stick")
else:
    q.cmd("device_del", id="stick0")
    time.sleep(3)
    q.cmd("blockdev-del", **{"node-name": "stick"})
q.close()
PY
}

$CZ ssh 'cat > /root/sample.mkv' < tests/media/sample.mkv
start /root/sample.mkv
wait_for 30 "player: playing"; sleep 5; $CZ screenshot "$OUT/play-1-card.png"; alive

# Format the drive in the VM, then unplug it. ntfs-3g goes again: the Zero reads NTFS with the kernel's driver.
$CZ ssh 'kill $(cat /tmp/cz-app.pid); apt-get update -qq; apt-get install -y -qq --no-install-recommends sudo fdisk exfatprogs ntfs-3g >/dev/null'
usb plug; sleep 5
$CZ ssh 'set -e; printf "size=60M,type=07\ntype=07\n" | sfdisk -q /dev/sda; sleep 2; mkfs.exfat -L STICK /dev/sda1 >/dev/null; mkfs.ntfs -q -f -L WINDISK /dev/sda2
  for p in 1 2; do mkdir -p /mnt/p$p; mount /dev/sda$p /mnt/p$p; cp /root/sample.mkv "/mnt/p$p/Clip $p.mkv"; umount /mnt/p$p; done; sync
  apt-get purge -y -qq ntfs-3g >/dev/null'
usb pull

for how in sudo udisks; do
  [ $how = udisks ] && $CZ ssh 'apt-get install -y -qq udisks2 >/dev/null; systemctl start udisks2; command -v udisksctl'
  start ""
  sleep 6; usb plug
  wait_for 40 "drive /dev/sda1 .* exfat /"
  wait_for 40 "drive /dev/sda2 .* ntfs3* /"
  $CZ key 2; sleep 12; $CZ screenshot "$OUT/play-2-$how-found.png"
  $CZ ssh 'grep sda /proc/mounts' | tee "$OUT/mounts-$how.txt"
  $CZ key enter enter
  wait_for 40 "player: playing"; sleep 4; $CZ screenshot "$OUT/play-3-$how-stick.png"
  usb pull
  wait_for 40 "is gone"
  sleep 25; $CZ screenshot "$OUT/play-4-$how-pulled.png"; alive
  $CZ ssh 'cat /tmp/zlc.log' > "$OUT/log-$how.txt"
  if $CZ ssh 'grep -q "^/dev/sda" /proc/mounts'; then echo "still mounted after the drive is gone"; $CZ ssh 'grep sda /proc/mounts'; fi
done
