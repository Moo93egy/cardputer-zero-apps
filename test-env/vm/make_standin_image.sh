#!/usr/bin/env bash
# Build a stand-in disk image with the same layout as the official
# Cardputer Zero image (p1 = vfat boot, p2 = ext4 root) from an arm64
# Debian/Ubuntu rootfs tarball. Use it where the official image can't be
# downloaded; it has the right CPU arch and libc, but none of M5Stack's own
# packages (APPLaunch, store, drivers).
#
# Usage: make_standin_image.sh ROOTFS_DIR OUT.qcow2 [SIZE_MB]   (run as root)
# Make the rootfs directory with e.g.:
#   mmdebstrap --arch=arm64 --variant=minbase \
#     --include=systemd-sysv,udev,openssh-server,kmod,libfreetype6,libpng16-16t64,libjpeg62-turbo,zlib1g,libstdc++6,evtest \
#     trixie rootfs/ https://deb.debian.org/debian
set -euo pipefail
SRC=$(realpath "$1"); OUT=$2; SIZE=${3:-3072}
W=$(mktemp -d); trap 'rm -rf "$W"' EXIT
cp -a "$SRC" "$W/root"
# mmdebstrap leaves the top folder to whoever ran it; systemd-tmpfiles then refuses to make folders like /run/frr.
chown root:root "$W/root"; chmod 755 "$W/root"
mkdir -p "$W/root/usr/share/APPLaunch/applications" "$W/root/boot/firmware"
echo "cardputer-zero-standin" > "$W/root/etc/hostname"
# mmdebstrap copies the name servers of the machine that builds the image, and those can be out of reach in the VM
# (127.0.0.53 on GitHub's machines). QEMU answers at 10.0.2.3.
rm -f "$W/root/etc/resolv.conf"; echo "nameserver 10.0.2.3" > "$W/root/etc/resolv.conf"
# The device has a normal user with uid 1000, and services such as ZeroLink's run as it.
useradd --prefix "$W/root" -m -u 1000 -s /bin/bash zero
cat > "$W/root/etc/fstab" <<'FSTAB'
/dev/vda2  /               ext4  defaults,noatime  0 1
/dev/vda1  /boot/firmware  vfat  defaults          0 2
FSTAB
BOOT_MB=256; ROOT_MB=$((SIZE - BOOT_MB - 2))
mkfs.vfat -C -n bootfs "$W/boot.img" $((BOOT_MB * 1024)) >/dev/null
mkfs.ext4 -q -L rootfs -d "$W/root" "$W/root.img" "${ROOT_MB}M"
truncate -s "${SIZE}M" "$W/disk.img"
sfdisk -q "$W/disk.img" <<SF
label: dos
start=2048, size=$((BOOT_MB * 2048)), type=c
start=$((2048 + BOOT_MB * 2048)), type=83
SF
dd if="$W/boot.img" of="$W/disk.img" bs=1M seek=1 conv=notrunc,sparse status=none
dd if="$W/root.img" of="$W/disk.img" bs=1M seek=$((1 + BOOT_MB)) conv=notrunc,sparse status=none
qemu-img convert -O qcow2 "$W/disk.img" "$OUT"
echo "stand-in image: $OUT"
