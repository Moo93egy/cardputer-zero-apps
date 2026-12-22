#!/bin/sh
# Takes the screenshots in the simulator. Usage: tools/screenshots.sh [build-dir] [out-dir] [script]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
DATA="$(mktemp -d)"
BEYOND_HOME="$DATA" BEYOND_HEADLESS=1 BEYOND_SCRIPT="${3:-tools/tour.script}" BEYOND_SHOT_DIR="$OUT" timeout 180 "$BUILD/beyond-earth"
rm -rf "$DATA"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
