#!/usr/bin/env bash
# After the smoke test, in the same VM: does the extension host run in its sandbox for an ordinary user, as it must on the
# Zero, and how much memory does it take? Loads the example extensions of the CloudStream project. Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
JARS=$(mktemp -d)
for name in InternetArchiveProvider InvidiousProvider; do
  curl -fsSL --retry 5 --retry-delay 3 -o "$JARS/$name.jar" "https://raw.githubusercontent.com/recloudstream/extensions/builds/$name.jar"
done
$CZ ssh 'kill $(cat /tmp/cz-app.pid) 2>/dev/null; rm -rf /opt/zs-check; mkdir -p /opt/zs-check; tar -xf - -C /opt/zs-check; chmod -R a+rX /opt/zs-check' < <(tar -cf - -C "$JARS" .)
$CZ ssh 'id tester >/dev/null 2>&1 || useradd -m tester; chown -R tester /opt/zs-check; free -m
  su tester -c "timeout 400 /usr/share/APPLaunch/bin/cloudstream-zr --check-extensions /opt/zs-check" & pid=$!
  most=0; while kill -0 $pid 2>/dev/null; do
    for p in $(pgrep java); do kb=$(awk "/^Pss:/ {print \$2}" /proc/$p/smaps_rollup 2>/dev/null || echo 0); [ "${kb:-0}" -gt $most ] && most=$kb; done; sleep 1; done
  echo "Java used up to $((most / 1024)) MB"; wait $pid; code=$?; tail -n 20 /opt/zs-check/extensions.log; exit $code' | tee "$OUT/extensions.txt"
