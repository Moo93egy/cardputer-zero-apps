#!/bin/sh
# Cross-builds the arm64 .deb for the Cardputer Zero. Usage: scripts/build-deb.sh [sysroot-dir]
# Writes dist/proxzero_<version>_arm64.deb
set -eu
cd "$(dirname "$0")/.."
SYSROOT="${1:-${PROXZERO_SYSROOT:-$HOME/sysroot-arm64}}"
[ -f "$SYSROOT/usr/include/openssl/ssl.h" ] || tools/make-sysroot.sh "$SYSROOT"
GEN=""
command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"
cmake -S . -B build-arm64 $GEN -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-cross.cmake -DPROXZERO_SYSROOT="$SYSROOT" \
  -DUSE_DESKTOP=OFF -DPROXZERO_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm64 -j"$(nproc)"
# The binary must be aarch64 and need only libraries the device has.
readelf -h build-arm64/proxzero | grep -q 'AArch64' || { echo "error: not an aarch64 binary" >&2; exit 1; }
for lib in libcurl.so libcrypto.so libfreetype.so libz.so; do
  readelf -d build-arm64/proxzero | grep -q "NEEDED.*$lib" || { echo "error: not linked against $lib" >&2; exit 1; }
done
mkdir -p dist
(cd build-arm64 && cpack -G DEB -B "$PWD/../dist" >/dev/null)
rm -rf dist/_CPack_Packages
ls -l dist/*.deb
