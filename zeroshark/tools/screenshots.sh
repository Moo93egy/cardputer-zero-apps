#!/bin/sh
# Takes the store screenshots in the simulator with the demo traffic. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
# Light theme into <out>, dark theme into <out>/dark.
shoot() {
  mkdir -p "$2"
  # The demo traffic first, then a sample plant capture (Modbus/TCP, OPC UA, PROFINET) opened from the SD card.
  for tour in tour tour-industrial; do
    HOME_DIR="$(mktemp -d)"
    mkdir -p "$HOME_DIR/Captures"
    cp tools/samples/plant-floor.pcap "$HOME_DIR/Captures/"
    HOME="$HOME_DIR" USER=pi ZEROSHARK_HOME="$HOME_DIR/.config/zeroshark" ZEROSHARK_HEADLESS=1 ZEROSHARK_IFACE=demo \
      ZEROSHARK_THEME="$1" ZEROSHARK_SCRIPT="tools/$tour.script" ZEROSHARK_SHOT_DIR="$2" timeout 180 "$BUILD/zeroshark"
    rm -rf "$HOME_DIR"
  done
  python3 tools/montage.py "$2"
  rm -f "$2"/*.ppm
}
shoot light "$OUT"
shoot dark "$OUT/dark"
