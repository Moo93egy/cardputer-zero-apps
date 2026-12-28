#!/usr/bin/env bash
# Build vmlinuz + a tiny busybox initramfs for booting the Cardputer Zero
# root filesystem under QEMU's `virt` machine.
#
# Usage: build_initramfs.sh KERNEL_DIR OUT_DIR
#   KERNEL_DIR  output of fetch_kernel.py (debs/ + kernel.json)
#   OUT_DIR     receives vmlinuz, initrd.img
#
# The initramfs loads the virtio drivers (disk, net, GPU -> /dev/fb0, keyboard
# -> /dev/input/event*, sound), mounts the image's root partition, injects the
# files from test-env/vm/inject/ plus the generated SSH key, and switch_roots
# into the image's own systemd. Nothing in the base image is modified: the VM
# writes to a qcow2 overlay.
set -euo pipefail

KDIR=$(realpath "$1")
OUT=$(mkdir -p "$2" && realpath "$2")
HERE=$(cd "$(dirname "$0")" && pwd)
WORK=$(mktemp -d)
trap 'rm -rf "$WORK"' EXIT

for tool in dpkg-deb depmod modprobe cpio gzip zstd xz; do
  command -v "$tool" >/dev/null || { echo "missing tool: $tool (apt install dpkg kmod cpio zstd xz-utils)" >&2; exit 1; }
done

ST="$WORK/stage"
for d in "$KDIR"/debs/*.deb; do dpkg-deb -x "$d" "$ST"; done
KVER=$(ls "$ST/lib/modules" 2>/dev/null || ls "$ST/usr/lib/modules")
MODROOT="$ST"
[ -d "$ST/lib/modules/$KVER" ] || MODROOT="$ST/usr"   # Debian trixie uses /usr/lib/modules
depmod -b "$MODROOT" "$KVER"

# vmlinuz: QEMU loads gzip'd arm64 Images directly; unwrap EFI zboot if present.
cp "$ST/boot/vmlinuz-$KVER" "$OUT/vmlinuz"

MODULES="virtio_pci virtio_blk virtio_net virtio_scsi virtio_console virtio_rng \
  virtio-gpu virtio_input evdev uinput virtio_snd snd_pcm snd_timer \
  ext4 vfat nls_cp437 nls_iso8859_1 nls_ascii \
  veth bridge 8021q sch_tbf nf_tables nft_ct nft_nat nft_masq nft_chain_nat nft_fib_inet"

IR="$WORK/initrd"
mkdir -p "$IR"/{bin,sbin,dev,proc,sys,newroot,inject,lib/modules/$KVER}
# busybox
BB=$(find "$ST" -path '*bin/busybox' -type f | head -n1)
cp "$BB" "$IR/bin/busybox"
for app in sh mount umount switch_root modprobe insmod mkdir cp cat echo sleep ls ln chmod chown sed grep mdev blkid findfs; do
  ln -sf busybox "$IR/bin/$app"
done

# Module closure, decompressed so busybox modprobe can load them.
: > "$WORK/order"
for m in $MODULES; do
  modprobe -d "$MODROOT" -S "$KVER" --show-depends "$m" 2>/dev/null | awk '$1=="insmod"{print $2}' >> "$WORK/order" || true
done
awk '!seen[$0]++' "$WORK/order" > "$WORK/order.uniq"
: > "$IR/modules.load"
while read -r ko; do
  rel=${ko#"$MODROOT/lib/modules/$KVER/"}
  dest="$IR/lib/modules/$KVER/${rel%.zst}"; dest=${dest%.xz}
  mkdir -p "$(dirname "$dest")"
  case "$ko" in
    *.zst) zstd -qdc "$ko" > "$dest" ;;
    *.xz)  xz -dc "$ko" > "$dest" ;;
    *)     cp "$ko" "$dest" ;;
  esac
  echo "/lib/modules/$KVER/${rel%.zst}" | sed 's/\.xz$//' >> "$IR/modules.load"
done < "$WORK/order.uniq"
echo "$KVER" > "$IR/kver"

# Pretend Wi-Fi radios (mac80211_hwsim) and what they need, uncompressed, for tests that load them on their own. The VM
# doesn't load them, so other tests see no Wi-Fi.
mkdir -p "$WORK/wifi"
for m in mac80211_hwsim mac80211 cfg80211 libarc4 rfkill ctr ccm cmac gf128mul ghash-generic gcm; do
  find "$MODROOT/lib/modules/$KVER" -name "$m.ko*" -exec cp {} "$WORK/wifi/" \;
done
for f in "$WORK"/wifi/*; do case "$f" in *.zst) zstd -q --rm -d "$f" ;; *.xz) xz -d "$f" ;; esac; done
tar -C "$WORK" -czf "$OUT/wifi-modules.tar.gz" wifi

# Files injected into the guest root on every boot.
cp -a "$HERE/inject/." "$IR/inject/"
if [ -f "$OUT/id_ed25519.pub" ]; then
  mkdir -p "$IR/inject/root/.ssh"
  cp "$OUT/id_ed25519.pub" "$IR/inject/root/.ssh/authorized_keys"
fi

cp "$HERE/init" "$IR/init"
chmod +x "$IR/init"
# Everything belongs to root: init copies inject/ onto /, and with the build user as owner of / and /etc
# systemd-tmpfiles refuses to make folders like /run/frr.
(cd "$IR" && find . | cpio -o -R 0:0 -H newc --quiet | gzip -9) > "$OUT/initrd.img"
echo "kernel $KVER: $OUT/vmlinuz, $OUT/initrd.img ($(du -h "$OUT/initrd.img" | cut -f1)), $(wc -l < "$IR/modules.load") modules"
