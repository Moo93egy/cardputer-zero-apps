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
  FINCH_HOME="$HOME_DIR" FINCH_HEADLESS=1 FINCH_DEMO=1 FINCH_OUTPUT="$OUTPUT" FINCH_SCRIPT="tools/$tour.script" \
    FINCH_SHOT_DIR="$OUT" timeout 180 "$BUILD/finch"
  rm -rf "$HOME_DIR"
done
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
