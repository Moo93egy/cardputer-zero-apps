#!/bin/sh
# Takes the store screenshots in the simulator with the demo network. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
HOME="$HOME_DIR" ZONEKEEPER_HOME="$HOME_DIR" ZONEKEEPER_HEADLESS=1 ZONEKEEPER_DEMO=1 ZONEKEEPER_SCRIPT=tools/tour.script \
  ZONEKEEPER_SHOT_DIR="$OUT" timeout 180 "$BUILD/zonekeeper"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
