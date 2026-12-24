#!/usr/bin/env bash
# After the smoke test, in the same VM: the picture straight on a monitor (the VM's screen stands in for HDMI) and a game
# controller made by the kernel. Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
$CZ ssh 'for f in /usr/bin/labwc-pi /usr/bin/startlabwc /etc/xdg/labwc/environment /etc/xdg/labwc/autostart /etc/asound.conf; do [ -f $f ] && echo "== $f" && cat $f; done
  echo "== packages"; dpkg-query -W -f "\${Package} \${Version}\n" 2>/dev/null | grep -E "^(labwc|libwlroots|pipewire|wireplumber|pulseaudio|libpulse0|libpulse-mainloop|libasound2|lightdm|rpd|raspberrypi-ui|libgl1-mesa-dri|bluez|joystick|xpad)" 
  echo "== drivers"; find /lib/modules -name "xpad*" -o -name "hid-playstation*" -o -name "hid-nintendo*" -o -name "hid-sony*" -o -name uhid.ko\* | sort | head -20
  echo "== screens"; ls /dev/dri /sys/class/drm; true' > "$OUT/system.txt" 2>&1 || true
aarch64-linux-gnu-g++ -std=c++20 -O1 -static -o build-arm64/fakepad tests/fakepad.cpp
$CZ ssh 'kill $(cat /tmp/cz-app.pid) 2>/dev/null; cat > /tmp/fakepad; chmod +x /tmp/fakepad' < build-arm64/fakepad
$CZ ssh 'nohup /tmp/fakepad wait:26000 south wait:14000 down south south south wait:9000 right:2500 sprint:1500 west wait:15000 start wait:60000 >/tmp/pad.log 2>&1 &
  sleep 1; rm -rf /tmp/cfg; : > /tmp/lcd; XDG_CONFIG_HOME=/tmp/cfg ZEROKICK_FPS=1 ZEROKICK_FB=/tmp/lcd ZEROKICK_CONNECTOR=Virtual- nohup /usr/share/APPLaunch/bin/zerokick >/tmp/tv.log 2>&1 & echo $! >/tmp/cz-app.pid'
trap '$CZ ssh "cat /tmp/tv.log /tmp/pad.log" > "$OUT/monitor.log"; tail -n 20 "$OUT/monitor.log"' ERR
sleep 20; $CZ screenshot "$OUT/monitor-1-title.png"
sleep 14; $CZ screenshot "$OUT/monitor-2-team.png"
sleep 16; $CZ screenshot "$OUT/monitor-3-match.png"
sleep 9; $CZ screenshot "$OUT/monitor-4-match.png"
sleep 14; $CZ screenshot "$OUT/monitor-5-pause.png"
$CZ ssh 'grep -A8 "Test controller" /proc/bus/input/devices; cat /tmp/tv.log /tmp/pad.log; kill -0 $(cat /tmp/cz-app.pid)' | tee "$OUT/monitor.log"
$CZ ssh 'kill $(cat /tmp/cz-app.pid); sleep 2'
$CZ screenshot "$OUT/monitor-6-after.png"

# Two players with two controllers of the same kind: joining, choosing teams, playing, and one of them unplugged
$CZ ssh 'nohup /tmp/fakepad wait:24000 down down south wait:12700 south wait:5600 south wait:11600 down south wait:3000 right:15000 wait:30000 >/tmp/pad.log 2>&1 &
  nohup /tmp/fakepad wait:32000 south wait:17600 south wait:10000 left:15000 wait:3000 >/tmp/pad2.log 2>&1 &
  sleep 1; XDG_CONFIG_HOME=/tmp/cfg ZEROKICK_FPS=1 ZEROKICK_FB=/tmp/lcd ZEROKICK_CONNECTOR=Virtual- nohup /usr/share/APPLaunch/bin/zerokick >/tmp/tv2.log 2>&1 & echo $! >/tmp/cz-app.pid'
sleep 34; $CZ screenshot "$OUT/two-1-join.png"
sleep 11; $CZ screenshot "$OUT/two-2-team.png"
sleep 22; $CZ screenshot "$OUT/two-3-match.png"
sleep 20; $CZ screenshot "$OUT/two-4-lost.png"
$CZ ssh 'cat /tmp/tv2.log /tmp/pad.log /tmp/pad2.log; kill -0 $(cat /tmp/cz-app.pid) && kill $(cat /tmp/cz-app.pid)' | tee "$OUT/two.log"
grep -q "HDMI: .*direct" "$OUT/monitor.log"
