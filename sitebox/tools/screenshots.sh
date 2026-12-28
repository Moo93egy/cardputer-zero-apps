#!/bin/sh
# Takes the store screenshots in the simulator with the demo network. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
HOME="$HOME_DIR" SITEBOX_HOME="$HOME_DIR" SITEBOX_HEADLESS=1 SITEBOX_DEMO=1 SITEBOX_SCRIPT=tools/tour.script \
  SITEBOX_SHOT_DIR="$OUT" timeout 180 "$BUILD/sitebox"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
