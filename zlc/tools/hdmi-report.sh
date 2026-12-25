#!/bin/bash
# Compares how ZLC, CloudStream ZR and IPTV SmartZeros got on with the HDMI monitor, from their logs and the system's state:
#   bash hdmi-report.sh
# Only reads (sudo: kernel messages, and which program holds the screen or the sound). Names and addresses of what was
# played are cut out.
export XDG_RUNTIME_DIR="${XDG_RUNTIME_DIR:-/run/user/$(id -u)}"
APPS="zlc cloudstream-zr smartzeros"

clean() {
  sed -E 's#[A-Za-z][A-Za-z0-9+]*://[^ ]+#URL#g; s#^([0-9:]+ I playing ).*#\1(name cut)#; s#"[^"]*"#"(cut)"#g; s#(/home|/media|/mnt)/[^:]*#PATH#g' | cut -c1-190
}

echo "== system"
date '+%F %T'; uptime -p; uname -r
dpkg-query -W -f '${Package} ${Version} ${Status}\n' zlc cloudstream-zr iptv-smartzeros labwc wlroots libmpv2 mesa-vulkan-drivers libgl1-mesa-dri pipewire wireplumber 2>/dev/null | sed 's/ install ok installed//'

echo "== monitor and desktop"
for c in /sys/class/drm/card*-*; do echo "${c##*/}: $(cat "$c/status") $(cat "$c/enabled" 2>/dev/null) $(head -n1 "$c/modes")"; done
ls -l "$XDG_RUNTIME_DIR" 2>/dev/null | grep -E 'wayland-|pipewire|pulse' | awk '{print $1, $3, $NF}'
echo "user $(id -un), sessions:"; loginctl list-sessions --no-legend 2>/dev/null | head -5

echo "== programs now"
ps -eo pid,ppid,user,stat,etime,rss,comm --sort=start_time | grep -E 'PID|zlc|cloudstream-zr|smartzeros|finch|soccer|zerokick|podshelf|java|APPLaunch|labwc|wayfire|weston|sway|Xwayland|mpv|vlc|pipewire|wireplumber|lightdm|greetd'
echo "who holds the screen and the sound:"
sudo fuser -v /dev/dri/* /dev/snd/* 2>&1 | tail -n +2 | tr -s ' ' | head -30

echo "== memory"
free -m | head -3
grep -E 'CmaTotal|CmaFree' /proc/meminfo

for a in $APPS; do
  dir=$HOME/.config/$a; log=$dir/$a.log
  echo "== $a"
  [ -f "$log" ] || { echo "no log, never started here"; continue; }
  grep -ohE '"(output|hdmi_sound|processor_only)": ?[a-z0-9]+' "$dir"/*.json 2>/dev/null | sort -u | tr '\n' ' '; echo
  echo "log from $(date -r "$log" '+%F %T'), lines about the monitor:"
  grep -aE ' starting,| quitting| bye|playing |player:|HDMI|monitor| [WE] |crash|signal' "$log" | grep -avE 'audio device alsa/' | clean | tail -n 45
done

echo "== kernel"
sudo dmesg | grep -v 'ommand line:' | grep -iE 'GEM DMA|cma:|flip_done|underrun|hdmi|oom|killed process|segfault|voltage' | sed -E 's/^\[[^]]*\] *//' | sort | uniq -c | sort -rn | head -15

echo "== sound"
cat /proc/asound/cards
if command -v wpctl >/dev/null; then timeout 5 wpctl status 2>&1 | sed -n '/^Audio/,/^Video/p' | head -30; fi

echo "== launcher"
journalctl --user -b -u APPLaunch --no-pager -o cat 2>/dev/null | grep -iE 'zlc|cloudstream-zr|smartzeros|corruption|out of memory|signal|exit' | clean | tail -n 15
echo "== end"
