#!/bin/sh
# Takes the screenshots for the store and the README in the simulator. Usage: tools/screenshots.sh [build-dir]
# Needs ffmpeg and Python's Pillow. 06-hdmi needs weston, which stands in for the desktop on the monitor.
set -eu
cd "$(dirname "$0")/.."
BUILD="$(realpath "${1:-build}")"
OUT="$PWD/screenshots"
D="${ZLC_DEMO_MEDIA:-$(mktemp -d)}"
[ -d "$D/sd" ] || sh tools/demo-media.sh "$D"
mkdir -p "$OUT"
export ZLC_HEADLESS=1 ZLC_AO=null ZLC_MEDIA="$D/sd" ZLC_DRIVES="$D/port" ZLC_SHOT_DIR="$OUT"
ZLC_HOME="$(mktemp -d)" ZLC_OUTPUT=lcd ZLC_SCRIPT=tools/tour.script timeout 100 "$BUILD/zlc"
if command -v weston > /dev/null; then
  W="$(mktemp -d)"; mkdir -p "$W/drm/card0-HDMI-A-1"
  echo connected > "$W/drm/card0-HDMI-A-1/status"; echo 1920x1080 > "$W/drm/card0-HDMI-A-1/modes"
  XDG_RUNTIME_DIR="$W" weston --backend=headless --renderer=gl --width=1920 --height=1080 --socket=wayland-0 --idle-time=0 > /dev/null 2>&1 &
  sleep 2
  printf 'wait 2200\nshot 06-hdmi\nquit\n' > "$W/hdmi.script"
  ZLC_HOME="$W/home" ZLC_OUTPUT=hdmi ZLC_RUNTIME_DIR="$W" ZLC_DRM_DIR="$W/drm" ZLC_SCRIPT="$W/hdmi.script" timeout 60 "$BUILD/zlc" "$D/sd/Videos/The Night Ferry (2024).mkv" || true
  kill $!
fi
python3 tools/montage.py "$OUT"
rm -f "${OUT:?}"/*.ppm "${OUT:?}/sheet.png"
