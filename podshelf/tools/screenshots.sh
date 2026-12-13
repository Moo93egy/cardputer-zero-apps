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
# 1. First run: find two shows and subscribe.
run "wait:300;shot:$TMP/0-welcome.ppm;key:enter;type:science;key:enter;wait:400;shot:$TMP/2-search.ppm;key:enter;wait:300;type:s;key:esc;key:down;key:enter;wait:300;type:s;key:esc;key:esc;quit"
# 2. Podcasts tab, play an episode, skip ahead, look at the player, the episode list and its menu.
run "wait:500;key:right;wait:200;shot:$TMP/7-podcasts.ppm;key:enter;wait:300;key:down;key:enter;wait:2500;key:right;key:right;key:right;wait:800;shot:$TMP/4-player.ppm;key:esc;wait:300;type:d;key:up;type:d;key:down;key:down;type:d;key:up;wait:2450;shot:$TMP/3-episodes.ppm;key:tab;wait:200;shot:$TMP/8-menu.ppm;quit"
# 3. Listen tab with Continue, then sign in on the Books tab and open a book.
run "wait:600;shot:$TMP/1-home.ppm;key:left;wait:200;shot:$TMP/9-settings.ppm;key:left;wait:200;key:enter;type:demo.invalid;key:enter;type:demo;key:enter;type:pw;key:enter;wait:2600;shot:$TMP/5-audiobookshelf.ppm;key:enter;wait:2600;shot:$TMP/6-book.ppm;quit"
# 4. The downloads, once they finished.
run "wait:500;key:right;wait:300;key:up;key:enter;wait:400;shot:$TMP/10-downloads.ppm;quit"
mkdir -p "$OUT"
for f in "$TMP"/*.ppm; do convert "$f" "$OUT/$(basename "${f%.ppm}").png"; done
rm -r "$TMP"
ls "$OUT"
