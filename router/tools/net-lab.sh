#!/bin/bash
# Tries the router with real programs in network namespaces: an internet provider, machines, and "the Zero" with
# NetworkManager, dnsmasq, nftables and FRRouting. Nothing of this machine's own network is touched.
#   sudo tools/net-lab.sh <folder with zerorouterd, zerorouter-agent, zerorouter-web>
# LAB_ROOT: a folder with Debian 13 (debootstrap), to use its versions of the programs. It needs a user with uid 1000.
# LAB_TAILSCALE: a folder with tailscale, tailscaled, derper and headscale (all from "go install"), for the part "remote".
# LAB_ONLY="rules cables web routes help vlan remote": only these parts. Several labs can run at the same time.
set -u
[ "$(id -u)" = 0 ] || { echo "needs root"; exit 1; }
# Processes and mounts of its own: when the script ends, everything of the lab is gone.
[ -n "${LAB_INSIDE:-}" ] || LAB_INSIDE=1 exec unshare -mpf --kill-child --mount-proc "$0" "$(realpath "$1")"
BIN=$1; ROOT=${LAB_ROOT:-/}; W=/tmp/zrlab; FAILED=0; RUNNING=""
mkdir -p $W /run/netns; mount --make-rprivate /; mount -t tmpfs t $W; mount -t tmpfs t /run/netns
if [ -n "${LAB_LOGS:-}" ]; then mkdir -p "$LAB_LOGS"; mount --bind "$LAB_LOGS" $W; rm -rf ${W:?}/*; fi
cp "$BIN"/zerorouter{d,-agent,-web} $W/

ok() { echo "  ok    $1"; }
bad() { echo "  WRONG $1${2:+: $2}"; FAILED=$((FAILED + 1)); }
is() { if [ "$2" = "$3" ]; then ok "$1"; else bad "$1" "wanted '$3', got '$2'"; fi; }
has() { case "$2" in *"$3"*) ok "$1";; *) bad "$1" "no '$3' in '${2:0:300}'";; esac; }
yes_() { local t=$1; shift; if "$@" >/dev/null 2>&1; then ok "$t"; else bad "$t" "$*"; fi; }
no_() { local t=$1; shift; if "$@" >/dev/null 2>&1; then bad "$t" "$*"; else ok "$t"; fi; }
until_() { local n=$1; shift; for _ in $(seq $((n * 5))); do "$@" >/dev/null 2>&1 && return 0; sleep 0.2; done; return 1; }
in_() { local n=$1; shift; ip netns exec "$n" "$@"; }
z() { nsenter -t "$(cat $W/pid)" -m -n chroot "$ROOT" "$@"; }
moo() { z setpriv --reuid 1000 --regid 1000 --init-groups "$@"; }
# One request to the background program, as the app does it.
ask() { moo python3 -c 'import socket,sys
s=socket.socket(socket.AF_UNIX); s.connect("/run/zr/sock"); s.sendall(sys.argv[1].encode()+b"\n"); d=b""
while not d.endswith(b"\n"):
  x=s.recv(65536)
  if not x: break
  d+=x
print(d.decode().strip())' "$1" 2>&1 || true; }
get() { python3 -c 'import json,sys
d=json.load(sys.stdin)
for k in sys.argv[1].split("."): d=d[int(k)] if isinstance(d,list) else d[k]
print(json.dumps(d) if not isinstance(d,str) else d)' "$1" 2>&1 | tail -1; }
# Changes the settings with a line of Python on "c".
change() { local c; c=$(ask '{"do":"config"}' | python3 -c 'import json,sys
c=json.load(sys.stdin)["config"]; exec(sys.argv[1]); print(json.dumps({"do":"set","config":c}))' "$1"); ask "$c" | get ok; }
state() { ask '{"do":"status"}' | get "$1"; }

A=02:00:00:00:0a:01 B=02:00:00:00:0b:01 E=02:00:00:00:0e:01
for n in zrzero zrisp zrm1 zrm2 zrm3 zrother; do ip netns add $n; ip -n $n link set lo up; done
wire() { ip link add "$2" netns "$1" ${3:+address $3} type veth peer name eth0 netns "$4"; ip -n "$4" link set eth0 up; }
wire zrzero eth0 $E zrisp; wire zrzero usb0 $A zrm1; wire zrzero usb1 $B zrm2; wire zrzero wan9 "" zrother
in_ zrisp sysctl -qw net.ipv4.ip_forward=1
ip -n zrisp addr add 10.0.0.1/24 dev eth0; ip -n zrisp addr add 203.0.113.1/32 dev lo
ip -n zrother addr add 10.9.9.1/24 dev eth0; ip -n zrother addr add 203.0.113.1/32 dev lo
in_ zrisp dnsmasq --conf-file=/dev/null --pid-file= --no-daemon --no-resolv --no-hosts --interface=eth0 --bind-interfaces --dhcp-range=10.0.0.100,10.0.0.100,1h --dhcp-leasefile=$W/isp.leases --address=/shop.example/203.0.113.1 >$W/isp.log 2>&1 &
RUNNING="$RUNNING $!"

# The Zero: a mount namespace of its own, so that settings and sockets stay in the lab.
R=${ROOT%/}
ip netns exec zrzero unshare -m bash -c "mount --make-rprivate /; mount -t tmpfs t $R/run; mount -t sysfs -o ro s $R/sys; mount --bind /proc $R/proc 2>/dev/null
  mount -t tmpfs t $R/var/lib/NetworkManager; mount -t tmpfs t $R/etc/NetworkManager; mount -t tmpfs t $R/mnt; mkdir -p $R/run/dbus $R/run/zr $R/run/zrstate $R/run/frr $R/mnt/bin $R/etc/NetworkManager/system-connections
  cp $W/zerorouter* $R/mnt/bin/; chown 1000:1000 $R/run/zr $R/run/zrstate; chroot $ROOT chown frr:frr /run/frr 2>/dev/null
  printf '[main]\nplugins=keyfile\nauth-polkit=false\ndns=none\n[logging]\nlevel=INFO\n' > $R/etc/NetworkManager/NetworkManager.conf
  echo \$\$ > $W/pid; exec sleep 100000" & RUNNING="$RUNNING $!"
until_ 5 test -s $W/pid; sleep 0.3
ip -n zrzero addr add 10.9.9.2/24 dev wan9; ip -n zrzero link set wan9 up; ip -n zrzero route add default via 10.9.9.1 metric 600
z dbus-daemon --system --nofork --nopidfile >$W/dbus.log 2>&1 & RUNNING="$RUNNING $!"
until_ 5 z test -S /run/dbus/system_bus_socket
z NetworkManager --no-daemon >$W/nm.log 2>&1 & RUNNING="$RUNNING $!"
until_ 10 z nmcli general || { bad "NetworkManager runs" "$(tail -3 $W/nm.log)"; exit 1; }
z nmcli dev set wan9 managed no

daemon() {
  z setpriv --reuid 1000 --regid 1000 --init-groups --inh-caps +net_admin,+net_raw,+net_bind_service --ambient-caps +net_admin,+net_raw,+net_bind_service --bounding-set -all,+net_admin,+net_raw,+net_bind_service --no-new-privs \
    env ZEROROUTER_TAILSCALE=/run/zr-ts.sock ZEROROUTER_IFACES=eth0,usb0,usb1,usb7 ZEROROUTER_PROBE=203.0.113.1:80 ZEROROUTER_SOCKET=/run/zr/sock ZEROROUTER_PROGRAMS=/mnt/bin STATE_DIRECTORY=/run/zrstate RUNTIME_DIRECTORY=/run/zr /mnt/bin/zerorouterd >>$W/daemon.log 2>&1 &
  DAEMON=$!; RUNNING="$RUNNING $DAEMON"; until_ 5 z test -S /run/zr/sock; }
agent() { moo env ZEROROUTER_SOCKET=/run/zr/sock /mnt/bin/zerorouter-agent >>$W/agent.log 2>&1 & AGENT=$!; RUNNING="$RUNNING $AGENT"; }
lease() { in_ "$1" timeout "${2:-12}" busybox udhcpc -i eth0 -n -q -t "${3:-8}" -T 1 -s $W/udhcpc.sh >$W/udhcpc.log 2>&1; }
cat >$W/udhcpc.sh <<'S'
#!/bin/sh
[ "$1" = bound ] || exit 0
ip addr flush dev eth0; ip addr add "$ip/$mask" dev eth0; ip route replace default via "$router"; echo "$dns" > "/tmp/zrlab/dns-$ip"
S
chmod +x $W/udhcpc.sh
serve() { in_ "$1" ncat -lk "$2" --sh-exec "echo \$NCAT_REMOTE_ADDR $1" & RUNNING="$RUNNING $!"; }  # says who came
hello() { in_ "$1" timeout 4 ncat --recv-only -w 3 "$2" "$3" 2>/dev/null; }
part() { [ -z "${LAB_ONLY:-}" ] || case " $LAB_ONLY " in *" $1 "*) ;; *) return 1;; esac; echo "$1"; }
serve zrisp 80; serve zrm1 80; serve zrm2 80; serve zrother 80
daemon

echo "basics"
is "four ports minus the hidden one" "$(state ports | python3 -c 'import json,sys; print(sorted(p["iface"] for p in json.load(sys.stdin)))')" "['eth0', 'usb0', 'usb1']"
is "settings are saved" "$(change "c['out']['port']='$E'; c['networks']=[{'id':1,'name':'Office','address':'192.168.10.1/24','ports':['$A']},{'id':2,'name':'Machines','address':'192.168.20.1/24','ports':['$B'],'dhcp':False,'no_gateway':True}]")" true
is "it goes on" "$(ask '{"do":"switch","on":true}' | get on)" true; agent
until_ 15 sh -c "ip -n zrzero addr show zr1 | grep -q 192.168.10.1 && ip -n zrzero -4 addr show eth0 | grep -q 10.0.0.100" || bad "bridge and internet side get their addresses" "$(tail -3 $W/agent.log $W/nm.log)"
until_ 12 sh -c "[ \"\$(ip netns exec zrzero cat /proc/sys/net/ipv4/ip_forward)\" = 1 ]"
until_ 15 test "$(state networks.0.dhcp)" = on; sleep 1
until_ 15 lease zrm1 4 3; yes_ "a machine gets an address" sh -c "ip -n zrm1 addr | grep -q 'inet 192.168.10.1[0-9][0-9]/24'"
M1=$(ip -n zrm1 -4 -o addr show eth0 | awk '{print $4}' | cut -d/ -f1)
is "machine to internet, by the Zero's address" "$(hello zrm1 203.0.113.1 80)" "10.0.0.100 zrisp"
is "the Zero's own way stays unless chosen, here chosen" "$(ip -n zrzero route get 203.0.113.1 | grep -o 'dev [a-z0-9]*')" "dev eth0"
has "names from the internet" "$(in_ zrm1 busybox nslookup shop.example 192.168.10.1 2>&1)" 203.0.113.1
is "status says working" "$(state text)" Working
ip -n zrm2 addr add 192.168.20.50/24 dev eth0  # no router set, like many machines
is "networks are apart" "$(hello zrm1 192.168.20.50 80)" ""
no_ "outside can't come in" in_ zrisp sh -c "ip route replace 192.168.20.0/24 via 10.0.0.100; timeout 3 ncat --recv-only -w 2 192.168.20.50 80 | grep ."
no_ "outside can't use the Zero's name server" in_ zrisp timeout 4 busybox nslookup shop.example 10.0.0.100


if part rules; then
  is "forwards and 1:1 are saved" "$(change "c['forwards']=[{'name':'web','port':8080,'ip':'$M1','to':80}]; c['maps']=[{'outside':'10.0.0.60','inside':'$M1'},{'outside':'10.0.50.0/24','inside':'192.168.20.0/24'}]")" true
  is "overlapping 1:1 is refused" "$(change "c['maps'].append({'outside':'10.0.0.61','inside':'192.168.20.50'})")" false
  sleep 1; ip -n zrisp route replace 10.0.50.0/24 via 10.0.0.100
  is "port forward" "$(hello zrisp 10.0.0.100 8080)" "10.0.0.1 zrm1"
  is "1:1 of one address" "$(hello zrisp 10.0.0.60 80)" "10.0.0.1 zrm1"
  is "1:1 the other way" "$(hello zrm1 203.0.113.1 80)" "10.0.0.60 zrisp"
  is "1:1 of a network, machine without a router set" "$(hello zrisp 10.0.50.50 80)" "192.168.20.1 zrm2"
  is "reach is saved" "$(change "c['networks'][0]['reach']=True; c['forwards']=[]; c['maps']=[]")" true; sleep 0.5
  is "one network reaches the other" "$(hello zrm1 192.168.20.50 80)" "192.168.20.1 zrm2"
  no_ "the 1:1 address is gone" in_ zrisp ping -c1 -W1 10.0.0.60
  MAC=$(ip netns exec zrm1 cat /sys/class/net/eth0/address)
  is "names and blocking are saved" "$(change "c['names']=[{'name':'nas.home','ip':'192.168.20.50'}]; c['machines']=[{'mac':'$MAC','name':'Line 1','ip':'192.168.10.20','blocked':False}]")" true; sleep 1
  has "own name" "$(in_ zrm1 busybox nslookup nas.home 192.168.10.1 2>&1)" 192.168.20.50
  has "a machine's name" "$(in_ zrm1 busybox nslookup line-1.lan 192.168.10.1 2>&1)" 192.168.10.20
  lease zrm1; has "a fixed address by DHCP" "$(ip -n zrm1 addr)" 192.168.10.20
  has "machines are listed" "$(ask '{"do":"machines"}')" '"here":true'
  change "c['machines'][0]['blocked']=True" >/dev/null; sleep 0.5
  is "a blocked machine gets nothing" "$(hello zrm1 203.0.113.1 80)" ""
  change "c['machines']=[]; c['networks'][0]['limit']=20" >/dev/null; sleep 1
  in_ zrisp iperf3 -s -1 -D >/dev/null; RATE=$(in_ zrm1 iperf3 -c 203.0.113.1 -R -t 3 -J | python3 -c 'import json,sys; print(int(json.load(sys.stdin)["end"]["sum_received"]["bits_per_second"]/1e6))')
  if [ "$RATE" -ge 14 ] && [ "$RATE" -le 22 ]; then ok "limit of 20 Mbit/s: $RATE"; else bad "limit of 20 Mbit/s" "$RATE"; fi
  change "c['networks'][0]['limit']=0" >/dev/null
fi

if part cables; then
  ip -n zrisp link set eth0 down; sleep 3
  is "without internet side, machines don't slip out over the Zero's Wi-Fi" "$(hello zrm1 203.0.113.1 80)" ""
  has "status says why" "$(state text)" "No cable on the internet side"
  ip -n zrisp link set eth0 up; yes_ "internet comes back with the cable" until_ 25 sh -c "ip netns exec zrm1 timeout 2 ncat --recv-only -w 1 203.0.113.1 80 | grep -q zrisp"
  # The adapter moves to another socket and gets another name.
  ip -n zrzero link del usb0; sleep 2; ip link add usb7 netns zrzero address $A type veth peer name eth0 netns zrm1; ip -n zrm1 link set eth0 up
  yes_ "an adapter keeps its job in another USB socket" until_ 25 sh -c "ip -n zrzero link show usb7 | grep -q 'master zr1'"
  yes_ "and hands out addresses again" until_ 25 lease zrm1 4 3
  # Another DHCP server behind the Zero.
  ip -n zrm2 addr add 192.168.20.2/24 dev eth0
  in_ zrm2 dnsmasq --conf-file=/dev/null --pid-file= --no-daemon --port=0 --interface=eth0 --bind-interfaces --dhcp-range=192.168.20.80,192.168.20.90,1h --dhcp-leasefile=$W/m2.leases >/dev/null 2>&1 & OTHER=$!; RUNNING="$RUNNING $OTHER"; sleep 1
  change "c['networks'][1]['dhcp']=True" >/dev/null
  sleep 6; is "stays silent while another DHCP server is there" "$(state networks.1.dhcp)" other
  pkill -f m2.leases; for _ in $(seq 30); do sleep 1; [ "$(state networks.1.dhcp)" = on ] && break; done; is "starts when the other one is gone" "$(state networks.1.dhcp)" on
  change "c['networks'][1]['dhcp']=False" >/dev/null
fi

if part web; then
  api() { in_ "$1" curl -s -m 5 -b $W/jar -c $W/jar -H 'Content-Type: application/json' ${4:--H "X-ZeroRouter: 1"} -d "$3" "http://$2/api"; }
  is "needs a password first" "$(change "c['web']['on']=True")" false
  is "password too short" "$(ask '{"do":"password","password":"short"}' | get ok)" false
  ask '{"do":"password","password":"correct horse"}' >/dev/null; is "web page on" "$(change "c['web']['on']=True")" true
  until_ 5 sh -c "ip netns exec zrm1 curl -s -m 1 http://192.168.10.1/ | grep -q ZeroRouter" && ok "page is there" || bad "page is there"
  has "nothing without signing in" "$(api zrm1 192.168.10.1 '{"do":"config"}')" "Sign in first"
  has "wrong password" "$(api zrm1 192.168.10.1 '{"do":"login","password":"wrong"}')" "Wrong password"
  has "sign in" "$(api zrm1 192.168.10.1 '{"do":"login","password":"correct horse"}')" '"ok":true'
  OUT=$(api zrm1 192.168.10.1 '{"do":"config"}'); has "settings" "$OUT" 192.168.10.1; case "$OUT" in *\$*) bad "the password's hash stays inside";; *) ok "the password's hash stays inside";; esac
  has "other pages can't use the sign-in" "$(api zrm1 192.168.10.1 '{"do":"config"}' '-H X-Other:1')" "Bad request"
  has "no helper requests from the web" "$(api zrm1 192.168.10.1 '{"do":"plan"}')" "Not from the web page"
  for _ in 1 2 3 4 5; do api zrm1 192.168.10.1 '{"do":"login","password":"wrong"}' >/dev/null; done
  has "guessing is slowed down" "$(api zrm1 192.168.10.1 '{"do":"login","password":"correct horse"}')" "Too many"
  no_ "closed to the internet side" in_ zrisp curl -s -m 2 http://10.0.0.100/; no_ "closed to the Zero's Wi-Fi" in_ zrother curl -s -m 2 http://10.9.9.2/
  change "c['web']['outside']=True" >/dev/null; sleep 0.5; yes_ "open to the internet side when allowed" in_ zrisp curl -s -m 2 http://10.0.0.100/
  # LAB_BROWSER: a program that opens the page as a machine would. It gets the address and the password.
  if [ -n "${LAB_BROWSER:-}" ]; then sleep 31; in_ zrm1 $LAB_BROWSER http://192.168.10.1/ "correct horse" && ok "the page in a browser" || bad "the page in a browser"; fi
  P=$(pgrep -f "/mnt/bin/zerorouter-web" | tail -1); is "the web program has no rights" "$(awk '/CapEff/{print $2}' /proc/$P/status)" 0000000000000000
fi

if part routes; then
  ip -n zrm1 addr replace 192.168.10.2/24 dev eth0; ip -n zrm1 addr add 172.20.0.1/32 dev lo
  is "route is saved" "$(change "c['routes']=[{'to':'172.20.0.0/16','via':'192.168.10.2'}]")" true; sleep 0.5
  is "fixed route" "$(in_ zrzero ncat --recv-only -w 2 172.20.0.1 80 | cut -d' ' -f2)" zrm1
  change "c['routes']=[]" >/dev/null; no_ "route is gone" sh -c "ip -n zrzero route | grep 172.20"
  if z test -x /usr/lib/frr/zebra; then
    # FRRouting on the Zero as Debian starts it, and a neighbour at the provider.
    for d in mgmtd zebra ospfd ripd bgpd; do z test -x /usr/lib/frr/$d && z /usr/lib/frr/$d -d -A 127.0.0.1 >/dev/null 2>&1; done
    z sh -c "mkdir -p /run/frr/isp /etc/frr/isp; chown frr:frr /run/frr/isp"
    ISPPID=$(ip netns pids zrisp | head -1); NN="nsenter -t $(cat $W/pid) -m nsenter --net=/proc/$ISPPID/ns/net chroot $ROOT"
    for d in mgmtd zebra ospfd ripd bgpd; do z test -x /usr/lib/frr/$d && $NN /usr/lib/frr/$d -d -N isp -A 127.0.0.1 >/dev/null 2>&1; done
    ip -n zrisp addr add 10.77.0.1/24 dev lo; V="$NN vtysh -N isp"
    try() {  # name, settings of the neighbour, settings of ours
      $V -c 'conf t' "${@:4}" >/dev/null 2>&1
      is "$1 is saved" "$(change "c['dyn'].update($2)")" true
      yes_ "$1: the Zero learns the neighbour's network" until_ 25 sh -c "ip -n zrzero route | grep '10.77.0' | grep -q 'proto $3'"
      yes_ "$1: the neighbour learns ours" until_ 10 sh -c "ip -n zrisp route | grep -q '192.168.10.0/24'"
      has "$1: neighbour is shown" "$(ask '{"do":"routes"}')" '"good":true'
      change "c['dyn']['protocol']='off'" >/dev/null; sleep 1
      is "$1: taken back" "$(z vtysh -c 'show running-config' 2>/dev/null | grep -E '^router|^ ip (ospf|rip)')" ""
    }
    try OSPF "{'protocol':'ospf','area':'0','key':'secret1','hello':1,'dead':4}" ospf -c 'interface eth0' -c 'ip ospf area 0' -c 'ip ospf hello-interval 1' -c 'ip ospf dead-interval 4' -c 'ip ospf authentication message-digest' -c 'ip ospf message-digest-key 1 md5 secret1' -c exit -c 'interface lo' -c 'ip ospf area 0' -c exit -c 'router ospf'
    $V -c 'conf t' -c 'no router ospf' >/dev/null 2>&1; sleep 1
    try BGP "{'protocol':'bgp','own_as':65001,'peer_as':65000,'peer':'10.0.0.1','key':''}" bgp -c 'router bgp 65000' -c 'no bgp ebgp-requires-policy' -c 'neighbor 10.0.0.100 remote-as 65001' -c 'neighbor 10.0.0.100 timers connect 2' -c 'address-family ipv4 unicast' -c 'network 10.77.0.0/24'
    $V -c 'conf t' -c 'no router bgp 65000' >/dev/null 2>&1; sleep 1
    try RIP "{'protocol':'rip','key':''}" rip -c 'router rip' -c 'network eth0' -c 'network lo' -c 'timers basic 5 15 10'
    for d in mgmtd zebra ospfd ripd bgpd; do z sh -c "[ -f /run/frr/$d.pid ] && awk '/VmRSS/{print \"        memory $d \" \$2 \" kB\"}' /proc/\$(cat /run/frr/$d.pid)/status"; done
  else echo "  (no FRRouting here)"; fi
fi

if part help; then
  until_ 10 test "$(state outside.online.state)" = yes; is "the internet answers" "$(state outside.online.state)" yes
  profile() { z nmcli -t -f NAME,UUID con show | grep "^$1:"; }
  BEFORE=$(profile zerorouter-zr1)
  is "a guest network with a limit is saved" "$(change "c['networks'][1].update({'guest':True,'no_gateway':False,'limit_up':20}); c['networks'][0]['reach']=True")" true; sleep 1
  ip -n zrm2 route replace default via 192.168.20.1
  is "a guest reaches the internet" "$(hello zrm2 203.0.113.1 80)" "10.0.0.100 zrisp"
  is "but not the other network" "$(hello zrm2 "$M1" 80)" ""; no_ "nor private addresses outside" in_ zrm2 sh -c "timeout 3 ncat --recv-only -w 2 10.0.0.1 80 | grep ."
  in_ zrisp iperf3 -s -1 -D >/dev/null; RATE=$(in_ zrm2 iperf3 -c 203.0.113.1 -O 2 -t 3 -J | python3 -c 'import json,sys; print(int(json.load(sys.stdin)["end"]["sum_received"]["bits_per_second"]/1e6))')
  if [ "$RATE" -ge 12 ] && [ "$RATE" -le 22 ]; then ok "limit of 20 Mbit/s from the machines: $RATE"; else bad "limit of 20 Mbit/s from the machines" "$RATE"; fi
  UP=$(ask '{"do":"machines"}' | python3 -c 'import json,sys; print(max([int(m.get("up",0)) for m in json.load(sys.stdin)["machines"] if m["ip"]=="192.168.20.50"]+[0])>>20)')
  if [ "$UP" -ge 9 ] && [ "$UP" -le 18 ]; then ok "a machine's traffic is counted: $UP MB"; else bad "a machine's traffic is counted" "$UP MB"; fi
  change "c['networks'][1]['ports']=[]" >/dev/null; sleep 2
  is "a change of one network leaves the other alone" "$(profile zerorouter-zr1)" "$BEFORE"
  # A second way to the internet. The first one keeps its cable and still loses the internet.
  ip link add usb7 netns zrzero address 02:00:00:00:0c:01 type veth peer name eth1 netns zrother; ip -n zrother link set eth1 up; ip -n zrother addr add 10.8.0.1/24 dev eth1
  in_ zrother dnsmasq --conf-file=/dev/null --pid-file= --no-daemon --port=0 --interface=eth1 --bind-interfaces --dhcp-range=10.8.0.50,10.8.0.60,1h --dhcp-leasefile=$W/other.leases >/dev/null 2>&1 & RUNNING="$RUNNING $!"
  is "a backup is saved" "$(change "c['out']['backup']='02:00:00:00:0c:01'")" true
  yes_ "the backup gets an address" until_ 25 sh -c "ip -n zrzero -4 addr show usb7 | grep -q 10.8.0"
  is "the first way is still used" "$(hello zrm1 203.0.113.1 80 | cut -d' ' -f2)" zrisp
  ip -n zrisp addr del 203.0.113.1/32 dev lo; in_ zrisp nft 'add table ip gone; add chain ip gone f { type filter hook forward priority 0; policy drop; }'
  yes_ "the backup takes over" until_ 60 sh -c "ip netns exec zrm1 timeout 2 ncat --recv-only -w 1 203.0.113.1 80 | grep -q zrother"
  ip -n zrisp addr add 203.0.113.1/32 dev lo
  yes_ "and hands back" until_ 60 sh -c "ip netns exec zrm1 timeout 2 ncat --recv-only -w 1 203.0.113.1 80 | grep -q zrisp"
  has "events tell about it" "$(ask '{"do":"events"}')" "Internet is back"
  # The guided setup turns everything around.
  is "guided setup" "$(ask "{\"do\":\"setup\",\"from\":\"02:00:00:00:0c:01\",\"to\":[\"$A\",\"$B\"],\"web\":true,\"web_password\":\"correct horse\"}" | get on)" true
  yes_ "both machines are in one network" until_ 25 sh -c "ip -n zrzero link show usb1 | grep -q 'master zr1'"
  until_ 20 lease zrm2 4 3; is "and get internet the new way" "$(hello zrm2 203.0.113.1 80 | cut -d' ' -f2)" zrother
  yes_ "the web page is on" in_ zrm2 curl -s -m 3 http://192.168.10.1/
fi

if part vlan; then
  if ip link add link lo name vtest type vlan id 5 2>/dev/null; then ip link del vtest
    is "VLAN is saved" "$(change "c['vlans']=['$B/20']; c['networks'][1]['ports']=['$B/20']")" true
    ip -n zrm2 link add link eth0 name v20 type vlan id 20; ip -n zrm2 addr flush dev eth0; ip -n zrm2 addr add 192.168.20.51/24 dev v20; ip -n zrm2 link set v20 up
    yes_ "tagged machine is reached" until_ 15 in_ zrzero ping -c1 -W1 192.168.20.51
  else echo "  (this kernel has no VLANs)"; fi
fi

if part remote; then
  if [ -x "${LAB_TAILSCALE:-/none}/headscale" ]; then
    # A Tailscale of our own: its control server at the provider, this Zero, and somebody at home.
    T=$LAB_TAILSCALE; H=$W/hs; mkdir -p $H; cp "$T"/tailscale{,d} $W/; nsenter -t "$(cat $W/pid)" -m cp $W/tailscale{,d} $R/mnt/bin/
    ip netns add zrhome; ip -n zrhome link set lo up; wire zrisp home0 "" zrhome
    ip -n zrisp addr add 10.5.0.1/24 dev home0; ip -n zrisp link set home0 up; ip -n zrhome addr add 10.5.0.2/24 dev eth0; ip -n zrhome route add default via 10.5.0.1
    cat >$H/config.yaml <<Y
server_url: http://203.0.113.1:8088
listen_addr: 0.0.0.0:8088
metrics_listen_addr: 127.0.0.1:9099
grpc_listen_addr: 127.0.0.1:50443
noise: {private_key_path: $H/noise.key}
prefixes: {v4: 100.64.0.0/10, allocation: sequential}
derp: {server: {enabled: false}, urls: [], paths: [$H/derp.yaml], auto_update_enabled: false}
database: {type: sqlite, sqlite: {path: $H/db.sqlite}}
dns: {magic_dns: false, base_domain: tail.example, override_local_dns: false}
unix_socket: $H/hs.sock
Y
    printf 'regions:\n  900:\n    regionid: 900\n    regioncode: lab\n    regionname: lab\n    nodes: [{name: 900a, regionid: 900, hostname: 203.0.113.1, ipv4: 203.0.113.1, stunport: 3478, derpport: 3340, insecurefortests: true}]\n' >$H/derp.yaml
    in_ zrisp env HOME=$H "$T/derper" -dev -c $H/derper.key -stun-port 3478 >$W/derper.log 2>&1 & RUNNING="$RUNNING $!"
    hs() { in_ zrisp "$T/headscale" -c $H/config.yaml "$@"; }
    hs serve >$W/headscale.log 2>&1 & RUNNING="$RUNNING $!"
    until_ 10 hs users list; hs users create me >/dev/null 2>&1; KEY=$(hs preauthkeys create --user 1 --reusable 2>/dev/null | tail -1)
    unset http_proxy https_proxy HTTP_PROXY HTTPS_PROXY all_proxy ALL_PROXY  # the lab has an internet of its own
    export TS_DEBUG_USE_DERP_HTTP=1 TS_DEBUG_FIREWALL_MODE=nftables TS_NO_LOGS_NO_SUPPORT=1
    z sh -c 'mount -t tmpfs t /dev; mknod -m 666 /dev/null c 1 3; mknod -m 666 /dev/urandom c 1 9; mknod -m 666 /dev/random c 1 8; mkdir -p /dev/net; mknod -m 666 /dev/net/tun c 10 200'
    z /mnt/bin/tailscaled --state=/mnt/ts.state --statedir=/mnt/ts --socket=/run/zr-ts.sock >$W/ts-zero.log 2>&1 & RUNNING="$RUNNING $!"
    in_ zrhome $W/tailscaled --state=$H/home.state --statedir=$H/home --socket=$H/home.sock >$W/ts-home.log 2>&1 & RUNNING="$RUNNING $!"
    zts() { z /mnt/bin/tailscale --socket=/run/zr-ts.sock "$@"; }; hts() { in_ zrhome $W/tailscale --socket=$H/home.sock "$@"; }
    until_ 10 z test -S /run/zr-ts.sock
    zts up --login-server=http://203.0.113.1:8088 --auth-key="$KEY" --hostname=zero --accept-dns=false --timeout=30s >$W/up.log 2>&1 || bad "the Zero joins" "$(tail -3 $W/up.log)"
    hts up --login-server=http://203.0.113.1:8088 --auth-key="$KEY" --hostname=laptop --accept-dns=false --accept-routes --timeout=30s >>$W/up.log 2>&1 || bad "home joins" "$(tail -3 $W/up.log)"
    ZT=$(zts ip -4); yes_ "home reaches the Zero over Tailscale" until_ 20 in_ zrhome ping -c1 -W1 "$ZT"
    in_ zrhome ping -i 0.2 "$ZT" >$W/steady.txt & STEADY=$!
    in_ zrzero ncat -lk 22 --sh-exec "echo ssh" & RUNNING="$RUNNING $!"
    zts set --advertise-routes=10.99.0.0/24; was() { zts debug prefs | python3 -c 'import json,sys; p=json.load(sys.stdin); p.pop("OperatorUser",None); p.pop("Config",None); print(json.dumps(p,sort_keys=True))'; }
    PREFS=$(was); routes_now() { zts debug prefs | get AdvertiseRoutes; }
    is "nothing shared, nothing opens" "$(ask '{"do":"remote_switch","on":true}' | get ok)" false
    is "one port is shared" "$(change "c['remote']={'hours':0,'shares':[{'ip':'192.168.20.50','port':80,'at':8080}]}")" true
    is "SSH of the Zero can't be taken" "$(change "c['remote']['shares'].append({'ip':'192.168.20.50','port':22})")" false
    is "closed at first" "$(hello zrhome "$ZT" 8080)" ""
    is "opened, without any right in Tailscale" "$(ask '{"do":"remote_switch","on":true}' | get step)" ready
    is "home reaches the port, the machine has no router set" "$(hello zrhome "$ZT" 8080)" "192.168.20.1 zrm2"
    is "Tailscale's settings are untouched" "$(was)" "$PREFS"
    has "the main screen says so" "$(state text)" "Open from home"
    is "a network and a machine are shared" "$(change "c['remote']['shares']=[{'net':1},{'ip':'192.168.20.50'}]; c['networks'][1]['away']='10.77.2.0/24'")" true
    is "Tailscale refuses without a yes" "$(ask '{"do":"remote"}' | get step)" allow
    is "and the command is right" "$(ask '{"do":"remote"}' | get command)" "sudo tailscale set --advertise-routes=10.99.0.0/24,192.168.10.0/24,10.77.2.50/32"
    is "the old port is closed" "$(hello zrhome "$ZT" 8080)" ""
    zts set --operator="$(moo id -un)"; yes_ "with the yes it goes on by itself" until_ 12 sh -c "ip netns exec zrisp true; [ \"\$(nsenter -t $(cat $W/pid) -m -n chroot $ROOT /mnt/bin/tailscale --socket=/run/zr-ts.sock debug prefs | grep -c '10.77.2.50/32')\" = 1 ]"
    is "it waits for the approval" "$(ask '{"do":"remote"}' | get step)" approve
    is "not reachable before" "$(hello zrhome "$M1" 80)" ""
    NODE=$(hs nodes list -o json | python3 -c 'import json,sys; print([n["id"] for n in json.load(sys.stdin) if (n.get("given_name") or n.get("name"))=="zero"][0])')
    hs nodes approve-routes -i "$NODE" -r 192.168.10.0/24,10.77.2.50/32 >$W/approve.log 2>&1
    sleep 6; is "approved" "$(ask '{"do":"remote"}' | get step)" ready
    is "home reaches the network" "$(hello zrhome "$M1" 80)" "192.168.10.1 zrm1"
    is "home reaches the machine by its other address" "$(hello zrhome 10.77.2.50 80)" "192.168.20.1 zrm2"
    HT=$(hts ip -4); serve zrhome 80; sleep 0.5; is "a machine can't open connections to home" "$(hello zrm1 "$HT" 80)" ""
    # What is open ends with the switch, and Tailscale gets back what it had.
    in_ zrm1 ncat -lk 9000 --sh-exec 'while echo tick; do sleep 0.3; done' & RUNNING="$RUNNING $!"; sleep 0.3
    in_ zrhome timeout 20 ncat --recv-only "$M1" 9000 >$W/ticks.txt & sleep 2
    is "closed" "$(ask '{"do":"remote_switch","on":false}' | get on)" false; N=$(wc -l <$W/ticks.txt); sleep 3
    if [ "$N" -gt 2 ] && [ "$(wc -l <$W/ticks.txt)" -le $((N + 1)) ]; then ok "an open connection ends too"; else bad "an open connection ends too" "$N, $(wc -l <$W/ticks.txt)"; fi
    is "Tailscale has exactly its old settings" "$(was)" "$PREFS"
    is "nobody gets in" "$(hello zrhome "$M1" 80)" ""
    # Again: the approval stays. Then a crash, and the end of the service.
    ask '{"do":"remote_switch","on":true}' >/dev/null; yes_ "opened again without a new approval" until_ 15 sh -c "ip netns exec zrhome timeout 2 ncat --recv-only -w 1 $M1 80 | grep -q zrm1"
    kill -9 "$(pgrep -f '^/mnt/bin/zerorouterd' | tail -1)"; daemon; sleep 3; is "after a crash it stays open" "$(hello zrhome "$M1" 80)" "192.168.10.1 zrm1"
    kill -TERM "$(pgrep -f '^/mnt/bin/zerorouterd' | tail -1)"; sleep 2; is "the end of the service takes it back" "$(was)" "$PREFS"
    daemon; sleep 3; is "and its start brings it again" "$(routes_now)" '["10.99.0.0/24", "192.168.10.0/24", "10.77.2.50/32"]'
    kill $STEADY; is "the Tailscale connection of before never broke" "$(grep -c icmp_seq $W/steady.txt)" "$(tail -1 $W/steady.txt | sed 's/.*icmp_seq=\([0-9]*\).*/\1/')"
    # Switching the whole router off hands the internet port back to NetworkManager's own profile. That may take a moment, not more.
    in_ zrhome ping -i 0.2 "$ZT" >$W/off.txt & STEADY=$!; sleep 1
    # A power cut while it was open: the next start of the Zero finds the router off and takes the rest back.
    kill -9 "$(pgrep -f '^/mnt/bin/zerorouterd' | tail -1)"; z rm -f /run/zr/on.json; in_ zrzero sysctl -qw net.ipv4.ip_forward=0; daemon; ask '{"do":"status"}' >/dev/null; sleep 2
    is "after a power cut Tailscale gets its settings back" "$(was)" "$PREFS"; is "and it stays closed" "$(state remote.on)" false
    sleep 2; kill $STEADY; LOST=$(($(tail -1 $W/off.txt | sed 's/.*icmp_seq=\([0-9]*\).*/\1/') - $(grep -c icmp_seq $W/off.txt)))
    if [ "$LOST" -le 10 ]; then ok "router off: Tailscale is back within 2 seconds, $LOST of 5 pings a second lost"; else bad "router off: Tailscale is back within 2 seconds" "$LOST pings lost"; fi
    is "SSH over Tailscale works" "$(hello zrhome "$ZT" 22)" ssh
    zts down; pkill -f '^/mnt/bin/tailscaled'; sleep 1; z /mnt/bin/tailscaled --cleanup >/dev/null 2>&1; for t in filter nat mangle; do in_ zrzero nft delete table ip $t; done
    ask '{"do":"switch","on":true}' >/dev/null
  else echo "  (LAB_TAILSCALE is not set)"; fi
