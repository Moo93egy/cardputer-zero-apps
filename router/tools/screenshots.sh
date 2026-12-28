#!/bin/sh
# Takes the store screenshots in the simulator with the demo network. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
HOME="$HOME_DIR" ZEROROUTER_HOME="$HOME_DIR" ZEROROUTER_HEADLESS=1 ZEROROUTER_DEMO=1 ZEROROUTER_SCRIPT=tools/tour.script \
  ZEROROUTER_SHOT_DIR="$OUT" timeout 180 "$BUILD/zerorouter"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
