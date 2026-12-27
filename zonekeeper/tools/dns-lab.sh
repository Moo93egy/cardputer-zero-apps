#!/bin/bash
# Runs the real daemon on a pretend network: a router with dnsmasq, a client with dig, a secondary server with
# BIND, all in their own network namespaces. Needs root, iproute2, dnsutils, bind9, dnsmasq-base, python3.
# Usage: sudo tools/dns-lab.sh <zonekeeperd>
set -u
D="$(realpath "${1:?usage: dns-lab.sh <zonekeeperd>}")"
T="$(mktemp -d /tmp/dns-lab.XXXXXX)"
chmod 755 "$T"
FAILED=0
PIDS=()
cleanup() {
  for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done
  wait 2>/dev/null
  for n in zkz zkr zkc zks zko zkp; do ip netns del $n 2>/dev/null; done
  rm -rf "$T"
}
trap cleanup EXIT
ok() { if eval "$2"; then echo "ok    $1"; else echo "FAIL  $1   ($2)"; FAILED=1; fi; }

for n in zkz zkr zkc zks zko zkp; do ip netns add $n; ip -n $n link set lo up; done
ip -n zkr link add br0 type bridge; ip -n zkr link set br0 up; ip -n zkr addr add 10.77.0.1/24 dev br0
i=0
for n in "zkz 10.77.0.5" "zkc 10.77.0.30" "zks 10.77.0.20"; do
  set -- $n; i=$((i+1))
  ip link add zkv$i netns zkr type veth peer name eth0 netns "$1"
  ip -n zkr link set zkv$i master br0 up
  ip -n "$1" addr add "$2/24" dev eth0; ip -n "$1" link set eth0 up; ip -n "$1" route add default via 10.77.0.1
done
# zko: someone behind the router, not on this network
ip link add zko0 netns zkr type veth peer name eth0 netns zko
ip -n zkr addr add 10.88.0.1/24 dev zko0; ip -n zkr link set zko0 up
ip -n zko addr add 10.88.0.9/24 dev eth0; ip -n zko link set eth0 up; ip -n zko route add default via 10.88.0.1
# zkp: a machine on a direct cable to the second port, where nobody hands out addresses
ip link add eth1 netns zkz type veth peer name eth0 netns zkp
ip -n zkz link set eth1 up; ip -n zkp addr add 192.168.50.2/24 dev eth0
ip netns exec zkr sysctl -qw net.ipv4.ip_forward=1
# Linux trusts a hardware address for up to 45 seconds. Shorter here, so the test of a moved machine is quick.
ip netns exec zkz sysctl -qw net.ipv4.neigh.eth0.base_reachable_time_ms=2000

# The router's name server. big.example.com needs TCP.
TXT=$(printf 'x%.0s' $(seq 200))
cat > "$T/dnsmasq.conf" <<C
no-resolv
no-hosts
port=53
listen-address=10.77.0.1
bind-interfaces
address=/www.example.com/93.184.216.34
host-record=client-pc.lan,10.77.0.30
local-ttl=60
$(for k in 1 2 3 4 5 6 7 8 9; do echo "txt-record=big.example.com,$k$TXT"; done)
C
ip netns exec zkr dnsmasq -k -q --log-facility="$T/router.log" -C "$T/dnsmasq.conf" & PIDS+=($!)

mkdir -p "$T/state"
GW=$(ip netns exec zkr cat /sys/class/net/br0/address)
cat > "$T/state/config.json" <<C
{"enabled": true, "networks": [{"iface": "eth0", "subnet": "10.77.0.0/24", "gateway": "$GW"}],
 "zones": [{"name": "home.arpa", "secondaries": ["10.77.0.20"], "entries": [
   {"name": "nas", "type": "A", "value": "10.77.0.20"}, {"name": "web", "type": "CNAME", "value": "www.example.com"},
   {"name": "@", "type": "MX", "value": "10 nas"}, {"name": "quote", "type": "TXT", "value": "say \"hi\" \\\\ there"}, {"name": "six", "type": "AAAA", "value": "fd00::20"},
   {"name": "_ldap._tcp", "type": "SRV", "value": "0 5 389 nas"}, {"name": "@", "type": "CAA", "value": "0 issue example.net"}]},
  {"name": "0.77.10.in-addr.arpa", "secondaries": ["10.77.0.20"], "entries": []}]}
