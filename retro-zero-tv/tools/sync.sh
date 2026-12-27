#!/bin/sh
# For development: takes the changes made in a checkout of the original (see scripts/build-deb.sh, build/upstream) back
# into this folder: changes to the original's files as a patch, our own files as they are. Usage: tools/sync.sh [checkout]
set -eu
cd "$(dirname "$0")/.."
FROM=$(realpath "${1:-build/upstream}")
rm -rf src && mkdir -p src
(cd "$FROM" && git diff --no-ext-diff --no-color --abbrev=10 -- Makefile src) > patches/0001-hdmi-controllers-home.patch
(cd "$FROM" && git ls-files --others --exclude-standard src) | while read -r f; do
  mkdir -p "$(dirname "$f")"
  cp "$FROM/$f" "$f"
done
