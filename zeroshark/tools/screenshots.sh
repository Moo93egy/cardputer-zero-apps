#!/bin/sh
# Takes the store screenshots in the simulator with the demo traffic. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
HOME="$HOME_DIR" ZEROSHARK_HOME="$HOME_DIR/.config/zeroshark" ZEROSHARK_HEADLESS=1 ZEROSHARK_IFACE=demo \
  ZEROSHARK_SCRIPT=tools/tour.script ZEROSHARK_SHOT_DIR="$OUT" timeout 180 "$BUILD/zeroshark"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
