#!/bin/sh
# Takes the store screenshots in the simulator, against a second FieldRack on a virtual cable.
# Needs root (network namespace). Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
RUN="$BUILD/fieldrack_run"
NS=fieldrack-shots
T="$(mktemp -d)"
PIDS=""
clean() {
  for p in $PIDS; do kill "$p" 2>/dev/null || true; done
  ip netns del $NS 2>/dev/null || true
  rm -rf "$T"
}
trap clean EXIT INT TERM
mkdir -p "$OUT" "$T/home/FieldRack/configs"
ip netns add $NS
ip link add frshots type veth peer name frpeer
ip link set frpeer netns $NS
ip -n $NS link set lo up
ip -n $NS link set frpeer name eth0
ip -n $NS link set eth0 up
ip link set frshots up

python3 tools/shot_configs.py "$RUN" "$T"
sleep 60 | "$RUN" "$T/peer-device.json" >"$T/device.log" 2>&1 & PIDS="$PIDS $!"
(sleep 1; echo "writes on"; sleep 60) | "$RUN" "$T/peer-client.json" >"$T/client.log" 2>&1 & PIDS="$PIDS $!"

rm -f "$OUT"/*.png
ip netns exec $NS env HOME="$T/home" FIELDRACK_HEADLESS=1 \
  FIELDRACK_SCRIPT=tools/tour.script FIELDRACK_SHOT_DIR="$OUT" timeout 90 "$BUILD/fieldrack"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
