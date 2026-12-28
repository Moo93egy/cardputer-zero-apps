#!/bin/sh
# Takes the store screenshots in the simulator, against a second FieldRack on a virtual cable.
# Needs root (network namespace). Usage: tools/screenshots.sh [build-dir] [out-dir]
set -eu
cd "$(dirname "$0")/.."
BUILD="${1:-build/sim}"
OUT="${2:-screenshots}"
RUN="$BUILD/fieldrack_run"
NS=fieldrack-shots
PEER=fieldrack-peer
T="$(mktemp -d)"
PIDS=""
clean() {
  for p in $PIDS; do kill "$p" 2>/dev/null || true; done
  ip netns del $NS 2>/dev/null || true
  ip netns del $PEER 2>/dev/null || true
  rm -rf "$T"
}
trap clean EXIT INT TERM
mkdir -p "$OUT" "$T/home/FieldRack/configs"
ip netns add $NS
ip netns add $PEER
ip link add frshots netns $PEER type veth peer name frpeer netns $NS
ip -n $PEER link set lo up
ip -n $NS link set lo up
ip -n $NS link set frpeer name eth0
ip -n $NS link set eth0 up
ip -n $PEER link set frshots up

python3 tools/shot_configs.py "$RUN" "$T"
IN="ip netns exec $PEER"
sleep 80 | $IN "$RUN" "$T/peer-device.json" >"$T/device.log" 2>&1 & PIDS="$PIDS $!"
(sleep 1; echo "writes on"; sleep 80) | $IN "$RUN" "$T/peer-client.json" >"$T/client.log" 2>&1 & PIDS="$PIDS $!"
sleep 80 | FIELDRACK_HOME="$T/ua" $IN "$RUN" "$T/peer-opcua.json" >"$T/opcua.log" 2>&1 & PIDS="$PIDS $!"

sleep 80 | $IN "$RUN" "$T/peer-opcda.json" >"$T/opcda.log" 2>&1 & PIDS="$PIDS $!"
ip -n $PEER addr add 192.168.0.41/24 dev frshots
$IN timeout 80 "$BUILD/fieldrack_opc_partner" ae 192.168.0.41 osa test >"$T/opcae.log" 2>&1 & PIDS="$PIDS $!"

rm -f "$OUT"/*.png
ip netns exec $NS env HOME="$T/home" FIELDRACK_HEADLESS=1 \
  FIELDRACK_SCRIPT=tools/tour.script FIELDRACK_SHOT_DIR="$OUT" timeout 90 "$BUILD/fieldrack"
python3 tools/montage.py "$OUT"
rm -f "$OUT"/*.ppm
