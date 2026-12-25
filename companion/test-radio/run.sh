#!/usr/bin/env bash
# Tests the installed service with the real BlueZ, NetworkManager, systemd, sudo and apt, and with
# simulated radios: the kernel's hci_vhci with a virtual phone (bumble), and mac80211_hwsim with a
# hostapd access point. Changes the machine a lot, so only for a throw-away Ubuntu (CI).
# Needs root, a user with uid 1000, and python3 with bumble. Usage: sudo test-radio/run.sh <log folder>
set -euo pipefail
LOGS=$(realpath -m "$1"); mkdir -p "$LOGS"
cd "$(dirname "$0")/.."
PY=${PYTHON:-python3}
cleanup() {
  local result=$?
  journalctl -u zerolink -u bluetooth -u NetworkManager --no-pager > "$LOGS/journal.txt" 2>&1 || true
  if [ $result != 0 ]; then
    for f in bridge.log hostapd.log adapter.txt; do echo "---- $f"; tail -n 40 "$LOGS/$f" || true; done
    journalctl -u zerolink -u bluetooth -u NetworkManager -u wpa_supplicant --no-pager -n 90 || true
  fi
  kill $(jobs -p) 2>/dev/null || true
}
trap cleanup EXIT

USERNAME=$(id -nu 1000)
echo "$USERNAME:radio-test" | chpasswd
usermod -aG sudo "$USERNAME"
rm -f /etc/sudoers.d/*"$USERNAME"*

echo "== access point"
modprobe mac80211_hwsim radios=2
modprobe hci_vhci
sleep 1
mapfile -t WLANS < <(for w in /sys/class/net/*/wireless; do basename "$(dirname "$w")"; done)
AP=${WLANS[1]}
printf '[keyfile]\nunmanaged-devices=except:interface-name:%s\n' "${WLANS[0]}" > /etc/NetworkManager/conf.d/99-test.conf
rm -f /usr/lib/NetworkManager/conf.d/10-globally-managed-devices.conf
systemctl restart NetworkManager
ip netns add ap
iw phy "$(cat "/sys/class/net/$AP/phy80211/name")" set netns name ap
ip netns exec ap ip addr add 10.77.0.1/24 dev "$AP"
ip netns exec ap ip link set "$AP" up
cat > /tmp/hostapd.conf <<EOF
interface=$AP
ssid=Radio test
hw_mode=g
channel=1
wpa=2
wpa_key_mgmt=WPA-PSK
rsn_pairwise=CCMP
wpa_passphrase=correct horse
EOF
ip netns exec ap hostapd /tmp/hostapd.conf > "$LOGS/hostapd.log" 2>&1 &
ip netns exec ap dnsmasq -d -C /dev/null -i "$AP" --bind-interfaces -p 0 --dhcp-range=10.77.0.10,10.77.0.50 > "$LOGS/dnsmasq.log" 2>&1 &

echo "== service"
mkdir -p /etc/systemd/system/zerolink.service.d
printf '[Service]\nEnvironment=ZEROLINK_INSTALL_LIMIT=20s\n' > /etc/systemd/system/zerolink.service.d/test.conf
apt-get install -y -qq ./dist/zerolink_*_amd64.deb
rm -f /var/log/apt/history.log
ZL=/usr/share/APPLaunch/bin/zerolink
sleep 2
systemctl is-active zerolink
LINK=$(sudo -u "$USERNAME" $ZL link -dir /var/lib/zerolink)
ID=$(sed -E 's/.*[?&]i=([0-9a-f]+).*/\1/' <<< "$LINK")

echo "== bluetooth"
$PY test-radio/bridge.py "$(tail -c 9 <<< "$ID")" > "$LOGS/bridge.log" 2>&1 &
for _ in $(seq 20); do grep -q ready "$LOGS/bridge.log" && break; sleep 0.5; done
systemctl start bluetooth
sleep 4
bluetoothctl show | tee "$LOGS/adapter.txt" | grep -E "Powered|UUID.*7a65|ActiveInstances"

echo "== a package to install"
mkdir -p /tmp/hello/DEBIAN /tmp/hello/usr/share/APPLaunch/applications
printf 'Package: zl-hello\nVersion: 1.0\nArchitecture: all\nMaintainer: test <test@example.com>\nDescription: test\n' > /tmp/hello/DEBIAN/control
printf '[Desktop Entry]\nType=Application\nName=Hello\nExec=/bin/true\n' > /tmp/hello/usr/share/APPLaunch/applications/zl-hello.desktop
dpkg-deb --build /tmp/hello /tmp/zl-hello.deb
# One whose installer never ends, and the short limit that the service gives it here.
mkdir -p /tmp/hang/DEBIAN
printf 'Package: zl-hang\nVersion: 1.0\nArchitecture: all\nMaintainer: test <test@example.com>\nDescription: test\n' > /tmp/hang/DEBIAN/control
printf '#!/bin/sh\nsleep infinity\n' > /tmp/hang/DEBIAN/postinst
chmod 755 /tmp/hang/DEBIAN/postinst
dpkg-deb --build /tmp/hang /tmp/zl-hang.deb
# One that could only be installed by removing zl-hello.
mkdir -p /tmp/rival/DEBIAN
printf 'Package: zl-rival\nVersion: 1.0\nArchitecture: all\nConflicts: zl-hello\nReplaces: zl-hello\nMaintainer: test <test@example.com>\nDescription: test\n' > /tmp/rival/DEBIAN/control
dpkg-deb --build /tmp/rival /tmp/zl-rival.deb
chmod 644 /tmp/zl-hello.deb /tmp/zl-hang.deb /tmp/zl-rival.deb

echo "== phone"
ZEROLINK_RADIO="$LINK" ./dist/radio.test -test.run TestRadio -test.v
! dpkg -s zl-hang 2>/dev/null | grep -q "^Status"
test -z "$(dpkg --audit)"
test ! -e /var/log/apt/history.log # these packages need nothing else, so apt must not have run
dpkg -s zl-hello | grep -q "ok installed"
! dpkg -s zl-rival 2>/dev/null | grep -q "ok installed"

WEB=$(sudo -u "$USERNAME" $ZL link web)
$PY -c 'import sys, urllib.request; assert b"screens.js" in urllib.request.urlopen(sys.argv[1].split("#")[0]).read()' "$WEB"
journalctl --no-pager | grep "COMMAND=.*nmcli device wifi rescan" # -q would break the pipe
echo "== close and open"
SCREEN() { sudo -u "$USERNAME" $ZL "$1"; }
bluetoothctl show | grep Powered
SCREEN close
for _ in $(seq 20); do [ "$(systemctl is-active zerolink)" = inactive ] && break; sleep 0.5; done
test "$(systemctl is-active zerolink)" = inactive
systemctl start zerolink # as at the next boot: it must end by itself
sleep 2
test "$(systemctl is-active zerolink)" = inactive
apt-get install -y -qq --reinstall ./dist/zerolink_*_amd64.deb # an update keeps it closed and the phones paired
sleep 2
test "$(systemctl is-active zerolink)" = inactive
! sudo -u nobody $ZL link # only the device's user may wake it
test "$(systemctl is-active zerolink)" = inactive
SCREEN open
test "$(systemctl is-active zerolink)" = active
grep -q "Virtual phone" /var/lib/zerolink/*.json
systemctl restart zerolink
sleep 2
test "$(systemctl is-active zerolink)" = active

echo "== remove"
apt-get remove -y -qq zerolink
test ! -e /var/lib/zerolink || { ls -la /var/lib/zerolink; exit 1; }
test ! -e /run/zerolink.sock
echo "PASS"
