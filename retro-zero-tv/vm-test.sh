#!/usr/bin/env bash
# After the smoke test, in the same VM: menus and a game on a monitor (the VM's screen stands in for HDMI), played with a
# controller made by the kernel. The "game" is tests/testcore.cpp. Usage: vm-test.sh <results folder>
set -euo pipefail
cd "$(dirname "$0")"
OUT=$(realpath "$1"); CZ="python3 ../test-env/cz.py"
mkdir -p build
aarch64-linux-gnu-g++ -std=c++20 -O1 -static -o build/fakepad tests/fakepad.cpp
aarch64-linux-gnu-g++ -std=c++20 -O2 -shared -fPIC -static-libstdc++ -static-libgcc -Ibuild/upstream/vendor -o build/testcore.so tests/testcore.cpp
$CZ ssh 'kill $(cat /tmp/cz-app.pid) 2>/dev/null; mkdir -p /tmp/home/roms/nes /tmp/home/retrozero/cores; echo x > /tmp/home/roms/nes/Test.nes; cat > /tmp/fakepad; chmod +x /tmp/fakepad' < build/fakepad
$CZ ssh 'cat > /tmp/home/retrozero/cores/quicknes_libretro.so' < build/testcore.so
log() { $CZ ssh 'cat /tmp/tv.log' > "$OUT/monitor.log"; grep -v ALSA "$OUT/monitor.log" | tail -n 40; }
trap log ERR
pad() { $CZ ssh "/tmp/fakepad wait:5000 $* wait:500"; }
$CZ ssh 'cd /tmp; HOME=/tmp/home CP0_DEBUG_LOG=1 RETROZERO_FPS=1 RETROZERO_CONNECTOR=Virtual- nohup /usr/share/APPLaunch/bin/retro-zero-tv >/tmp/tv.log 2>&1 & echo $! >/tmp/cz-app.pid'
sleep 12; $CZ screenshot "$OUT/monitor-1-menu.png"
pad south wait:1500 down:200; $CZ screenshot "$OUT/monitor-2-games.png"
pad south wait:3000 south; sleep 12; $CZ screenshot "$OUT/monitor-3-game.png"
pad right:700; $CZ screenshot "$OUT/monitor-4-moved.png"
pad leave:1500; sleep 6; $CZ screenshot "$OUT/monitor-5-back.png"
$CZ ssh 'kill -0 $(cat /tmp/cz-app.pid) && kill $(cat /tmp/cz-app.pid)'
trap - ERR
log
grep -q 'tv: HDMI: .*direct' "$OUT/monitor.log"
grep -q 'runtime: starting emulation loop' "$OUT/monitor.log"
grep -q 'SHUTDOWN. === END' "$OUT/monitor.log"