fi

echo "end"
grep -aE 'error|AddressSanitizer|runtime error' $W/daemon.log $W/agent.log | sort | uniq -c | head -20
awk '/VmRSS|RssAnon/{print "        zerorouterd " $1 " " $2 " kB"}' /proc/"$(pgrep -f '^/mnt/bin/zerorouterd' | tail -1)"/status
kill -9 "$(pgrep -f '^/mnt/bin/zerorouterd' | tail -1)"; daemon; sleep 2
is "after a crash it goes on by itself" "$(state on)" true
is "off" "$(ask '{"do":"switch","on":false}' | get on)" false; until_ 10 sh -c "! kill -0 $AGENT 2>/dev/null"; sleep 1
is "nothing is passed on" "$(in_ zrzero cat /proc/sys/net/ipv4/ip_forward)" 0
is "firewall is taken back" "$(in_ zrzero nft list tables 2>&1)" ""
is "rules are taken back" "$(ip -n zrzero rule | grep -c '510[01]')" 0
is "profiles are taken back" "$(z nmcli -g NAME con show | grep -c zerorouter)" 0
no_ "bridge is gone" ip -n zrzero link show zr1
no_ "no program is left" pgrep -f '/mnt/bin/zerorouter-(agent|web)|run/zr/dnsmasq'
echo; [ $FAILED = 0 ] && echo "all good" || echo "$FAILED wrong"
exit $((FAILED > 0))
