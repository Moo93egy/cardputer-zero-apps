#!/bin/sh
# Cross-builds the arm64 .deb for the Cardputer Zero with the cp0 toolchain. The first run
# downloads the CardputerZero BSP sysroot (sdk_bsp.tar.gz, has OpenSSL 3) into .cache/.
# Needs gcc-aarch64-linux-gnu (apt install g++-aarch64-linux-gnu), cmake and ninja.
# Writes dist/KeeZero_<version>_rev1_arm64.deb
set -eu
cd "$(dirname "$0")/.."
cmake --preset cp0-cross
cmake --build --preset cp0-cross -j"$(nproc)"
BIN=build/cp0-cross/keezero
# The binary must be aarch64 and need only libraries the device has.
readelf -h "$BIN" | grep -q 'AArch64' || { echo "error: not an aarch64 binary" >&2; exit 1; }
for lib in libssl.so libcrypto.so libfreetype.so libpng16.so libz.so; do
  readelf -d "$BIN" | grep -q "NEEDED.*$lib" || { echo "error: not linked against $lib" >&2; exit 1; }
done
mkdir -p dist
(cd build/cp0-cross && cpack -G DEB -B "$PWD/../../dist" >/dev/null)
rm -rf dist/_CPack_Packages
ls -l dist/*.deb
