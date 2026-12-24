#!/bin/sh
# Random keys under the sanitizers (build with -DZLC_SANITIZE=ON), four at a time.
# Usage: tools/stress.sh <build-dir> <media-folder from demo-media.sh> [seeds] [keys]
set -u
BUILD="$1"; MEDIA="$2"; SEEDS="${3:-4}"; KEYS="${4:-1300}"
T=$(mktemp -d)
one() {
  printf 'wait 1500\nmonkey %s %s\nquit\n' "$KEYS" "$1" > "$T/$1.script"
  ZLC_NO_QUIT=1 ZLC_HEADLESS=1 ZLC_AO=null ZLC_HOME="$T/$1" ZLC_MEDIA="$MEDIA/sd" ZLC_DRIVES="$MEDIA/port" ZLC_SCRIPT="$T/$1.script" \
    ASAN_OPTIONS=detect_leaks=0 timeout 600 "$BUILD/zlc" > "$T/$1.log" 2>&1
  echo "seed $1: exit $?, played $(grep -c ' playing ' "$T/$1.log"), $(grep -cE 'ERROR: Address|runtime error' "$T/$1.log") findings ($T/$1.log)"
}
for s in $(seq 1 "$SEEDS"); do
  one "$s" &
  [ $((s % 4)) = 0 ] && wait
done
wait
