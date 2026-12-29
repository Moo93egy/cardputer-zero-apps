#!/bin/sh
# Cross-builds the arm64 .deb for the Cardputer Zero into dist/.
set -eu
cd "$(dirname "$0")/.."
GEN=""
command -v ninja >/dev/null 2>&1 && GEN="-G Ninja"
cmake -S . -B build-arm64 $GEN -DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-cross.cmake \
  -DZEROELEVEN_BUILD_TESTS=OFF -DCMAKE_BUILD_TYPE=Release
cmake --build build-arm64
readelf -h build-arm64/zeroeleven | grep -q 'AArch64' || { echo "error: not an aarch64 binary" >&2; exit 1; }
mkdir -p dist
(cd build-arm64 && cpack -G DEB -B "$PWD/../dist" >/dev/null)
rm -rf dist/_CPack_Packages
ls -l dist/*.deb
