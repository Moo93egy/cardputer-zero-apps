#!/bin/sh
# Takes the store screenshots in the simulator with the demo traffic. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
HOME="$HOME_DIR" FIELDRACK_HOME="$HOME_DIR/.config/fieldrack" FIELDRACK_HEADLESS=1 FIELDRACK_IFACE=demo \
  FIELDRACK_SCRIPT=tools/tour.script FIELDRACK_SHOT_DIR="$OUT" timeout 180 "$BUILD/fieldrack"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
