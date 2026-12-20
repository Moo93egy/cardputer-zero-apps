#!/bin/sh
# Takes the store screenshots in the simulator with the demo traffic. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
HOME="$HOME_DIR" PACKETZERO_HOME="$HOME_DIR/.config/packetzero" PACKETZERO_HEADLESS=1 PACKETZERO_IFACE=demo \
  PACKETZERO_SCRIPT=tools/tour.script PACKETZERO_SHOT_DIR="$OUT" timeout 180 "$BUILD/packetzero"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
