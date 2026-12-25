#!/bin/sh
# Random-key stress test in demo mode, under the sanitizer build.
# Usage: tools/stress.sh <build-dir> <runs> <keys-per-run>
set -u
BUILD="${1:-build-asan}"; RUNS="${2:-5}"; KEYS="${3:-3000}"
fail=0
for seed in $(seq 1 "$RUNS"); do
  d=$(mktemp -d)
  printf 'wait 500\nidle\nmonkey %s %s\nquit\n' "$KEYS" "$seed" > "$d/monkey.script"
  ZEROSTREAM_HOME="$d" ZEROSTREAM_HEADLESS=1 ZEROSTREAM_DEMO=1 ZEROSTREAM_NO_QUIT=1 ZEROSTREAM_SCRIPT="$d/monkey.script" \
    ASAN_OPTIONS=detect_leaks=0 timeout 600 "$BUILD/zerostream" > "$d/run.log" 2>&1
  rc=$?
  hits=$(grep -c -E 'ERROR: AddressSanitizer|runtime error|FATAL' "$d/run.log")
  plays=$(grep -c 'fake player' "$d/run.log")
  echo "seed $seed: exit $rc, sanitizer findings $hits, playbacks started $plays"
  if [ "$rc" != 0 ] || [ "$hits" != 0 ]; then fail=1; cp "$d/run.log" "stress-$seed.log"; fi
done
exit $fail
