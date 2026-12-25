#!/bin/sh
# Cross-builds the arm64 .deb for the Cardputer Zero. Usage: scripts/build-deb.sh [sysroot-dir]
# Writes dist/zlc_<version>_arm64.deb
set -eu
cd "$(dirname "$0")/.."
SYSROOT="${1:-$HOME/sysroot-arm64}"
[ -d "$SYSROOT/usr/lib/aarch64-linux-gnu" ] || tools/make-sysroot.sh "$SYSROOT"
cmake -S . -B build-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-cross.cmake -DZLC_SYSROOT="$SYSROOT" \
  -DUSE_DESKTOP=OFF -DZLC_BUILD_TESTS=OFF -DZLC_REQUIRE_MPV=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm64
# Without libmpv it would play nothing. Never package such a binary.
if ! readelf -d build-arm64/zlc-player | grep -q 'NEEDED.*libmpv\.so'; then
  echo "error: build-arm64/zlc-player is not linked against libmpv" >&2
  exit 1
fi
mkdir -p dist
(cd build-arm64 && cpack -G DEB -B "$PWD/../dist" >/dev/null)
rm -rf dist/_CPack_Packages
ls -l dist/*.deb
