#!/bin/sh
# Makes an arm64 sysroot with the graphics and sound libraries the program links against, from Ubuntu 24.04 (noble) arm64
# packages, which are older than those of the Cardputer Zero's Debian 13, so the program runs there.
# Needs an Ubuntu 24.04 x86_64 host with sudo. Usage: tools/make-sysroot.sh [sysroot-dir]
set -eu
SYSROOT="${1:-$HOME/sysroot-retro-zero-tv}"
if ! dpkg --print-foreign-architectures | grep -q arm64; then
  sudo dpkg --add-architecture arm64
  # Keep the default sources on amd64; take arm64 from ports.ubuntu.com.
  sudo sed -i '/^URIs:/i Architectures: amd64' /etc/apt/sources.list.d/ubuntu.sources
  printf 'Types: deb\nURIs: http://ports.ubuntu.com/ubuntu-ports/\nSuites: noble noble-updates noble-security\nComponents: main universe\nArchitectures: arm64\nSigned-By: /usr/share/keyrings/ubuntu-archive-keyring.gpg\n' \
    | sudo tee /etc/apt/sources.list.d/ports.sources >/dev/null
  sudo apt-get update -qq
fi
command -v aarch64-linux-gnu-g++ >/dev/null || sudo apt-get install -y -qq g++-aarch64-linux-gnu
TMP="$(mktemp -d)"
chmod 755 "$TMP"
(cd "$TMP" && apt-get download libegl-dev:arm64 libegl1:arm64 libgles-dev:arm64 libgles2:arm64 libgl-dev:arm64 \
  libasound2-dev:arm64 libasound2t64:arm64 libpulse-dev:arm64 libpulse0:arm64)
mkdir -p "$SYSROOT"
for d in "$TMP"/*.deb; do dpkg-deb -x "$d" "$SYSROOT"; done
rm -r "$TMP"
echo "sysroot ready: $SYSROOT"
