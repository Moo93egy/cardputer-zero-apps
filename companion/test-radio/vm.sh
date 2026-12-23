#!/usr/bin/env bash
# Runs run.sh in a throw-away Ubuntu VM, whose kernel has the simulated radios. Needs root and:
# mmdebstrap qemu-system-x86 e2fsprogs python3-pip go. Fast with KVM, a few minutes without.
# Usage: sudo test-radio/vm.sh <log folder>
set -euo pipefail
LOGS=$(realpath -m "${1:?log folder}"); mkdir -p "$LOGS"
cd "$(dirname "$0")/.."
WORK=${WORK:-$(mktemp -d)}
ROOT=$WORK/root
if [ ! -d "$ROOT" ]; then
  mmdebstrap --variant=apt --components=main,universe \
    --include=systemd-sysv,dbus,udev,kmod,initramfs-tools,linux-image-generic,bluez,network-manager,wpasupplicant,hostapd,dnsmasq-base,iw,wireless-regdb,iproute2,sudo,polkitd,python3,ca-certificates \
    noble "$ROOT"
  python3 -m pip install -q --target "$ROOT/opt/bumble" bumble==0.0.236
  echo vm > "$ROOT/etc/hostname"
  printf '127.0.0.1 localhost\n127.0.1.1 vm\n' > "$ROOT/etc/hosts" # or every sudo waits for DNS
  chroot "$ROOT" useradd -m -u 1000 -s /bin/bash zero
fi
rm -rf "$ROOT/test"; mkdir -p "$ROOT/test/dist"
cp -r test-radio "$ROOT/test/"
cp dist/zerolink_*_amd64.deb dist/radio.test "$ROOT/test/dist/"
cat > "$ROOT/etc/systemd/system/radio-test.service" <<'EOF'
[Unit]
After=multi-user.target
[Service]
Type=oneshot
Environment=PYTHONPATH=/opt/bumble HOME=/root
ExecStart=/bin/sh -c '/test/test-radio/run.sh /test/logs; echo "RESULT $?"; systemctl poweroff --no-block'
StandardOutput=append:/dev/ttyS0
StandardError=append:/dev/ttyS0
[Install]
WantedBy=default.target
EOF
ln -sf /etc/systemd/system/radio-test.service "$ROOT/etc/systemd/system/default.target.wants/" 2>/dev/null ||
  { mkdir -p "$ROOT/etc/systemd/system/multi-user.target.wants"; ln -sf /etc/systemd/system/radio-test.service "$ROOT/etc/systemd/system/multi-user.target.wants/"; }
rm -f "$WORK/disk.img"; mke2fs -q -t ext4 -d "$ROOT" "$WORK/disk.img" 6G
ACCEL=tcg,thread=multi; [ -w /dev/kvm ] && ACCEL=kvm
timeout "${LIMIT:-900}" qemu-system-x86_64 -accel "$ACCEL" -cpu max -smp 2 -m 2048 -nographic -no-reboot \
  -kernel "$(ls "$ROOT"/boot/vmlinuz-*-generic | tail -1)" -initrd "$(ls "$ROOT"/boot/initrd.img-*-generic | tail -1)" \
  -append "root=/dev/vda rw console=ttyS0 quiet systemd.show_status=false systemd.mask=serial-getty@ttyS0.service" \
  -drive "file=$WORK/disk.img,format=raw,if=virtio,cache=unsafe" -nic none < /dev/null | tee "$LOGS/console.txt"
grep -q "RESULT 0" "$LOGS/console.txt"
