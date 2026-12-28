#!/usr/bin/env bash
# One-time setup of the Cardputer Zero test VM. Re-run to refresh.
#
#   ./setup.sh                    official M5Stack image (~1.8 GB download)
#   ./setup.sh --image standin    Debian 13 arm64 stand-in (no M5Stack packages)
#   ./setup.sh --kernel ubuntu    use Ubuntu's arm64 kernel if deb.debian.org is blocked
#
# Linux or WSL2 (Ubuntu 24.04+). Installs nothing itself; prints the apt line
# if tools are missing. The stand-in image needs sudo (mmdebstrap).
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
CACHE=${CZ_CACHE:-$HERE/.cache}
IMAGE=official KERNEL=debian
while [ $# -gt 0 ]; do
  case "$1" in
    --image) IMAGE=$2; shift 2 ;;
    --kernel) KERNEL=$2; shift 2 ;;
    *) echo "unknown option $1" >&2; exit 2 ;;
  esac
done

missing=()
for t in qemu-system-aarch64 qemu-img dpkg-deb depmod cpio zstd xz ssh scp ssh-keygen python3; do
  command -v "$t" >/dev/null || missing+=("$t")
done
if [ "$IMAGE" = standin ]; then
  for t in mmdebstrap mkfs.ext4 mkfs.vfat sfdisk; do command -v "$t" >/dev/null || missing+=("$t"); done
fi
if [ ${#missing[@]} -gt 0 ]; then
  echo "missing: ${missing[*]}" >&2
  echo "sudo apt-get install -y qemu-system-arm qemu-utils dpkg kmod cpio zstd xz-utils openssh-client python3 mmdebstrap qemu-user-static e2fsprogs dosfstools fdisk" >&2
  exit 1
fi

mkdir -p "$CACHE/boot"
echo "==> kernel ($KERNEL)"
python3 "$HERE/vm/fetch_kernel.py" "$CACHE/kernel" --distro "$KERNEL"
[ -f "$CACHE/boot/id_ed25519" ] || ssh-keygen -q -t ed25519 -N '' -C cz-testenv -f "$CACHE/boot/id_ed25519"
bash "$HERE/vm/build_initramfs.sh" "$CACHE/kernel" "$CACHE/boot"

echo "==> image ($IMAGE)"
case "$IMAGE" in
  official)
    python3 "$HERE/vm/fetch_image.py" "$CACHE/image.qcow2" --keep-xz "$CACHE/downloads" ;;
  standin)
    # Debian 13 signing keys: hosts like Ubuntu 24.04 ship an older
    # debian-archive-keyring without them, so fetch them from ftp-master.
    KEYS="$CACHE/debian-keys"; mkdir -p "$KEYS"
    for k in archive-key-12 archive-key-13 release-13; do
      [ -s "$KEYS/$k.gpg" ] || curl -fsSL "https://ftp-master.debian.org/keys/$k.asc" | gpg --dearmor > "$KEYS/$k.gpg"
    done
    # The VM has no package lists, so app Depends must be in the image: libpcap0.8t64 and
    # libcap2-bin are for ZeroShark (zeroshark/), the EGL, GLES, GBM and Mesa packages for ZeroKick (soccer/),
    # libmpv2 for Finch (jellyfin/) and IPTV SmartZeros (iptv/), mpv for PodShelf (podshelf/),
    # bubblewrap and Java for CloudStream ZR (cloudstream-zr/), dnsmasq-base, nftables, ping and Python for
    # ZeroRouter and its test (router/).
    sudo mmdebstrap --arch=arm64 --variant=minbase --keyring="$KEYS" \
      --include=systemd-sysv,udev,openssh-server,apt,kmod,iproute2,ca-certificates,evtest,fbset,libfreetype6,libpng16-16t64,libjpeg62-turbo,zlib1g,libstdc++6,libasound2t64,libcurl4t64,libpcap0.8t64,libcap2-bin,libegl1,libgles2,libgbm1,libgl1-mesa-dri,libmpv2,mpv,bluez,network-manager,dnsmasq-base,nftables,iputils-ping,python3,sudo,bubblewrap,openjdk-21-jre-headless \
      trixie "$CACHE/rootfs" "${DEBIAN_MIRROR:-https://deb.debian.org/debian}"
    sudo bash "$HERE/vm/make_standin_image.sh" "$CACHE/rootfs" "$CACHE/image.qcow2" 4096
    sudo rm -rf "$CACHE/rootfs"
    sudo chown "$(id -u):$(id -g)" "$CACHE/image.qcow2" ;;
  *) echo "--image must be official or standin" >&2; exit 2 ;;
esac
echo "ready: python3 $HERE/cz.py boot"
