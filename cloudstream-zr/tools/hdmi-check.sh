#!/bin/bash
# Collects what decides how a video looks and sounds on the HDMI monitor. Run it over ssh while a video plays there:
#   bash hdmi-check.sh
# Only reads. Addresses are cut out of the log, since video addresses hold the user name and password.
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
DRI=/sys/kernel/debug/dri

echo "== app"
dpkg-query -W cloudstream-zr
uname -r
grep -hE "player:|mpv/|HDMI" ~/.config/cloudstream-zr/cloudstream-zr.log | sed -E 's#[A-Za-z]+:/[^ ]+#URL#g; s#/(live|movie|series|timeshift)/[^ ]*#/URL#g' | tail -40

echo "== underruns and graphics memory, every 3 s"
for i in 1 2 3; do
  echo "underruns: $(sudo sh -c "cat $DRI/*/hvs_underrun 2>/dev/null" | sort -u | tr '\n' ' ') $(grep -E 'CmaTotal|CmaFree' /proc/meminfo | tr -s ' \n' ' ')"
  [ $i = 3 ] || sleep 3
done

echo "== screen"
sudo sh -c "cat $DRI/*/state 2>/dev/null" | grep -E 'crtc=(crtc|pixel)|crtc-pos|src-pos|format=|	size=|mode: "' | sort | uniq -c | sort -rn | head -30

echo "== kernel"
sudo dmesg | grep -iE 'underrun|GEM DMA|flip_done|hdmi|voltage|cma:' | sed -E 's/^\[[^]]*\] *//' | sort | uniq -c | sort -rn | head -15

echo "== sound"
cat /proc/asound/cards
if command -v pactl >/dev/null; then
  timeout 5 pactl info 2>&1 | grep -E 'Server Name|Default Sink|refused'
  timeout 5 pactl list short sinks 2>&1
  timeout 5 pactl list short sink-inputs 2>&1
  timeout 5 pactl list cards 2>&1 | grep -E 'Name:|Active Profile|output:.*available'
elif command -v wpctl >/dev/null; then
  timeout 5 wpctl status 2>&1 | sed -n '/Audio/,/Video/p'
else
  echo "no pactl or wpctl"
fi

echo "== load"
journalctl --user -b -u APPLaunch --no-pager -o cat 2>/dev/null | grep -iE 'corruption|out of memory|cannot allocate' | sort | uniq -c | tail -5
ps -eo pcpu,rss,comm --sort=-pcpu | head -6
