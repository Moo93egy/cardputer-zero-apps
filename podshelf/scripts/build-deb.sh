#!/bin/sh
# Builds dist/podshelf_<version>_arm64.deb for the Cardputer Zero in a Debian 13 container.
# Cross compiles on an amd64 host (fast). Needs Docker.  Usage: scripts/build-deb.sh [output-dir]
set -eu
cd "$(dirname "$0")/.."
OUT="${1:-dist}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
docker build -t podshelf-cp0-cross -f packaging/Dockerfile packaging
docker run --rm -v "$PWD":/src:ro -v podshelf-cp0-build:/work -v "$OUT":/out \
  -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" podshelf-cp0-cross sh -c '
    set -e
    cmake -S /src -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
      -DCMAKE_TOOLCHAIN_FILE=/src/cmake/aarch64-toolchain.cmake \
      -DUSE_DESKTOP=OFF -DPODSHELF_BUILD_TESTS=OFF
    cmake --build /work/build -j"$(nproc)"
    cd /work/build && cpack -G DEB -B /out
    rm -rf /out/_CPack_Packages
    chown "$HOST_UID:$HOST_GID" /out/podshelf_*.deb
  '
ls -l "$OUT"/podshelf_*.deb
