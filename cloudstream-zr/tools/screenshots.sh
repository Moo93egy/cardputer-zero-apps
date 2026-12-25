#!/bin/sh
# Takes the store screenshots in the simulator with the demo server. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
for tour in tour tour-hdmi; do
  HOME_DIR="$(mktemp -d)"
  OUTPUT=lcd
  [ "$tour" = tour-hdmi ] && OUTPUT=hdmi
  CSZR_HOME="$HOME_DIR" CSZR_HEADLESS=1 CSZR_DEMO=1 CSZR_OUTPUT="$OUTPUT" CSZR_SCRIPT="tools/$tour.script" \
    CSZR_SHOT_DIR="$OUT" timeout 180 "$BUILD/cloudstream-zr"
  rm -rf "$HOME_DIR"
done
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
