#!/bin/sh
# Takes the store screenshots in the simulator with the demo portal. Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
mkdir -p "$OUT"
HOME_DIR="$(mktemp -d)"
PORTALPASS_HOME="$HOME_DIR" PORTALPASS_HEADLESS=1 PORTALPASS_DEMO=1 PORTALPASS_SCRIPT=tools/tour.script \
  PORTALPASS_SHOT_DIR="$OUT" timeout 180 "$BUILD/portalpass"
rm -rf "$HOME_DIR"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
