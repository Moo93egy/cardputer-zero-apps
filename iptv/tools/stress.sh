#!/bin/sh
# Random-key stress test, signed in to the demo server, under the sanitizer build.
# Usage: tools/stress.sh <build-dir> <runs> <keys-per-run>
set -u
BUILD="${1:-build-asan}"; RUNS="${2:-5}"; KEYS="${3:-3000}"
fail=0
for seed in $(seq 1 "$RUNS"); do
  d=$(mktemp -d)
  printf '{"device_id":"stress","server_url":"http://demo.local:8096","server_name":"Demo server","token":"demo-token","user_id":"u1","user_name":"demo"}' > "$d/config.json"
  printf 'wait 500\nmonkey %s %s\nquit\n' "$KEYS" "$seed" > "$d/monkey.script"
  SMARTZEROS_HOME="$d" SMARTZEROS_HEADLESS=1 SMARTZEROS_DEMO=1 SMARTZEROS_NO_QUIT=1 SMARTZEROS_SCRIPT="$d/monkey.script" \
    ASAN_OPTIONS=detect_leaks=0 timeout 600 "$BUILD/smartzeros" > "$d/run.log" 2>&1
  rc=$?
  hits=$(grep -c -E 'ERROR: AddressSanitizer|runtime error|FATAL' "$d/run.log")
  plays=$(grep -c 'fake player' "$d/run.log")
  echo "seed $seed: exit $rc, sanitizer findings $hits, playbacks started $plays"
  if [ "$rc" != 0 ] || [ "$hits" != 0 ]; then fail=1; cp "$d/run.log" "stress-$seed.log"; fi
done
exit $fail
