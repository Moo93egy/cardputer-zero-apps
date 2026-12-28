#!/bin/bash
# Tests the network tap on a virtual network (needs root, iproute2, tcpdump, python3):
#   device A (netns zsA) --veth-- [zsa0  ZeroShark tap  zsb0] --veth-- device B (netns zsB)
# Checks: traffic passes, the Zero sends nothing, LLDP / PROFINET groups pass, added delay and loss,
# the ports come back as they were after stop and after a crash, loops are refused.
# Usage: tests/tap-netns.sh <build-dir>
set -u
BUILD="${1:-build/sim}"
TOOL="$BUILD/zeroshark_taptool"
DIR=$(mktemp -d)
FAIL=0
ok() { echo "  ok    $*"; }
bad() { echo "  FAIL  $*"; FAIL=1; }

cleanup() {
  pkill -f "zeroshark_taptool $DIR" 2>/dev/null
  ip netns del zsA 2>/dev/null; ip netns del zsB 2>/dev/null; ip netns del zsL 2>/dev/null
  ip netns del zsC 2>/dev/null; ip netns del zsD 2>/dev/null
  ip link del zstap0 2>/dev/null; ip link del zsa0 2>/dev/null; ip link del zsb0 2>/dev/null
  ip link del zsc0 2>/dev/null
}
trap cleanup EXIT
cleanup

# A frame sender / receiver for link-local groups (raw AF_PACKET in a namespace).
cat > "$DIR/frames.py" <<'EOF'
import socket, sys, time
mode, ifname = sys.argv[1], sys.argv[2]
s = socket.socket(socket.AF_PACKET, socket.SOCK_RAW, socket.htons(3))
s.bind((ifname, 0))
if mode == "send":
    src = bytes.fromhex("02aabbccdd01")
    for dst in sys.argv[3:]:
        d = bytes.fromhex(dst.replace(":", ""))
        for _ in range(3):
            s.send(d + src + b"\x88\xcc" + b"\x00" * 46)
            time.sleep(0.05)
else:
    s.settimeout(0.2)
    seen = set()
    end = time.time() + float(sys.argv[3])
    while time.time() < end:
        try:
            f = s.recv(2048)
        except socket.timeout:
            continue
        if f[6:12] == bytes.fromhex("02aabbccdd01"):
            seen.add(f[0:6].hex(":"))
    print(" ".join(sorted(seen)))
EOF

setup_pair() {
  ip netns add zsA; ip netns add zsB
  ip link add zsa0 type veth peer name a0 netns zsA
  ip link add zsb0 type veth peer name b0 netns zsB
  ip -n zsA addr add 10.9.0.1/24 dev a0; ip -n zsA link set a0 up; ip -n zsA link set lo up
  ip -n zsB addr add 10.9.0.2/24 dev b0; ip -n zsB link set b0 up; ip -n zsB link set lo up
  # As NetworkManager would leave them: up, with an address and IPv6 on.
  ip addr add 10.9.9.1/24 dev zsa0
  ip link set zsa0 up; ip link set zsb0 up
  [ -d /proc/sys/net/ipv6 ] && sysctl -qw net.ipv6.conf.zsa0.disable_ipv6=0 net.ipv6.conf.zsb0.disable_ipv6=0
}

start_tap() {
  "$TOOL" "$DIR" zsa0 zsb0 "${1:-1500}" > "$DIR/tool.log" 2>&1 &
  TAP_PID=$!
  for _ in $(seq 1 50); do grep -q "^phase 3" "$DIR/tool.log" && return 0; grep -q "^phase 4" "$DIR/tool.log" && return 1; sleep 0.1; done
  return 1
}

echo "== bridge, silence, link-local groups"
setup_pair
ip netns exec zsA tcpdump -i a0 -nn -e -U -w "$DIR/a.pcap" 2>/dev/null &
DUMP_A=$!
ip netns exec zsB tcpdump -i b0 -nn -e -U -w "$DIR/b.pcap" 2>/dev/null &
DUMP_B=$!
sleep 1
if start_tap 1500; then ok "tap running"; else bad "tap did not start: $(cat "$DIR/tool.log")"; fi
[ -z "$(ip -4 addr show dev zsa0 | grep inet)" ] && ok "zsa0 lost its IPv4 address" || bad "zsa0 still has an address"
v6() { [ -d /proc/sys/net/ipv6 ] || { echo "  skip  IPv6 check ($*): this kernel has no IPv6"; return 1; }; }
v6 off && { [ "$(cat /proc/sys/net/ipv6/conf/zsa0/disable_ipv6)" = 1 ] && ok "IPv6 off on the ports" || bad "IPv6 still on"; }
[ "$(cat /sys/class/net/zstap0/bridge/stp_state)" = 0 ] && ok "STP off" || bad "STP on"
if ip netns exec zsA ping -c 3 -W 1 10.9.0.2 >/dev/null; then ok "A reaches B through the tap"; else bad "A cannot reach B"; fi

ip netns exec zsB python3 -I "$DIR/frames.py" recv b0 3 > "$DIR/groups.txt" &
RECV=$!
sleep 0.5
ip netns exec zsA python3 -I "$DIR/frames.py" send a0 01:80:c2:00:00:0e 01:80:c2:00:00:00 01:80:c2:00:00:02 \
  01:80:c2:00:00:03 01:0e:cf:00:00:00 01:0e:cf:00:04:00
