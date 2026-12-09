#!/bin/sh
# Takes the Store screenshots (320x170 PNG) with the SDL simulator in demo mode.
# Usage: tools/screenshots.sh [build-dir]   (default build-sim). Needs ImageMagick (convert).
set -eu
cd "$(dirname "$0")/.."
BIN="${1:-build-sim}/podshelf"
OUT="$PWD/screenshots"
TMP="$(mktemp -d)"
export PODSHELF_HEADLESS=1 PODSHELF_DEMO=1 PODSHELF_HOME="$TMP/home"
run() { PODSHELF_SCRIPT="$1" timeout 60 "$BIN"; }
# 1. Find two shows and subscribe.
run "wait:300;key:down;key:down;key:enter;type:science;key:enter;wait:400;shot:$TMP/2-search.ppm;key:enter;wait:300;type:s;key:esc;key:down;key:enter;wait:300;type:s;key:esc;key:esc;quit"
# 2. Play an episode, skip ahead, look at the player and the episode list.
run "wait:300;key:down;key:enter;wait:200;key:enter;wait:400;key:down;key:enter;wait:2500;key:right;key:right;key:right;wait:800;shot:$TMP/4-player.ppm;key:esc;wait:300;key:up;shot:$TMP/3-episodes.ppm;quit"
# 3. Home with Continue, then Audiobookshelf.
run "wait:400;shot:$TMP/1-home.ppm;key:down;key:down;key:down;key:enter;type:demo.invalid;key:enter;type:demo;key:enter;type:pw;key:enter;wait:2600;shot:$TMP/5-audiobookshelf.ppm;key:enter;wait:2600;shot:$TMP/6-book.ppm;quit"
mkdir -p "$OUT"
for f in "$TMP"/*.ppm; do convert "$f" "$OUT/$(basename "${f%.ppm}").png"; done
rm -r "$TMP"
ls "$OUT"
