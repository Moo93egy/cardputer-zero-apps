#!/usr/bin/env bash
# After the smoke test, in the same VM: plays a clip from the card, then a USB drive with an exFAT and an NTFS partition is
# plugged in, a clip on it is played, and the drive is pulled out. Twice.
# Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
DISK=$(mktemp --suffix=.img); truncate -s 128M "$DISK"
trap '$CZ ssh "cat /tmp/zlc.log; dmesg | tail -n 15" > "$OUT/play.log" || true; tail -n 60 "$OUT/play.log"; rm -f "${DISK:?}"' EXIT

# The app writes to the card, so that the drive can be pulled out under it.
start() { $CZ ssh "kill \$(cat /tmp/cz-app.pid) 2>/dev/null; sleep 3; ZLC_HOME=/tmp/zlc-home ZLC_AO=null nohup /usr/share/APPLaunch/bin/zlc $1 >/tmp/zlc.log 2>&1 & echo \$! >/tmp/cz-app.pid"; }
round=1
wait_for() { # seconds, text that has to be in the log once per round
  for _ in $(seq "$1"); do $CZ ssh "[ \$(grep -c '$2' /tmp/zlc.log) -ge $round ]" && return 0; sleep 1; done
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

# A disk with an exFAT and an NTFS partition. The VM has no network, so it is formatted here and filled in there.
for tool in mkfs.exfat mkfs.ntfs sfdisk; do
  command -v $tool >/dev/null || { sudo apt-get install -y -qq exfatprogs ntfs-3g fdisk >/dev/null; break; }
done
PART=$(mktemp)
printf 'start=2048,size=122880,type=07\nstart=124928,size=122880,type=07\n' | sfdisk -q "$DISK"
truncate -s 60M "$PART"; mkfs.exfat -L STICK "$PART" >/dev/null; dd if="$PART" of="$DISK" bs=1M seek=1 conv=notrunc status=none
rm -f "${PART:?}"; truncate -s 60M "$PART"; mkfs.ntfs -q -F -Q -L WINDISK "$PART" >/dev/null; dd if="$PART" of="$DISK" bs=1M seek=61 conv=notrunc status=none
rm -f "${PART:?}"
$CZ ssh 'kill $(cat /tmp/cz-app.pid)'
usb plug; sleep 6
$CZ ssh 'set -e; lsblk -f /dev/sda; mkdir -p /mnt/p1 /mnt/p2; mount -t exfat /dev/sda1 /mnt/p1; mount -t ntfs3 /dev/sda2 /mnt/p2
  for p in 1 2; do cp /root/sample.mkv "/mnt/p$p/Clip $p.mkv"; umount /mnt/p$p; done; sync' 2>&1
usb pull

# Twice, since the second drive in the port is a new one. The VM has no udisks2, so this is the way through sudo.
start ""
for round in 1 2; do
  sleep 6; usb plug
  wait_for 40 "drive /dev/sda1 .* exfat /"
  wait_for 40 "drive /dev/sda2 .* ntfs3* /"
  [ $round = 1 ] || $CZ key esc  # from the list back to the left side
  $CZ key 2; sleep 12; $CZ screenshot "$OUT/play-2-$round-found.png"
  $CZ ssh 'grep sda /proc/mounts' | tee "$OUT/mounts-$round.txt"
  $CZ key enter enter
  wait_for 40 "player: playing"; sleep 4; $CZ screenshot "$OUT/play-3-$round-stick.png"
  usb pull
  wait_for 40 "drive /dev/sda1 .* is gone"
  sleep 25; $CZ screenshot "$OUT/play-4-$round-pulled.png"; alive
  $CZ ssh 'cat /tmp/zlc.log' > "$OUT/log-$round.txt"
  if $CZ ssh 'grep -q "^/dev/sda" /proc/mounts'; then echo "still mounted after the drive is gone"; $CZ ssh 'grep sda /proc/mounts'; fi
done
