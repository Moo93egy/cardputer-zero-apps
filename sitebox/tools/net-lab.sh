#!/bin/bash
# Runs the real server on a pretend cable, with other people's programs as devices: udhcpc, dhclient, BusyBox udhcpd as
# another DHCP server, tftp, atftp, curl, lftp, ntpdate, chrony, logger. Each end is in its own network namespace. About a minute.
# Needs root, iproute2, busybox, isc-dhcp-client, tftp-hpa, atftp, curl, lftp, ntpsec-ntpdate, bsdutils, python3.
# Usage: sudo tools/net-lab.sh <siteboxd>
set -u
D="$(realpath "${1:?usage: net-lab.sh <siteboxd>}")"
HERE="$(dirname "$(realpath "$0")")"
T="$(mktemp -d /tmp/net-lab.XXXXXX)"
chmod 755 "$T"
FAILED=0
PIDS=()
cleanup() {
  for p in "${PIDS[@]}"; do kill "$p" 2>/dev/null; done
  wait 2>/dev/null
  for n in sbz sba sbb sbr; do ip netns del $n 2>/dev/null; done
  rm -rf "$T"
}
trap cleanup EXIT
ok() { if eval "$2" >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1   ($2)"; FAILED=1; fi; }
box() { python3 "$HERE/ask.py" "$T/sock" "$@"; }
until_ok() { local i; for i in $(seq 1 "$1"); do eval "$2" >/dev/null 2>&1 && return 0; sleep 0.25; done; return 1; }

# A switch (sbr) with the Zero (sbz) and two devices. A Siemens and a Hirschmann hardware address.
for n in sbr sbz sba sbb; do ip netns add $n; ip -n $n link set lo up; done
ip -n sbr link add br0 type bridge; ip -n sbr link set br0 up
i=0
for n in "sbz 02:00:00:00:00:01" "sba 00:1b:1b:00:00:0a" "sbb 00:80:63:00:00:0b"; do
  set -- $n; i=$((i+1))
  ip link add sbv$i netns sbr type veth peer name eth0 address "$2" netns "$1"
  ip -n sbr link set sbv$i master br0 up; ip -n "$1" link set eth0 up
done
mkdir -p "$T/state" "$T/run" "$T/a"
STATE_DIRECTORY="$T/state" RUNTIME_DIRECTORY="$T/run" SITEBOX_SOCKET="$T/sock" SITEBOX_IFACES=eth0 ip netns exec sbz "$D" >"$T/log" 2>&1 &
PIDS+=($!)
SERVER=$!
until_ok 20 "[ -S $T/sock ]"
Z=192.168.50.1
A="ip netns exec sba"; B="ip netns exec sbb"

echo "== off"
ok "nothing is open, no address on the port" "! ip -n sbz -4 addr show dev eth0 | grep -q $Z; [ -z \"\$(ip netns exec sbz ss -Hlnu)\$(ip netns exec sbz ss -Hlnt)\" ]"

echo "== another DHCP server is there first"
$B true; ip -n sbb addr add 192.168.50.9/24 dev eth0
printf 'start 192.168.50.60\nend 192.168.50.70\ninterface eth0\nlease_file %s/udhcpd.leases\npidfile %s/udhcpd.pid\n' "$T" "$T" > "$T/udhcpd.conf"; touch "$T/udhcpd.leases"
$B busybox udhcpd -f "$T/udhcpd.conf" 2>"$T/udhcpd.log" & OTHER=$!
box switch dhcp on >/dev/null
ok "it is found, and SiteBox stays silent" "until_ok 40 'box status | grep -q \"already does it\"'; box status dhcp | grep -q 'Paused: 192.168.50.9'"
ok "port 67 is closed meanwhile" "! ip netns exec sbz ss -Hlnu | grep -q ':67 '"
kill $OTHER; wait $OTHER 2>/dev/null
box switch dhcp off >/dev/null; box switch dhcp on >/dev/null
ok "searches before it serves" "until_ok 12 'box status dhcp | grep -q \"Looking for another\"'"
ok "serves when nobody else does" "until_ok 40 'box status dhcp | grep -q \"\\\"on\\\", \\\"text\\\": \\\"0 devices\"'"

echo "== DHCP"
box switch files on >/dev/null; box switch time on >/dev/null; box switch log on >/dev/null
box set bootfile=boot.cfg router=192.168.50.254 dns=192.168.50.1 >/dev/null
printf '#!/bin/sh\nenv > %s/udhcpc.$1\n[ "$1" = bound ] && ip addr add $ip/$mask dev $interface\nexit 0\n' "$T" > "$T/udhcpc.sh"; chmod +x "$T/udhcpc.sh"
ip -n sbb addr add 192.168.50.100/24 dev eth0   # a device with a fixed address inside the range
ok "udhcpc gets an address, not one that is in use" "$A busybox udhcpc -i eth0 -n -q -t 5 -T 1 -x hostname:plc-1 -O ntpsrv -O tftp -O bootfile -O 7 -s $T/udhcpc.sh && grep -q '^ip=192.168.50.101' $T/udhcpc.bound"
ok "mask, router, name server" "grep -q '^mask=24' $T/udhcpc.bound && grep -q '^router=192.168.50.254' $T/udhcpc.bound && grep -q '^dns=192.168.50.1' $T/udhcpc.bound"
ok "time server, boot file, log server" "grep -q '^ntpsrv=$Z' $T/udhcpc.bound && grep -Eq '^(bootfile|boot_file)=boot.cfg' $T/udhcpc.bound && grep -q '^opt7=c0a83201' $T/udhcpc.bound"
ok "the list has its name and maker" "box devices | grep plc-1 | grep Siemens | grep -q '\"state\": \"has\"'"
ip -n sba addr flush dev eth0; ip -n sbb addr flush dev eth0
box device 00:80:63:00:00:0b switch-b 192.168.50.20 >/dev/null
ok "dhclient gets the address chosen for it" "$B dhclient -1 -v -lf $T/dhclient.leases -pf $T/dhclient.pid -sf /bin/true eth0 2>&1 | grep -q 'bound to 192.168.50.20'"
ok "dhclient renews" "grep -q 'fixed-address 192.168.50.20' $T/dhclient.leases"
$B pkill -F "$T/dhclient.pid" 2>/dev/null
ok "BOOTP: no address without a choice, but it is in the list" "! $A python3 $HERE/bootp.py eth0 00:00:bc:11:22:33 && box devices | grep 00:00:bc | grep Rockwell | grep -q asks"
box device 00:00:bc:11:22:33 drive 192.168.50.30 >/dev/null
ok "BOOTP: the chosen address" "$A python3 $HERE/bootp.py eth0 00:00:bc:11:22:33 | grep -q 192.168.50.30"

ip -n sba addr add 192.168.50.101/24 dev eth0; ip -n sbb addr add 192.168.50.20/24 dev eth0
echo "== TFTP"
F="$T/state/files"; head -c 3000000 /dev/urandom > "$F/firmware.bin"; printf 'line 1\nline 2\n' > "$F/boot.cfg"; head -c 1024 /dev/urandom > "$F/even.bin"; mkdir "$F/cfg"; echo hidden > "$F/.hidden"; ln -s /etc/passwd "$F/link"; echo up > "$T/up.cfg"
cd "$T/a"
ok "tftp-hpa reads 3 MB" "$A tftp -m binary $Z -c get firmware.bin && cmp firmware.bin $F/firmware.bin"
ok "atftp reads with big blocks" "$A atftp --option 'blksize 1428' --option 'tsize 0' -g -r /firmware.bin -l at.bin $Z && cmp at.bin $F/firmware.bin"
ok "a file that fills its last block" "$A tftp -m binary $Z -c get even.bin && cmp even.bin $F/even.bin"
ok "text mode" "$A tftp -m ascii $Z -c get boot.cfg && cmp boot.cfg $F/boot.cfg"
ok "curl over TFTP" "$A curl -s tftp://$Z/firmware.bin -o c.bin && cmp c.bin $F/firmware.bin"
head -c 6000 /dev/urandom > "$F/lossy.bin"
ok "reading with lost and doubled packets" "$A python3 $HERE/tftp_lossy.py $Z get lossy.bin lossy.bin && cmp lossy.bin $F/lossy.bin"
ok "nothing outside the folder" "! $A curl -sf --path-as-is tftp://$Z/../config.json -o x; ! $A curl -sf tftp://$Z/.hidden -o x; ! $A curl -sf tftp://$Z/link -o x"
ok "storing is refused at first" "! $A curl -sf -T $T/up.cfg tftp://$Z/up.cfg; [ ! -e $F/up.cfg ]"
box set store=new >/dev/null
ok "storing when allowed" "$A curl -sf -T $T/up.cfg tftp://$Z/cfg/up.cfg && cmp $T/up.cfg $F/cfg/up.cfg"
ok "storing 3 MB" "$A atftp --option 'blksize 1428' -p -l firmware.bin -r up.bin $Z && cmp firmware.bin $F/up.bin"
ok "storing with lost and doubled packets" "$A python3 $HERE/tftp_lossy.py $Z put lossy2.bin lossy.bin && cmp lossy.bin $F/lossy2.bin"
ok "but not over a file that is there" "! $A curl -sf -T $T/up.cfg tftp://$Z/boot.cfg; grep -q 'line 1' $F/boot.cfg"
ok "no half files are left" "[ -z \"\$(find $F -name '.part*')\" ]"

echo "== FTP"
ok "list and read" "$B curl -s ftp://$Z/ | grep -q firmware.bin && $B curl -s ftp://$Z/firmware.bin -o f.bin && cmp f.bin $F/firmware.bin"
ok "active connection (PORT)" "$B curl -s -P - --disable-eprt ftp://$Z/firmware.bin -o f2.bin && cmp f2.bin $F/firmware.bin"
ok "goes on where it stopped" "head -c 1000000 f.bin > r.bin; $B curl -s -C - ftp://$Z/firmware.bin -o r.bin && cmp r.bin $F/firmware.bin"
ok "store a new file, not over an old one" "$B curl -s -T $T/up.cfg ftp://$Z/cfg/new.cfg && cmp $T/up.cfg $F/cfg/new.cfg && ! $B curl -s -T $T/up.cfg ftp://$Z/boot.cfg"
ok "nothing outside the folder" "! $B curl -sf --path-as-is ftp://$Z/../config.json; ! $B curl -sf ftp://$Z/link; ! $B curl -s ftp://$Z/ | grep -Eq 'hidden|link'"
ok "no delete while replacing is off" "! $B curl -sf -Q 'DELE boot.cfg' ftp://$Z/; [ -e $F/boot.cfg ]"
box set store=replace user=tech password=secret >/dev/null
ok "name and password" "! $B curl -sf ftp://$Z/ && $B curl -sf -u tech:secret ftp://$Z/ | grep -q cfg"
ok "lftp: replace, rename, folder, delete" "$B timeout 20 lftp -u tech,secret $Z -e 'set net:max-retries 1; set cmd:fail-exit yes; put -O / $T/up.cfg -o boot.cfg; mv boot.cfg b.cfg; mkdir d; mv b.cfg d/b.cfg; rm d/b.cfg; rmdir d; quit' && [ ! -e $F/d ] && [ ! -e $F/boot.cfg ]"
ok "no connection to somebody else (PORT)" "printf 'USER tech\r\nPASS secret\r\nPORT 192,168,50,101,10,10\r\nQUIT\r\n' | $B timeout 5 python3 $HERE/talk.py $Z 21 | grep -q '^501'"
ok "the list of transfers" "box transfers | grep -q '\"name\": \"firmware.bin\"' && box transfers | grep -q 'devices may not store files'"
cd /

echo "== time"
ok "ntpdate accepts the clock" "$A ntpdate -q $Z 2>&1 | tee $T/ntp | grep -Eq '$Z'"
ok "chrony accepts it" "$A timeout 20 chronyd -Q -t 8 -f /dev/null 'server $Z iburst' 2>&1 | grep -q 'System clock wrong by'"
ok "the list has who asked" "box askers | grep -q 192.168.50.101"

echo "== messages"
$A logger -n $Z -P 514 -d -t plc -p local0.err "Module 3 is missing"
$B logger -n $Z -P 514 -T --rfc5424 -t switch -p daemon.notice "Port 5 link up"
$B logger -n $Z -P 514 -T --octet-count -t switch -p daemon.warning "Port 6 link down"
sleep 0.5
ok "over UDP and TCP" "box messages | grep -q 'Module 3 is missing' && box messages | grep 'Port 5 link up' | grep -q '\"app\": \"switch\"' && box messages | grep 'Port 6' | grep -q '\"severity\": 4'"
ok "in the day's file" "until_ok 24 'grep -q \"Module 3\" $T/state/messages/messages-*.txt'"

echo "== the cable, and switching off"
ip -n sbz addr flush dev eth0; sleep 2
ok "the address comes back when it is taken away" "ip -n sbz -4 addr show dev eth0 | grep -q $Z/24"
ip -n sbr link set sbv1 down; sleep 1.2
ok "says that the cable is out" "box status dhcp | grep -q 'Waiting for a cable'"
ip -n sbr link set sbv1 up; sleep 2.5
ok "looks again after another cable" "box status dhcp | grep -q 'Looking for another'"
ok "the switches are kept over a restart of the service" "grep -q '\"dhcp\": true' $T/run/on.json"
grep VmRSS /proc/$SERVER/status
for s in dhcp files time log; do box switch $s off >/dev/null; done; sleep 1
ok "everything is closed and the address is gone" "! ip -n sbz -4 addr show dev eth0 | grep -q $Z; [ -z \"\$(ip netns exec sbz ss -Hlnu)\$(ip netns exec sbz ss -Hlnt)\" ]"
kill -0 $SERVER || { echo "FAIL  the server ended"; FAILED=1; }
[ $FAILED = 0 ] && echo "all passed" || { echo "--- log"; tail -40 "$T/log"; }
exit $FAILED
