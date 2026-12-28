#!/usr/bin/env bash
# After the smoke test, in the same VM: the installed service routes between pretend cables with Debian 13's own
# programs, with a VLAN, as uid 1000 with only its network rights, without the app, over a crash and a restart, and takes
# everything back. Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"

cat > "$OUT/vm-steps.sh" <<'S'
set -u
bad=0
ok() { if (eval "$2") >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi; }
until_() { local n=$1; shift; for _ in $(seq $n); do (eval "$1") >/dev/null 2>&1 && return 0; sleep 1; done; return 1; }
ask() { python3 -c 'import socket,sys
s=socket.socket(socket.AF_UNIX); s.connect("/run/zerorouter.sock"); s.sendall(sys.argv[1].encode()+b"\n"); d=b""
while not d.endswith(b"\n"):
  x=s.recv(65536)
  if not x: break
  d+=x
print(d.decode().strip())' "$1"; }
[ -f /tmp/cz-app.pid ] && kill "$(cat /tmp/cz-app.pid)" 2>/dev/null

ok "NetworkManager is there" "systemctl is-active NetworkManager"
A=02:00:00:00:0a:01 B=02:00:00:00:0b:01 E=02:00:00:00:0e:01
wire() { ip netns add $3; ip link add $1 address $2 type veth peer name eth0 netns $3; ip -n $3 link set lo up; ip -n $3 link set eth0 up; }
wire cable0 $E isp; wire cable1 $A m1; wire cable2 $B m2
ip -n isp addr add 10.77.0.1/24 dev eth0; ip -n isp addr add 203.0.113.1/32 dev lo
ip -n m1 addr add 192.168.110.5/24 dev eth0; ip -n m1 route add default via 192.168.110.1
ip -n m2 link add link eth0 name v20 type vlan id 20; ip -n m2 link set v20 up; ip -n m2 addr add 192.168.120.5/24 dev v20  # no router set
mkdir -p /run/systemd/system/zerorouter.service.d
printf '[Service]\nEnvironment=ZEROROUTER_IFACES=cable0,cable1,cable2\n' > /run/systemd/system/zerorouter.service.d/lab.conf
systemctl daemon-reload; systemctl restart zerorouter.service
for c in cable0 cable1 cable2; do nmcli dev set $c managed yes; done
C=$(python3 -c 'import json
E,A,B="'$E'","'$A'","'$B'"
print(json.dumps({"do":"set","config":{"out":{"port":E,"fixed":True,"address":"10.77.0.2/24","gateway":"10.77.0.1","main":False},"vlans":[B+"/20"],
 "networks":[{"id":1,"name":"Office","address":"192.168.110.1/24","ports":[A]},{"id":2,"name":"Line","address":"192.168.120.1/24","ports":[B+"/20"],"no_gateway":True}],
 "maps":[{"outside":"10.77.0.60","inside":"192.168.120.5"}],"revision":'$(ask '{"do":"config"}' | python3 -c 'import json,sys; print(json.load(sys.stdin)["config"]["revision"])')'}}))')
ask "$C" | cut -c1-200
ask '{"do":"password","password":"correct horse"}' >/dev/null
C=$(ask '{"do":"config"}' | python3 -c 'import json,sys; c=json.load(sys.stdin)["config"]; c["web"]["on"]=True; print(json.dumps({"do":"set","config":c}))'); ask "$C" >/dev/null
ask '{"do":"switch","on":true}' | cut -c1-200
# In the VM nobody is logged in at the screen, so the helper runs as root here. On the Zero it runs in the person's session.
HOME=/tmp/person /usr/share/zerorouter/zerorouter-agent > /tmp/agent.log 2>&1 & AGENT=$!
until_ 60 "ip netns exec m1 ping -c1 -W1 203.0.113.1"
ok "a machine reaches the internet side" "ip netns exec m1 ping -c1 -W2 203.0.113.1"
until_ 20 "ping -c1 -W1 192.168.120.5"
ok "the VLAN reaches its machine" "ping -c1 -W2 192.168.120.5"
ok "1:1 to the machine on the VLAN" "ip netns exec isp ping -c2 -W2 10.77.0.60"
ok "networks are apart" "! ip netns exec m1 ping -c1 -W2 192.168.120.5"
ok "the VM's own internet stayed as it was" "ip route get 1.1.1.1 | grep -vq cable0"
P=$(systemctl show -p MainPID --value zerorouter)
grep -E '^(Uid|VmRSS|CapEff|NoNewPrivs)' /proc/$P/status
ok "not root" "grep -q '^Uid:[[:space:]]*1000' /proc/$P/status"
ok "only network rights" "grep -q '^CapEff:[[:space:]]*0000000000003400' /proc/$P/status"
cat > /tmp/page.sh <<'P'
exec 3<>"/dev/tcp/$1/80"; printf 'GET / HTTP/1.1\r\n\r\n' >&3; timeout 5 cat <&3 | grep -q ZeroRouter
P
ok "the web page answers" "ip netns exec m1 timeout 15 bash /tmp/page.sh 192.168.110.1"
ok "but not on the internet side" "ip netns exec isp ping -c1 -W2 10.77.0.2 && ! ip netns exec isp timeout 5 bash /tmp/page.sh 10.77.0.2"
W=$(pgrep -x zerorouter-web); ok "the web program has no rights" "grep -q '^CapEff:[[:space:]]*0000000000000000' /proc/$W/status"
ok "DHCP and names have started" "until_ 20 'ss -lun | grep -q :67 && ss -lun | grep -q 192.168.110.1:53'"

C=$(ask '{"do":"config"}' | python3 -c 'import json,sys; c=json.load(sys.stdin)["config"]; c["boot"]=True; print(json.dumps({"do":"set","config":c}))'); ask "$C" >/dev/null
U=/tmp/person/.config/systemd/user
until_ 20 "test -L $U/default.target.wants/zerorouter-agent.service"
ok "start with the Zero: the helper's service is there" "test -L $U/default.target.wants/zerorouter-agent.service && systemd-analyze verify $U/zerorouter-agent.service"
until_ 60 "ip netns exec m1 ping -c1 -W1 203.0.113.1"

/usr/share/zerorouter/setup-frr > /tmp/frr.log 2>&1; ok "setup-frr installs FRRouting" "systemctl is-active frr"
sleep 5; C=$(ask '{"do":"config"}' | python3 -c 'import json,sys; c=json.load(sys.stdin)["config"]; c["dyn"]["protocol"]="ospf"; print(json.dumps({"do":"set","config":c}))'); ask "$C" >/dev/null
ok "OSPF works with it" "until_ 40 'vtysh -c \"show running-config\" | grep -q \"router ospf\"' && ask '{\"do\":\"routes\"}' | grep -q '\"note\":\"\"'"
P=$(systemctl show -p MainPID --value zerorouter)

kill -9 $P; sleep 5
ok "over a crash" "until_ 15 'ip netns exec m1 ping -c1 -W1 203.0.113.1' && systemctl is-active zerorouter"
systemctl stop zerorouter.service
ok "stopped: no rules left" "! nft list table inet zerorouter && [ \$(ip rule | grep -c 510) = 0 ]"
rm -rf /run/zerorouter/*; systemctl start zerorouter.service; sleep 3
ok "after a restart of the Zero it is on again, as chosen" "until_ 60 'ip netns exec m1 ping -c1 -W1 203.0.113.1'"
C=$(ask '{"do":"config"}' | python3 -c 'import json,sys; c=json.load(sys.stdin)["config"]; c["boot"]=False; print(json.dumps({"do":"set","config":c}))'); ask "$C" >/dev/null
systemctl stop zerorouter.service; rm -rf /run/zerorouter/*; systemctl start zerorouter.service; sleep 3
ok "and stays off when it isn't chosen" "ask '{\"do\":\"status\"}' | grep -q '\"on\":false'"
until_ 15 "! kill -0 $AGENT"
ok "ports are given back" "! nmcli -g NAME con show | grep -q zerorouter && ! ip link show zr1"
ok "the helper's service is gone" "! test -e $U/zerorouter-agent.service"
ok "nothing is passed on" "[ \$(cat /proc/sys/net/ipv4/ip_forward) = 0 ]"
until_ 40 "[ \$(systemctl is-active zerorouter.service) = inactive ]"
ok "switched off it ends by itself" "[ \$(systemctl is-active zerorouter.service) = inactive ]"
ok "the app can start it again" "systemctl is-active zerorouter.socket && ask '{\"do\":\"status\"}'"
[ $bad = 0 ] || { ask '{"do":"routes"}' | grep -o "\"note.*"; vtysh -c "show version" 2>&1 | head -3; ls -ld /run/frr; journalctl -u zerorouter --no-pager -o cat | grep -v "pam_unix\|user info" | tail -30; cat /tmp/agent.log; head -12 /tmp/frr.log; tail -5 /tmp/frr.log; nmcli dev; nmcli con; nft list table inet zerorouter; }
exit $bad
S
$CZ ssh "$(cat "$OUT/vm-steps.sh")" | tee "$OUT/vm-test.txt"