wait $RECV
echo "  groups that reached B: $(cat "$DIR/groups.txt")"
grep -q 01:80:c2:00:00:0e "$DIR/groups.txt" && ok "LLDP / PTCP delay (01-80-C2-00-00-0E) passes" || bad "LLDP blocked"
grep -q 01:0e:cf:00:00:00 "$DIR/groups.txt" && ok "PROFINET DCP multicast (01-0E-CF-...) passes" || bad "PROFINET DCP blocked"
grep -q 01:80:c2:00:00:00 "$DIR/groups.txt" && ok "STP BPDUs (01-80-C2-00-00-00) pass" || echo "  note  STP BPDUs do not pass"
grep -q 01:80:c2:00:00:02 "$DIR/groups.txt" && echo "  note  LACP passes" || echo "  note  LACP (01-80-C2-00-00-02) does not pass (kernel rule)"

echo "== delay and loss (2000 pings, 2 ms apart, 64 and 1400 bytes)"
for size in 56 1372; do
  out=$(ip netns exec zsA ping -q -c 2000 -i 0.002 -s $size 10.9.0.2 2>&1)
  echo "  tap,    $((size + 28)) B: $(echo "$out" | grep -E 'loss|rtt' | tr '\n' ' ')"
done

kill $DUMP_A $DUMP_B 2>/dev/null; wait $DUMP_A $DUMP_B 2>/dev/null
ZMACS="$(cat /sys/class/net/zsa0/address)|$(cat /sys/class/net/zsb0/address)|$(cat /sys/class/net/zstap0/address)"
FROM_ZERO=$(tcpdump -r "$DIR/a.pcap" -nn -e 2>/dev/null | grep -Ec "^[^ ]+ ($ZMACS) >"; tcpdump -r "$DIR/b.pcap" -nn -e 2>/dev/null | grep -Ec "^[^ ]+ ($ZMACS) >")
FROM_ZERO=$(echo "$FROM_ZERO" | paste -sd+ | bc)
[ "$FROM_ZERO" = 0 ] && ok "the Zero sent no frame of its own on either side" || bad "the Zero sent $FROM_ZERO frames"

kill -TERM $TAP_PID; wait $TAP_PID
grep counters "$DIR/tool.log" | sed 's/^/  /'
[ ! -e /sys/class/net/zstap0 ] && ok "bridge removed after stop" || bad "bridge left behind"
v6 restore && { [ "$(cat /proc/sys/net/ipv6/conf/zsa0/disable_ipv6)" = 0 ] && ok "IPv6 setting restored" || bad "IPv6 not restored"; }
ip link show zsa0 | grep -q "state UP\|,UP" && ok "ports switched on as before" || bad "zsa0 left down"
[ ! -e "$DIR/tap-state.json" ] && ok "state file removed" || bad "state file left"

echo "== baseline: the same veth path without the tap (plain bridge-less forward is not possible, so A<->B direct)"
ip netns add zsC; ip netns add zsD
ip link add c0 netns zsC type veth peer name d0 netns zsD
ip -n zsC addr add 10.8.0.1/24 dev c0; ip -n zsC link set c0 up
ip -n zsD addr add 10.8.0.2/24 dev d0; ip -n zsD link set d0 up
for size in 56 1372; do
  out=$(ip netns exec zsC ping -q -c 2000 -i 0.002 -s $size 10.8.0.2 2>&1)
  echo "  direct, $((size + 28)) B: $(echo "$out" | grep -E 'loss|rtt' | tr '\n' ' ')"
done

echo "== crash while running"
if TAPTOOL_CRASH=1 start_tap 0; then :; fi
wait $TAP_PID 2>/dev/null
sleep 0.3
[ ! -e /sys/class/net/zstap0 ] && ok "bridge taken apart by the crash handler" || bad "bridge left after crash"
[ -e "$DIR/tap-state.json" ] && ok "state file kept for the next start" || bad "state file missing"
"$TOOL" "$DIR" --recover >/dev/null
v6 recover && { [ "$(cat /proc/sys/net/ipv6/conf/zsa0/disable_ipv6)" = 0 ] && ok "next start restored IPv6" || bad "recover did not restore"; }
[ ! -e "$DIR/tap-state.json" ] && ok "state file removed by recover" || bad "state file left after recover"

echo "== port unplugged while running"
start_tap 0 || bad "tap did not start"
ip link del zsb0
sleep 2.5
grep -q "guard: zsb0 was unplugged" "$DIR/tool.log" && ok "unplug noticed, tap stopped" || bad "unplug not noticed: $(tail -2 "$DIR/tool.log")"
wait $TAP_PID 2>/dev/null
[ ! -e /sys/class/net/zstap0 ] && ok "bridge removed" || bad "bridge left after unplug"
cleanup

echo "== both ports on the same network"
ip netns add zsL
ip link add zsa0 type veth peer name la0 netns zsL
ip link add zsb0 type veth peer name lb0 netns zsL
ip -n zsL link add lan type bridge; ip -n zsL link set la0 master lan; ip -n zsL link set lb0 master lan
ip -n zsL link set la0 up; ip -n zsL link set lb0 up; ip -n zsL link set lan up; ip -n zsL addr add 10.7.0.1/24 dev lan
ip link set zsa0 up; ip link set zsb0 up
( for _ in $(seq 1 30); do ip netns exec zsL arping -c 1 -I lan 10.7.0.9 >/dev/null 2>&1 || ip netns exec zsL ping -c 1 -W 0.1 -b 10.7.0.255 >/dev/null 2>&1; sleep 0.1; done ) &
if start_tap 2000; then bad "tap started on a looped network"; else
  grep -q "same network" "$DIR/tool.log" && ok "refused: $(grep -o 'both see [^:]*' "$DIR/tool.log")" || bad "no loop message: $(cat "$DIR/tool.log")"
fi
wait $TAP_PID 2>/dev/null
[ ! -e /sys/class/net/zstap0 ] && ok "nothing left behind" || bad "bridge left after refusal"

echo
[ $FAIL = 0 ] && echo "tap-netns: pass" || echo "tap-netns: FAIL"
exit $FAIL
