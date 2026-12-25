#!/bin/sh
# Cross-builds the arm64 .deb for the Cardputer Zero. Usage: scripts/build-deb.sh [sysroot-dir]
# Writes dist/zerostream_<version>_arm64.deb
set -eu
cd "$(dirname "$0")/.."
SYSROOT="${1:-$HOME/sysroot-arm64}"
[ -d "$SYSROOT/usr/lib/aarch64-linux-gnu" ] || tools/make-sysroot.sh "$SYSROOT"
# The program that runs extensions: plain Java, the same on every machine.
(cd runtime && ${GRADLE:-gradle} --quiet ${GRADLE_ARGS:-} :host:installDist)
cmake -S . -B build-arm64 -G Ninja -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-cross.cmake -DZEROSTREAM_SYSROOT="$SYSROOT" \
  -DUSE_DESKTOP=OFF -DZEROSTREAM_BUILD_TESTS=OFF -DZEROSTREAM_REQUIRE_MPV=ON -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm64
# Never package a binary that can only show the demo picture.
if ! readelf -d build-arm64/zerostream-player | grep -q 'NEEDED.*libmpv\.so'; then
  echo "error: build-arm64/zerostream-player is not linked against libmpv" >&2
  exit 1
fi
mkdir -p dist
rm -f dist/*.deb
(cd build-arm64 && cpack -G DEB -B "$PWD/../dist" >/dev/null)
rm -rf dist/_CPack_Packages
ls -l dist/*.deb
