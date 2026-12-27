#!/bin/sh
# Cross-builds the arm64 .deb for the Cardputer Zero into dist/. The source of the original Retro-Zero is not in this
# repository: it is fetched here at the commit named in UPSTREAM, then our patch and our own files are added.
# Usage: scripts/build-deb.sh [sysroot-dir]
set -eu
cd "$(dirname "$0")/.."
HERE=$PWD
SYSROOT="${1:-$HOME/sysroot-retro-zero-tv}"
[ -e "$SYSROOT/usr/lib/aarch64-linux-gnu/libpulse.so" ] || tools/make-sysroot.sh "$SYSROOT"
VERSION=$(cat version.txt)
. ./UPSTREAM

SRC=$HERE/build/upstream
rm -rf "$SRC" build/deb
mkdir -p "$SRC"
cd "$SRC"
git init -q
git remote add origin "$URL"
# Without the emulator cores and the parts of LVGL that are not needed: 240 MB less.
git sparse-checkout set --no-cone '/*' '!/emulators/' '!/vendor/lvgl/docs/' '!/vendor/lvgl/demos/' \
  '!/vendor/lvgl/examples/' '!/vendor/lvgl/tests/' '!/vendor/lvgl/env_support/'
git fetch -q --depth 1 --filter=blob:none origin "$COMMIT"
git checkout -q FETCH_HEAD
[ "$(git rev-parse HEAD)" = "$COMMIT" ] || { echo "error: not the commit in UPSTREAM" >&2; exit 1; }
git apply "$HERE"/patches/*.patch
cp -r "$HERE/src" .

LIB=$SYSROOT/usr/lib/aarch64-linux-gnu
make -j"$(nproc)" CXX=aarch64-linux-gnu-g++ CC=aarch64-linux-gnu-gcc BUILD_DIR="$HERE/build/arm64" \
  RETRO_ZERO_TV_VERSION="$VERSION" \
  CXXFLAGS="-std=c++20 -O2 -mcpu=cortex-a53 -isystem $SYSROOT/usr/include" CFLAGS="-O2 -w -mcpu=cortex-a53" \
  LDFLAGS="-L$LIB -Wl,--allow-shlib-undefined" > "$HERE/build/make.log" 2>&1 || { grep -n 'error' "$HERE/build/make.log"; tail -n 20 "$HERE/build/make.log"; exit 1; }
cd "$HERE"
BIN=build/arm64/cp0-libretro-fb0
readelf -h "$BIN" | grep -q 'AArch64' || { echo "error: not an aarch64 binary" >&2; exit 1; }

D=build/deb
A=$D/usr/share/APPLaunch
DOC=$D/usr/share/doc/retro-zero-tv
mkdir -p "$D/DEBIAN" "$A/bin" "$A/applications" "$A/share/images" "$DOC/licenses" dist
aarch64-linux-gnu-strip -o "$A/bin/retro-zero-tv" "$BIN"
cp packaging/retro-zero-tv.desktop "$A/applications/"
cp assets/images/retro-zero-tv.png "$A/share/images/"
cp THIRD_PARTY_NOTICES.md "$DOC/copyright"
cp LICENSE "$DOC/licenses/our-changes-MIT.txt"
cp "$SRC/vendor/lvgl/LICENCE.txt" "$DOC/licenses/LVGL.txt"
cp "$SRC/vendor/lvgl/COPYRIGHTS.md" "$DOC/licenses/LVGL-COPYRIGHTS.md"
sed "s/@VERSION@/$VERSION/; s/@SIZE@/$(du -sk "$D/usr" | cut -f1)/" packaging/control > "$D/DEBIAN/control"
find "$D" -type d -exec chmod 755 {} + ; find "$D" -type f -exec chmod 644 {} +
chmod 755 "$A/bin/retro-zero-tv"
rm -f dist/*.deb
dpkg-deb --root-owner-group -Zxz --build "$D" dist >/dev/null
ls -l dist/*.deb
