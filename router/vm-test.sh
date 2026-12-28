#!/usr/bin/env bash
# After the smoke test, in the same VM: the installed service routes between pretend cables with Debian 13's own
# programs, with a VLAN, as uid 1000 with only its network rights, without the app, over a crash and a restart, and takes
# everything back. Before that, an update from 0.1.0 with settings. Usage: vm-test.sh <results folder>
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
with() { python3 -c 'import json,sys
c=json.load(sys.stdin)["config"]; exec(sys.argv[1]); print(json.dumps({"do":"set","config":c}))' "$1"; }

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

# Settings made with 0.1.0 are all there after the update, and the router goes on.
NEW=$(ls /tmp/zerorouter_*_arm64.deb | grep -v _0.1.0_ | tail -1)
if [ -f /tmp/old/zerorouter.deb ]; then
  systemctl stop zerorouter.service zerorouter.socket; dpkg -r zerorouter >/dev/null; rm -rf /var/lib/zerorouter/* /run/zerorouter/*
  dpkg -i /tmp/old/zerorouter.deb >/dev/null; systemctl restart zerorouter.service; sleep 1
  ask "$(ask '{"do":"config"}' | with 'c["out"].update(port="'$E'",fixed=True,address="10.77.0.2/24",gateway="10.77.0.1",main=False); c["networks"]=[{"id":1,"name":"Bench","address":"192.168.110.1/24","ports":["'$A'"],"dhcp":True,"internet":True},{"id":2,"name":"Second","address":"192.168.120.1/24","ports":["'$B'"],"lan":True}]; c["machines"]=[{"mac":"02:00:00:00:0c:01","name":"Printer","address":"192.168.110.9"}]')" | cut -c1-200
  ask '{"do":"password","password":"correct horse"}' >/dev/null
  ask "$(ask '{"do":"config"}' | with 'c["web"]["on"]=True')" >/dev/null
  ask '{"do":"switch","on":true}' >/dev/null
  HOME=/tmp/person /usr/share/zerorouter/zerorouter-agent > /tmp/agent-old.log 2>&1 & OLDAGENT=$!
  until_ 60 "ip netns exec m1 ping -c1 -W1 203.0.113.1"; ok "0.1.0 routes before the update" "ip netns exec m1 ping -c1 -W2 203.0.113.1"
  ask '{"do":"config"}' > /tmp/before.json
  dpkg -i "$NEW" > /tmp/update.log 2>&1; ok "the update installs" "dpkg-query -W -f '\${Version}' zerorouter | grep -v '^0.1.0'"
  ok "the router is on after the update" "until_ 60 'ip netns exec m1 ping -c1 -W1 203.0.113.1' && ask '{\"do\":\"status\"}' | grep -q '\"on\":true'"
  ask '{"do":"config"}' > /tmp/after.json
  ok "every setting of 0.1.0 is still there" "python3 -c 'import json
def same(a,b): return all(k in b and same(v,b[k]) for k,v in a.items()) if isinstance(a,dict) else len(a)==len(b) and all(map(same,a,b)) if isinstance(a,list) else a==b
a,b=[json.load(open(\"/tmp/\"+n+\".json\"))[\"config\"] for n in (\"before\",\"after\")]
assert len(a[\"networks\"])==2 and a[\"web\"][\"on\"] and same(a,b)'"
  cat > /tmp/login.sh <<'P'
exec 3<>"/dev/tcp/192.168.110.1/80"; B='{"do":"login","password":"'$1'"}'
printf 'POST /api HTTP/1.1\r\nHost: 192.168.110.1\r\nX-ZeroRouter: 1\r\nContent-Length: %d\r\n\r\n%s' ${#B} "$B" >&3; timeout 5 cat <&3 | grep -q '^Set-Cookie: zerorouter=.'
P
  ok "the web page takes the old password" "until_ 15 'ip netns exec m1 timeout 8 bash /tmp/login.sh \"correct horse\"'"
  ok "and no other" "! ip netns exec m1 timeout 8 bash /tmp/login.sh wrong"
  ask '{"do":"switch","on":false}' >/dev/null; until_ 20 "! ip link show zr1"; kill $OLDAGENT 2>/dev/null
else echo "FAIL  the 0.1.0 package is missing"; bad=1; fi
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
OLD=$(mktemp -d); trap 'rm -rf "$OLD"' EXIT
curl -fsSL --retry 3 -o "$OLD/zerorouter.deb" https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/64e39b037aef86490fe72525acd6a67a45125ee4/dist/zerorouter_0.1.0_arm64.deb
base64 -w 76 "$OLD/zerorouter.deb" | $CZ ssh "mkdir -p /tmp/old && base64 -d > /tmp/old/zerorouter.deb"

# Wi-Fi with the kernel's pretend radios: a USB dongle as a hotspot, then as the internet side with the built-in Wi-Fi as
# the hotspot. The radios are loaded only here, so other apps' tests don't see them.
cat > "$OUT/wifi-steps.sh" <<'S'
{ command -v wpa_supplicant && command -v iw; } >/dev/null || { apt-get update && apt-get install -y --no-install-recommends wpasupplicant iw; } > /tmp/wifi-apt.log 2>&1
for m in rfkill libarc4 ctr ccm cmac gf128mul ghash-generic gcm cfg80211 mac80211; do [ -f /tmp/wifi/$m.ko ] && insmod /tmp/wifi/$m.ko 2>/dev/null; done
insmod /tmp/wifi/mac80211_hwsim.ko radios=3
systemctl restart NetworkManager
ok "three pretend radios" "until_ 10 '[ \$(iw dev | grep -c Interface) -ge 3 ]'"
nmcli dev set wlan2 managed no; ip netns add air; iw phy "$(cat /sys/class/net/wlan2/phy80211/name)" set netns name air; ip -n air link set lo up
printf '[Service]\nEnvironment=ZEROROUTER_IFACES=cable0,cable1,cable2,wlan0,wlan1\n' > /run/systemd/system/zerorouter.service.d/lab.conf
systemctl daemon-reload; systemctl stop zerorouter.service; rm -rf /run/zerorouter/*; systemctl start zerorouter.service
for c in cable0 cable1 cable2; do nmcli dev set $c managed yes; done
D=wl$(tr -d : < /sys/class/net/wlan1/phy80211/macaddress)
ok "the dongle is a port of its own" "until_ 10 'ask \"{\\\"do\\\":\\\"status\\\"}\" | grep -q $D'"
station() { printf 'ctrl_interface=/run/wpa-air\nnetwork={\n%s\n}\n' "$1" > /tmp/air.conf; ip netns exec air wpa_supplicant -B -i wlan2 -c /tmp/air.conf -P /tmp/air.pid >/dev/null; }

ask '{"do":"setup","from":"'$E'","to":["'$D'"],"hotspot":{"name":"Dongle test","password":"correct horse"},"on":true}' | cut -c1-200
HOME=/tmp/person /usr/share/zerorouter/zerorouter-agent > /tmp/agent-wifi.log 2>&1 & AGENT=$!
station "$(printf 'ssid="Dongle test"\npsk="correct horse"\nscan_ssid=1')"
ok "a machine joins the dongle's hotspot" "until_ 60 'ip netns exec air iw dev wlan2 link | grep -q \"SSID: Dongle test\"'"
GW=$(ask '{"do":"config"}' | python3 -c 'import json,sys; print(json.load(sys.stdin)["config"]["networks"][0]["address"].split("/")[0])')
ip -n air addr add ${GW%.*}.77/24 dev wlan2; ip -n air route add default via $GW
ok "and reaches the internet side" "until_ 30 'ip netns exec air ping -c1 -W1 203.0.113.1'"
ok "a wrong password stays out" "kill \$(cat /tmp/air.pid); sleep 1; station \"\$(printf 'ssid=\\\"Dongle test\\\"\npsk=\\\"wrong password\\\"')\"; sleep 8; ! ip netns exec air iw dev wlan2 link | grep -q Connected"
kill $(cat /tmp/air.pid); sleep 1

# Now the pretend radio is somebody's Wi-Fi with internet, and the dongle joins it.
ip -n air addr flush dev wlan2; ip -n air addr add 10.88.0.1/24 dev wlan2; ip -n air addr add 203.0.113.9/32 dev lo
station "$(printf 'ssid="Uplink"\npsk="uplink secret"\nmode=2\nkey_mgmt=WPA-PSK\nfrequency=2437')"
ip netns exec air dnsmasq --no-daemon --port=0 --interface=wlan2 --bind-interfaces --dhcp-range=10.88.0.50,10.88.0.60,1h --leasefile-ro > /tmp/air-dhcp.log 2>&1 & AIRDHCP=$!
ask '{"do":"setup","from":"'$D'","to":["'$A'"],"wifi_name":"Uplink","wifi_password":"uplink secret","on":true}' | cut -c1-200
ok "the dongle joins a Wi-Fi as the internet side" "until_ 60 'ip -4 addr show wlan1 | grep -q 10.88.0.'"
ip -n m1 addr flush dev eth0; ip -n m1 addr add ${GW%.*}.78/24 dev eth0; ip -n m1 route replace default via $GW
ok "a machine on a cable gets out through it" "until_ 30 'ip netns exec m1 ping -c1 -W1 203.0.113.9'"
ask '{"do":"setup","from":"'$D'","to":["'$A'","wlan0"],"hotspot":{"name":"Built-in test","password":"correct horse"},"on":true}' | cut -c1-200
ok "the built-in Wi-Fi is a hotspot at the same time" "until_ 60 'iw dev wlan0 info | grep -q \"type AP\"' && until_ 30 'ip netns exec m1 ping -c1 -W1 203.0.113.9'"
ask '{"do":"switch","on":false}' >/dev/null
ok "switched off, both radios are given back" "until_ 30 '! nmcli -g NAME con show | grep -q zerorouter && ! iw dev | grep -q \"type AP\"'"
kill $(cat /tmp/air.pid) $AIRDHCP $AGENT 2>/dev/null
[ $bad = 0 ] || { tail -5 /tmp/wifi-apt.log; cat /tmp/agent-wifi.log; iw dev; nmcli dev; nmcli con; journalctl -u zerorouter -u NetworkManager --no-pager -o cat | grep -i "wlan\|wifi\|zerorouter" | tail -40; }
exit $bad
S
KO=$(mktemp -d); trap 'rm -rf "$OLD" "$KO"' EXIT
dpkg-deb -x ../test-env/.cache/kernel/debs/linux-image-*.deb "$KO"; mkdir "$KO/wifi"
for m in mac80211_hwsim mac80211 cfg80211 libarc4 rfkill ctr ccm cmac gf128mul ghash-generic gcm; do find "$KO/usr" "$KO/lib" -name "$m.ko*" -exec mv {} "$KO/wifi/" \; 2>/dev/null || true; done
for f in "$KO"/wifi/*.xz; do [ -f "$f" ] && xz -d "$f"; done; for f in "$KO"/wifi/*.zst; do [ -f "$f" ] && zstd -q --rm -d "$f"; done
tar -C "$KO" -cz wifi | base64 -w 76 | $CZ ssh "base64 -d | tar -C /tmp -xz"

rc=0
$CZ ssh "$(cat "$OUT/vm-steps.sh")" | tee "$OUT/vm-test.txt" || rc=1
{ sed '/^\[ -f/,$d' "$OUT/vm-steps.sh"; grep '^A=02' "$OUT/vm-steps.sh"; cat "$OUT/wifi-steps.sh"; } > "$OUT/wifi.sh"
$CZ ssh "$(cat "$OUT/wifi.sh")" | tee "$OUT/wifi-test.txt" || rc=1
exit $rc
