#!/bin/sh
# Builds the LabDash .deb for the Cardputer Zero in an arm64 Debian 13 container.
# Needs Docker. On an x86 host, arm64 emulation must be set up once:
#   docker run --privileged --rm tonistiigi/binfmt --install arm64
# Usage: scripts/build-deb.sh [output-dir]     (default: dist)
set -eu
cd "$(dirname "$0")/.."
OUT="${1:-dist}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"

docker build --platform linux/arm64 -t labdash-cp0-build -f packaging/Dockerfile packaging
docker run --rm --platform linux/arm64 \
  -v "$PWD":/src:ro -v labdash-cp0-build:/work -v "$OUT":/out \
  -e HOST_UID="$(id -u)" -e HOST_GID="$(id -g)" \
  labdash-cp0-build sh -c '
    set -e
    cmake -S /src -B /work/build -G Ninja -DCMAKE_BUILD_TYPE=Release -DUSE_DESKTOP=OFF \
      -DFETCHCONTENT_BASE_DIR=/work/deps
    cmake --build /work/build -j"$(nproc)"
    /work/build/labdash_tests
    cd /work/build && cpack -G DEB -B /out
    rm -rf /out/_CPack_Packages
    chown "$HOST_UID:$HOST_GID" /out/labdash_*.deb
  '
ls -l "$OUT"/labdash_*.deb
