#!/bin/sh
# Cross-builds the graphics test for the Cardputer Zero into the repository's dist/.
# Needs g++-aarch64-linux-gnu, libegl-dev and libgles-dev (headers only: the libraries are loaded at run time).
set -eu
cd "$(dirname "$0")"
OUT=../../dist/soccer-gputest
# The headers are the same on every architecture; keep the host's other headers out of the cross build.
INC=$(mktemp -d)
trap 'rm -rf "$INC"' EXIT
for d in EGL GLES2 KHR; do ln -s "/usr/include/$d" "$INC/$d"; done
aarch64-linux-gnu-g++ -std=c++17 -O2 -Wall -Wextra -mcpu=cortex-a53 -DEGL_NO_X11 -isystem "$INC" \
  -static-libstdc++ -static-libgcc -s gputest.cpp -o "$OUT" -ldl -pthread
ls -l "$OUT"
