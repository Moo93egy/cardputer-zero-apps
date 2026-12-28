#!/usr/bin/env bash
# After the smoke test, in the same VM: the keys switched everything on. The VM's network has a DHCP server, so ours has
# to stay silent there. Then the services answer a machine on a second, pretend cable, without root rights, also without
# the app, and everything is off after a restart of the Zero. Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"

cat > "$OUT/vm-steps.sh" <<'S'
set -u
bad=0
ok() { if (eval "$2") >/dev/null 2>&1; then echo "ok    $1"; else echo "FAIL  $1"; bad=1; fi; }
log() { journalctl -u sitebox --no-pager -o cat; }
pc() { ip netns exec pc bash -c "$1"; }

ok "the keys switched all four services on" "[ \$(log | grep -c 'switched on') = 4 ]"
ok "it found the network's DHCP server and stays silent" "log | grep -q 'hands out addresses here'"
ok "the Zero kept its own address" "ip -4 -o addr show scope global | grep -q ' 10\.0\.2\.'"

# A second cable with a machine at its other end.
ip netns add pc; ip link add cable0 type veth peer name eth0 netns pc; ip link set cable0 up
ip -n pc link set lo up; ip -n pc link set eth0 up; ip -n pc addr add 192.168.50.7/24 dev eth0
mkdir -p /run/systemd/system/sitebox.service.d
printf '[Service]\nEnvironment=SITEBOX_IFACES=cable0\n' > /run/systemd/system/sitebox.service.d/lab.conf
systemctl daemon-reload; systemctl restart sitebox.service
for i in $(seq 40); do ss -lun | grep -q ':67 ' && ip -4 -o addr show dev cable0 | grep -q 192.168.50.1/24 && break; sleep 1; done
sleep 3
P=$(systemctl show -p MainPID --value sitebox)
grep -E '^(Uid|VmRSS|CapEff|NoNewPrivs)' /proc/$P/status
ok "not root" "grep -q '^Uid:[[:space:]]*1000' /proc/$P/status"
ok "only the right to use low ports" "grep -q '^CapEff:[[:space:]]*0000000000000400' /proc/$P/status"
ok "the fixed address is on the cable" "ip -4 -o addr show dev cable0 | grep -q 192.168.50.1/24"
ok "the ports are open" "for p in 67 69 123 514; do ss -lun | grep -q \":\$p \" || exit 1; done; ss -ltn | grep -q ':21 '"

services() {
  ok "FTP answers $1" "pc 'exec 3<>/dev/tcp/192.168.50.1/21; read -t 5 l <&3; [[ \$l == 220* ]]'"
  ok "NTP answers $1" "pc 'exec 3<>/dev/udp/192.168.50.1/123; { printf \"\\x23\"; head -c 47 /dev/zero; } | dd bs=48 iflag=fullblock >&3; [ \$(timeout 5 dd bs=99 count=1 <&3 2>/dev/null | wc -c) = 48 ]'"
  pc "echo '<11>vm: a message $1' > /dev/udp/192.168.50.1/514"; sleep 1.5
  ok "syslog keeps the message $1" "grep -q 'a message $1' /var/lib/sitebox/messages/*.txt"
}
services "with the app"
ok "the user can put files into the folder" "setpriv --reuid=1000 --clear-groups touch /var/lib/sitebox/files/hello.txt"
kill "$(cat /tmp/cz-app.pid)"; sleep 17
services "without the app"

# What a restart of the Zero does: the runtime folder is empty then.
systemctl stop sitebox.service
ok "the address is gone when it stops" "! ip -4 -o addr show dev cable0 | grep -q 192.168.50.1/24"
rm -rf /run/sitebox; systemctl start sitebox.service; sleep 4
ok "everything is off after a restart of the Zero" "! ss -lun | grep -qE ':(67|69|514) ' && ! ss -ltn | grep -q ':21 '"
ok "the settings and files are still there" "[ -f /var/lib/sitebox/files/hello.txt ]"
sleep 16
ok "with everything off it ends by itself" "[ \$(systemctl is-active sitebox.service) = inactive ]"
ok "the app can start it again" "systemctl is-active sitebox.socket"
log | tail -25
exit $bad
S
$CZ ssh "$(cat "$OUT/vm-steps.sh")" | tee "$OUT/vm-test.txt"