C
echo "nameserver 10.77.0.1" > "$T/resolv.conf"
start() {
  ip netns exec zkz env STATE_DIRECTORY="$T/state" ZONEKEEPER_IFACES=eth0,eth1 ZONEKEEPER_RESOLV_CONF="$T/resolv.conf" "$D" 2>>"$T/daemon.log" & DAEMON=$!; PIDS+=($DAEMON)
}
start

mkdir -p "$T/bind"; chmod 777 "$T/bind"
cat > "$T/named.conf" <<C
options { directory "$T/bind"; pid-file none; listen-on { 10.77.0.20; }; listen-on-v6 { none; }; recursion no; dnssec-validation no; allow-transfer { none; }; };
controls { };
zone "home.arpa" { type secondary; primaries { 10.77.0.5; }; file "home"; masterfile-format text; allow-notify { 10.77.0.5; }; };
zone "0.77.10.in-addr.arpa" { type secondary; primaries { 10.77.0.5; }; file "rev"; masterfile-format text; };
C
sleep 3
ip netns exec zks named -g -c "$T/named.conf" >"$T/named.log" 2>&1 & PIDS+=($!)

q() { ip netns exec zkc dig +time=2 +tries=1 @10.77.0.5 "$@"; }
ctl() { python3 -I - "$T/state/control.sock" "$1" <<'P'
import json, socket, sys
def call(o):
    s = socket.socket(socket.AF_UNIX); s.settimeout(8); s.connect(sys.argv[1]); s.sendall(json.dumps(o).encode() + b"\n")
    b = b""
    while not b.endswith(b"\n"): b += s.recv(65536)
    return json.loads(b)
exec(sys.argv[2])
P
}
ok "own name over UDP" '[ "$(q nas.home.arpa +short)" = 10.77.0.20 ]'
ok "own name over TCP" '[ "$(q nas.home.arpa +short +tcp)" = 10.77.0.20 ]'
ok "short name" '[ "$(q nas +short | tail -1)" = 10.77.0.20 ]'
ok "authoritative, no such name" 'q nope.home.arpa | grep -q "status: NXDOMAIN" && q nope.home.arpa | grep -q "flags: qr aa rd ra"'
ok "reverse name" '[ "$(q -x 10.77.0.20 +short)" = nas.home.arpa. ]'
ok "name from the router" '[ "$(q www.example.com +short)" = 93.184.216.34 ]'
ok "second time from memory" 'q www.example.com >/dev/null; [ "$(ctl "print(call({\"do\":\"status\"})[\"totals\"][\"cache\"])")" -ge 1 ]'
ok "own alias to a name on the internet" '[ "$(q web.home.arpa +short | tail -1)" = 93.184.216.34 ]'
ok "long answer: upstream over TCP, client retries over TCP" '[ "$(q big.example.com TXT +short | wc -l)" = 9 ]'
ok "unknown EDNS version" 'q nas.home.arpa +edns=5 +noednsneg | grep -q BADVERS'
ok "no EDNS" '[ "$(q nas.home.arpa +noedns +short)" = 10.77.0.20 ]'
ok "zone copy refused to others" 'q home.arpa AXFR | grep -q "Transfer failed"'
ok "nothing for other networks" '! ip netns exec zko dig +time=1 +tries=1 +short @10.77.0.5 nas.home.arpa | grep -qx 10.77.0.20'
ok "refused without recursion" 'q www.example.net +norec | grep -q REFUSED'
for k in 1 2 3 4 5 6 7 8; do grep -q "home.arpa/IN: Transfer status: success" "$T/named.log" && break; sleep 1; done
s() { ip netns exec zks dig +time=2 +tries=1 +short @10.77.0.20 "$@"; }
ok "BIND copied the zone" '[ "$(s nas.home.arpa)" = 10.77.0.20 ] && [ "$(s _ldap._tcp.home.arpa SRV)" = "0 5 389 nas.home.arpa." ]'
ok "BIND copied the reverse zone" '[ "$(s -x 10.77.0.20)" = nas.home.arpa. ]'
ctl 'c=call({"do":"config"})["config"]; c["zones"][0]["entries"].append({"name":"new","type":"A","value":"10.77.0.99"}); r=call({"do":"set","config":c}); print(r["ok"])' >"$T/set"
ok "record added while running" 'grep -q True "$T/set" && [ "$(q new.home.arpa +short)" = 10.77.0.99 ]'
for k in 1 2 3 4 5 6 7 8; do [ "$(s new.home.arpa)" = 10.77.0.99 ] && break; sleep 0.5; done
ok "BIND was told and copied it" '[ "$(s new.home.arpa)" = 10.77.0.99 ]'
ctl 'print(call({"do":"export","zone":"home.arpa"})["text"], end="")' > "$T/zone"
ok "exported zone file is valid" 'named-checkzone home.arpa "$T/zone" >/dev/null && [ "$(q quote.home.arpa TXT +short)" = "$(awk -F"TXT\t" "/^quote/{print \$2}" "$T/zone")" ]'
ctl 'call({"do":"search"})' ; sleep 3.5
ok "search finds machines, router tells their names" 'ctl "print([(m[\"ip\"],m[\"hint\"]) for m in call({\"do\":\"machines\"})[\"machines\"]])" | grep -q "10.77.0.30., .client-pc"'
# The client gets a name, then a new address.
ctl 'm=[m for m in call({"do":"machines"})["machines"] if m["ip"]=="10.77.0.30"][0]; c=call({"do":"config"})["config"]; c["machines"].append({"mac":m["mac"],"name":"pc","zone":"home.arpa","ip":"10.77.0.30"}); print(call({"do":"set","config":c})["ok"])' >"$T/set"
ok "machine named" '[ "$(q pc.home.arpa +short)" = 10.77.0.30 ]'
ip -n zkc addr del 10.77.0.30/24 dev eth0; ip -n zkc addr add 10.77.0.31/24 dev eth0; ip -n zkc route add default via 10.77.0.1
for k in $(seq 20); do [ "$(q pc.home.arpa +short)" = 10.77.0.31 ] && break; sleep 1; done
ok "name followed it to the new address (${k}s)" '[ "$(q pc.home.arpa +short)" = 10.77.0.31 ]'
# A fixed address for the port without a network.
port() { ctl 'print([(n["address"], n.get("idle"), n["error"]) for n in call({"do":"status"})["networks"] if n["iface"]=="eth1"])'; }
fixed() { ctl "c=call({'do':'config'})['config']; c['fixed']=[{'iface':'eth1','address':'$1'}] if '$1' else []; r=call({'do':'set','config':c}); print(r['ok'], r.get('error'))"; }
p() { ip netns exec zkp dig +time=1 +tries=1 +short @192.168.50.1 "$@"; }
has() { ip -n zkz -4 addr show dev eth1 | grep -q "192.168.50.1/24"; }
until_() { for k in $(seq 40); do eval "$1" && return 0; sleep 0.25; done; return 1; }
ok "port without a cable is listed" 'port | grep -q "no cable"'
ok "numbers of another network refused" 'fixed 10.77.0.9 | grep -q "already uses"'
ok "fixed address saved, not set without a cable" 'fixed 192.168.50.1 | grep -q True && sleep 0.5 && ! has'
ip -n zkp link set eth0 up
ok "cable in: address set" 'until_ has'
ok "answers there" 'until_ "[ \"\$(p nas.home.arpa)\" = 10.77.0.20 ]"'
ok "internet names too" '[ "$(p www.example.com)" = 93.184.216.34 ]'
ok "the part that reads questions can't change the network" '[ $(( 0x$(awk "/CapEff/{print \$2}" /proc/$DAEMON/status) & 0x3000 )) = 0 ]'
ip -n zkz addr flush dev eth1
ok "put back when something removes it" 'until_ has'
ip -n zkp link set eth0 down
ok "cable out: address gone" 'until_ "! has"'
ip -n zkp addr add 192.168.50.1/24 dev eth0; ip -n zkp link set eth0 up
ok "address of another machine is not taken" 'until_ "port | grep -q \"Another machine has this address\"" && ! has'
ip -n zkp addr del 192.168.50.1/24 dev eth0
ip -n zkp addr show dev eth0 | grep -q 192.168.50.2 || ip -n zkp addr add 192.168.50.2/24 dev eth0
for k in $(seq 15); do has && break; sleep 1; done
ok "set once it is free (${k}s)" 'has'
ok "fixed address removed" 'fixed "" | grep -q True && until_ "! has"'
fixed 192.168.50.1 >/dev/null; until_ has
ok "own names on the first port all the time" '[ "$(q nas.home.arpa +short)" = 10.77.0.20 ]'
# The router now sends everything here: a loop.
kill "${PIDS[0]}"; sleep 0.3
ip netns exec zkr dnsmasq -k -q --log-facility="$T/router.log" --no-resolv --no-hosts --listen-address=10.77.0.1 --bind-interfaces --server=10.77.0.5 & PIDS+=($!)
sleep 0.5
q loop.example.com >/dev/null
ok "loop through the router noticed" '[ "$(ctl "print(call({\"do\":\"status\"})[\"loop\"])")" = True ]'
ok "own names still work" '[ "$(q nas.home.arpa +short)" = 10.77.0.20 ]'
# Load, with the memory it takes.
ip netns exec zkc python3 -I - <<'P'
import socket, struct, time
s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.settimeout(1)
q = struct.pack(">HHHHHH", 1, 256, 1, 0, 0, 0) + b"\3nas\4home\4arpa\0" + struct.pack(">HH", 1, 1)
t = time.time(); n = 20000
for i in range(n): s.sendto(q, ("10.77.0.5", 53)); s.recv(600)
print("      %d questions a second, one at a time" % (n / (time.time() - t)))
P
echo "      memory: $(awk '/VmRSS|RssAnon/{printf "%s %s kB  ", $1, $2}' /proc/$DAEMON/status 2>/dev/null || true)"
# Somebody else on port 53.
kill $DAEMON; wait $DAEMON 2>/dev/null; ok "clean end, address gone" 'until_ "! has"'
ip netns exec zkz python3 -I -c 'import socket,time; s=socket.socket(socket.AF_INET,socket.SOCK_DGRAM); s.bind(("0.0.0.0",53)); time.sleep(6)' & PIDS+=($!)
sleep 0.3; start; sleep 1.5
ok "port taken is reported" 'ctl "print(call({\"do\":\"status\"})[\"networks\"][0][\"error\"])" | grep -q "Another program"'
for k in 1 2 3 4 5 6 7 8 9; do [ "$(q nas.home.arpa +short)" = 10.77.0.20 ] && break; sleep 1; done
ok "starts by itself once the port is free" '[ "$(q nas.home.arpa +short)" = 10.77.0.20 ]'
ctl 'c=call({"do":"config"})["config"]; c["enabled"]=False; call({"do":"set","config":c})'
ok "switched off: no answer" '! q nas.home.arpa +short | grep -qx 10.77.0.20'
grep -E 'ERROR|runtime error' "$T/daemon.log" && FAILED=1
[ $FAILED = 0 ] && echo "all good" || { tail -20 "$T/daemon.log"; grep -i home.arpa "$T/named.log" | tail; }
exit $FAILED
