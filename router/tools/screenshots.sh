#!/bin/sh
# Takes the store screenshots in the simulator with the demo network. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
tour() {
  h="$(mktemp -d)"
  env "$2" HOME="$h" ZEROROUTER_HOME="$h" ZEROROUTER_HEADLESS=1 ZEROROUTER_DEMO=1 ZEROROUTER_SCRIPT="tools/$1" ZEROROUTER_SHOT_DIR="$OUT" timeout 180 "$BUILD/zerorouter"
  rm -rf "$h"
}
tour tour-setup.script ZEROROUTER_DEMO_EMPTY=1 & tour tour.script LANG=C & wait
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
