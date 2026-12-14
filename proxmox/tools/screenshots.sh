#!/bin/sh
# Takes the store screenshots in the simulator with the demo cluster. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
PROXZERO_HOME="$HOME_DIR" PROXZERO_HEADLESS=1 PROXZERO_DEMO=1 PROXZERO_SCRIPT=tools/tour.script \
  PROXZERO_SHOT_DIR="$OUT" timeout 180 "$BUILD/proxzero"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
