#!/bin/bash
# Takes the store screenshots in the simulator, with real sessions on emulated ESP32-S3 boards.
# Needs Espressif's QEMU (https://github.com/espressif/qemu/releases), libslirp0 and Pillow.
# Usage: QEMU=.../qemu-system-xtensa tools/screenshots.sh [build-dir] [out-dir]
# Keeps its boards' files in build/shots.
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
T="$PWD/build/shots/$(date +%s)"
trap 'kill $(jobs -p) 2>/dev/null' EXIT
mkdir -p "$OUT" "$T"
python3 tools/demo_files.py "$T/files"
# An eFuse image with a MAC address.
python3 -c 'import sys; b = bytearray(1024); b[0x18:0x1E] = bytes([0x10, 0x5E, 0xA1, 0x85, 0x04, 0x70]); open(sys.argv[1], "wb").write(b)' "$T/efuse.bin"

app() {  # name, port: runs the app with tools/tour-<name>.script
  mkdir -p "$T/$1-home"
  cp -r "$T/files" "$T/$1-home/ESP32Flasher"
  mkdir -p "$T/$1-home/ESP32Flasher/backups"
  cp "$T/files/lamp-full-image.bin" "$T/$1-home/ESP32Flasher/backups/esp32-s3_a15e10_backup_2026-12-20_184512.bin"
  cp "$T/files/lamp-full-image.bin" "$T/$1-home/ESP32Flasher/backups/esp32-s3_31c2f0_backup_2026-12-18_091030.bin"
  env HOME="$T/$1-home" ESP32FLASHER_PORTS="$2=ESP32 with built-in USB" ESP32FLASHER_HEADLESS=1 \
    ESP32FLASHER_SCRIPT="tools/tour-$1.script" ESP32FLASHER_SHOT_DIR="$OUT" timeout 100 "$BUILD/esp32flasher" >"$T/$1.log" 2>&1 || true
  grep -E " [EW] " "$T/$1.log" || true
}

board() {  # name, file already on its flash: starts a board, then the app
  local d="$T/$1"
  mkdir "$d"
  python3 -c 'import sys; b = open(sys.argv[1], "rb").read() if sys.argv[1] else b""; open(sys.argv[2], "wb").write(b.ljust(8 << 20, b"\xff"))' "$2" "$d/flash.bin"
  cp "$T/efuse.bin" "$d/efuse.bin"
  "${QEMU:-qemu-system-xtensa}" -display none -monitor none -M esp32s3 -nic none -serial pty \
    -drive "file=$d/flash.bin,if=mtd,format=raw" -global driver=esp32s3.gpio,property=strap_mode,value=0x07 \
    -drive "file=$d/efuse.bin,if=none,format=raw,id=efuse" -global driver=nvram.esp32s3.efuse,property=drive,value=efuse \
    >"$d/qemu.log" 2>&1 &
  local q=$!
  sleep 3
  ln -s "$(grep -o '/dev/pts/[0-9]*' "$d/qemu.log" | head -1)" "$d/ttyACM0"
  app "$1" "$d/ttyACM0"
  kill $q
}

board write "" &
A=$!
board manage "$T/files/lamp-full-image.bin" &
B=$!
# The serial monitor, with a recorded log.
python3 tools/play_log.py "$T/ttyACM0" tools/demo-log.txt &
sleep 1
app monitor "$T/ttyACM0"
wait $A $B
python3 tools/montage.py "$OUT"
