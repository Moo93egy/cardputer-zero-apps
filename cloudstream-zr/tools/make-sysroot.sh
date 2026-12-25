#!/bin/sh
# Makes an arm64 sysroot with the libraries CloudStream ZR links against, from Ubuntu 24.04 (noble) arm64
# packages. Their glibc (2.39) is older than the Cardputer Zero's Debian 13 (2.41), so the binary runs there.
# Needs an Ubuntu 24.04 x86_64 host with sudo. Usage: tools/make-sysroot.sh [sysroot-dir]
set -eu
SYSROOT="${1:-$HOME/sysroot-arm64}"
if ! dpkg --print-foreign-architectures | grep -q arm64; then
  sudo dpkg --add-architecture arm64
  # Keep the default sources on amd64; take arm64 from ports.ubuntu.com.
  sudo sed -i '/^URIs:/i Architectures: amd64' /etc/apt/sources.list.d/ubuntu.sources
  printf 'Types: deb\nURIs: http://ports.ubuntu.com/ubuntu-ports/\nSuites: noble noble-updates noble-security\nComponents: main universe\nArchitectures: arm64\nSigned-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg\n' \
    | sudo tee /etc/apt/sources.list.d/ports.sources >/dev/null
fi
sudo apt-get update -qq
sudo apt-get install -y -qq g++-aarch64-linux-gnu
TMP="$(mktemp -d)"
(cd "$TMP" && apt-get download libc6:arm64 libc6-dev:arm64 linux-libc-dev:arm64 libmpv-dev:arm64 libegl-dev:arm64 libgles-dev:arm64 libgl-dev:arm64 libmpv2:arm64 \
  libcurl4-openssl-dev:arm64 libcurl4t64:arm64 libfreetype-dev:arm64 libfreetype6:arm64 zlib1g:arm64 zlib1g-dev:arm64 \
  libpng16-16t64:arm64 libbrotli1:arm64 libbz2-1.0:arm64 libstdc++6:arm64 libgcc-s1:arm64)
mkdir -p "$SYSROOT"
for d in "$TMP"/*.deb; do dpkg-deb -x "$d" "$SYSROOT"; done
# mpv.pc lists every optional mpv dependency as Requires.private; they are not needed to link.
sed -i '/^Requires.private/d' "$SYSROOT/usr/lib/aarch64-linux-gnu/pkgconfig/mpv.pc"
echo "sysroot ready: $SYSROOT"
