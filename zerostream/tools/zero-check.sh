#!/bin/bash
# Checks ZeroStream on a real Zero with a monitor, without sound (volume 0) and without installing it: the package next to
# this script is unpacked here, and settings go into this folder. Our apps closed, the Zero idle, over ssh, one step per call:
#   bash zero-check.sh menu|film|playlist|again|extension|javafilms|java|stop
# menu       the monitor is black while the menus are open
# film       a film of the built-in source, back to the menus (monitor black), and again
# playlist   hls/film.m3u8 (720p) from a small web server on the Zero that sends the playlist without a length
# again      hls/film.m3u8 fifteen times in one run: the player's memory must stay level and later starts must not get slower
# extension  adds the example repository of the CloudStream project the way a phone does, installs its Internet Archive
#            extension and plays Big Buck Bunny (free licence): Java runs while browsing, not during the film, and again after it
# javafilms  after "extension": the same film six times, each time right after Java has found its links
# java       after "extension": how long Java takes to start, with the decoder's memory reserved (monitor) and without (small screen)
# stop       the player hangs, then Esc is held: the app must be gone 3 s later
# Everything also goes to result.txt, trace.txt (memory every 2 s) and kernel.txt, at once.
cd "$(dirname "$0")" || exit 1
D=$PWD
if [ -z "$APP" ]; then
  [ -d app ] || dpkg-deb -x "$(ls zerostream_*_arm64.deb | sort -V | tail -1)" app
  APP=$D/app/usr/share/APPLaunch/bin/zerostream
  export ZEROSTREAM_ASSETS=$D/app/usr/share/zerostream ZEROSTREAM_RUNTIME=$D/app/usr/share/zerostream/runtime
fi
export XDG_RUNTIME_DIR=${XDG_RUNTIME_DIR:-/run/user/$(id -u)} ZEROSTREAM_PHONE_CODE=check2
[ -n "$WAYLAND_DISPLAY" ] || WAYLAND_DISPLAY=$(cd "$XDG_RUNTIME_DIR" && ls -d wayland-? 2>/dev/null | tail -1)
export WAYLAND_DISPLAY
REPO=https://raw.githubusercontent.com/recloudstream/extensions/master/repo.json

exec > >(while IFS= read -r l; do echo "$l"; echo "$l" >> "$D/result.txt"; sync -d "$D/result.txt"; done) 2>&1
echo "== step $* at $(date '+%F %T')"
dmesg -WT > kernel.txt 2>/dev/null & K=$!
sleep 0.3; kill -0 $K 2>/dev/null || { journalctl -kf -n 0 > kernel.txt 2>/dev/null & K=$!; }
# Stops ZeroStream when hardly any memory is left, before the whole Zero stands still. Java alone may take it below 20 MB.
( low=0; while sleep 2; do
    a=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo); echo "$(date +%T) $* avail $a MB, $(awk '/CmaFree/{print int($2/1024)}' /proc/meminfo) MB cma, java $(pgrep -c -x java), load $(cut -d' ' -f1 /proc/loadavg)" >> trace.txt
    sync -d trace.txt kernel.txt
    [ "$a" -lt 12 ] && low=$((low + 1)) || low=0
    [ $low -ge 4 ] && { echo "$(date +%T) MEMORY LOW, stopping ZeroStream" | tee -a trace.txt; pkill -KILL -f "$APP"; low=0; }
  done ) & T=$!
trap 'kill $K $T 2>/dev/null; sync -d "$D"/*.txt; sleep 0.5' EXIT

mem() { awk '/CmaFree/{c=$2}/MemAvailable/{m=$2}/SwapFree/{f=$2}/SwapTotal/{t=$2}END{printf "CmaFree %d MB, MemAvailable %d MB, swap used %d MB",c/1024,m/1024,(t-f)/1024}' /proc/meminfo; }
players() { pgrep -f "zerostream-player --player"; }
# How bright the monitor is (0 is black, a desktop is not), and what our programs use. Not the picture during a film: taking
# it holds up the desktop.
look() {
  local bright="not looked at"
  [[ $1 = film* ]] || ! command -v grim > /dev/null || bright=$(timeout 10 grim -s 0.1 -t ppm - | python3 -c 'import sys; d = sys.stdin.buffer.read()[15:]; print("brightest %d, mean %d" % (max(d), sum(d) / len(d)) if d else "no picture")')
  echo "  $1: monitor $bright; Java $(pgrep -c -x java); $(mem)"
  local p
  for p in $(players; pgrep -x zerostream; pgrep -x java; pgrep -x labwc); do
    echo "    $(cat /proc/$p/comm 2>/dev/null) cpu ticks $(awk '{print $14+$15}' /proc/$p/stat 2>/dev/null), $(awk '/^Pss:/{m=$2}/^SwapPss:/{s=$2}END{print int(m/1024) "+" int(s/1024)}' /proc/$p/smaps_rollup 2>/dev/null) MB (memory+swap)"
  done
}
# Waits until the log has this text that many times and then some seconds more; not longer than 2 minutes.
seen() {
  local i
  for i in $(seq 240); do
    [ "$(grep -c "$1" "$ZEROSTREAM_HOME/zerostream.log" 2>/dev/null)" -ge "$2" ] 2>/dev/null && { sleep "$3"; return; }
    kill -0 "$4" 2>/dev/null || return
    sleep 0.5
  done
  echo "  WRONG: \"$1\" is not $2 times in the log"
}
# name, script, when to look at the monitor: "text in the log|how many times|seconds later:label".
# The label "phone" adds the repository instead, "hang" stops the player.
check() {
  local name=$1 script=$2 l; shift 2
  export ZEROSTREAM_HOME=$D/$name ZEROSTREAM_SHOT_DIR=$D/$name
  if [ -n "$KEEP" ]; then rm -f "$D/$name/zerostream.log"
  else rm -rf "${D:?}/$name"; mkdir -p "$D/$name"; echo '{"volume":0}' > "$D/$name/config.json"; fi
  printf '%s\n' "$script" | tr ',' '\n' > "$D/$name/script"
  echo "== $name; before: $(mem)"
  ZEROSTREAM_SCRIPT=$D/$name/script WAYLAND_DEBUG=client "$APP" 2>&1 | awk '/presentation_feedback.*presented/{p++} /presentation_feedback.*discarded/{d++} END{if(p)print "  pictures shown by the desktop: "p", discarded "d+0}' &
  local job=$! began=$SECONDS text count later
  for l in "$@"; do
    IFS='|' read -r text count later <<< "${l%:*}"
    seen "$text" "$count" "$later" $job
    kill -0 $job 2>/dev/null || [ "$text" = quitting ] || { echo "  ended before \"${l##*:}\""; break; }
    if [ "${l##*:}" = phone ]; then
      curl -s --noproxy '*' -X POST --data-raw "$REPO" http://127.0.0.1:8639/check2/add; echo "  sent the repository"
    elif [ "${l##*:}" = hang ]; then
      kill -STOP $(players); echo "  the player hangs from now on"
    else
      look "${l##*:} ($((SECONDS - began)) s)"
    fi
  done
  wait $job
  grep -v 'audio device' "$D/$name/zerostream.log" | sed -E 's#https?://[^ ]+#URL#g' | cut -c1-170 | sed 's/^/  /'
  sleep 3; echo "  after: $(mem)"
  [ -n "$(players)" ] && echo "  WRONG: a player is still there"
  pgrep -x java > /dev/null && echo "  WRONG: Java is still there"
}

# Stands in for the Internet Archive, with one film: hls/film.m3u8. The playlist comes without a length, as from many servers.
serve() {
  [ "$1" = no ] && { unset ZEROSTREAM_ARCHIVE; kill $server; return; }
  cat > server.py <<'P'
import http.server, json, os, sys
class H(http.server.BaseHTTPRequestHandler):
    def do_GET(s):
        name = os.path.basename(s.path.split("?")[0])
        if s.path.startswith("/advancedsearch"): b = json.dumps({"response": {"docs": [{"identifier": "film", "title": "Playlist", "year": 2025}]}}).encode()
        elif s.path.startswith("/metadata"): b = json.dumps({"metadata": {"title": "Playlist"}, "files": [{"name": "film.mp4", "height": "720"}]}).encode()
        else:
            try: b = open(os.path.join(sys.argv[1], "film.m3u8" if name == "film.mp4" else name), "rb").read()
            except OSError: return s.send_error(404)
        playlist = b[:7] == b"#EXTM3U"
        print(name, flush=True)
        s.send_response(200)
        s.send_header("Content-Type", "application/vnd.apple.mpegurl" if playlist else "video/mp2t")
        if not playlist: s.send_header("Content-Length", str(len(b)))
        s.end_headers()
        try: s.wfile.write(b)
        except OSError: pass
    def log_message(s, *a): pass
http.server.ThreadingHTTPServer(("127.0.0.1", 8123), H).serve_forever()
P
  python3 server.py hls > server.log & server=$!
  curl -s -o /dev/null --noproxy '*' --retry 20 --retry-delay 1 --retry-connrefused http://127.0.0.1:8123/ready
  export ZEROSTREAM_ARCHIVE=http://127.0.0.1:8123
}

START="wait 1500,idle,wait 1000"
for what in "${@:-menu}"; do for w in $what; do
  case $w in
  menu) check menu "$START,wait 5000,key right,wait 500,type 5,wait 6000,shot menu,quit" "script:|1|1:start" "script:|1|4:home" "script:|1|3:settings" ;;
  film) check film "$START,key right,wait 200,key right,wait 200,key enter,wait 500,idle,wait 1000,key enter,wait 45000,shot film,key right,wait 6000,key esc,wait 200,key esc,wait 8000,key enter,wait 500,idle,wait 500,key enter,wait 25000,quit" \
          "player: playing|1|3:film" "player: playing|1|30:film" "player: stopped at|1|4:menus after the film" "playing link|2|15:film, again" ;;
  playlist)
    serve
    check playlist "$START,key enter,wait 500,idle,wait 500,key enter,wait 30000,shot playlist,quit" "player: playing|1|3:film" "player: playing|1|20:film"
    serve no
    echo "  playlist asked for $(grep -c film.mp4 server.log) times (a handful is right, hundreds are wrong)" ;;
  again)
    serve
    check again "$START,key enter,wait 500,idle,wait 500$(for i in $(seq 15); do printf ',key enter,wait 12000,key esc,wait 2500'; done),quit" \
      $(for i in $(seq 15); do echo "player:.stopped.at|$i|1:film,after-$i"; done)
    serve no
    log=$D/again/zerostream.log
    echo "  RESULT: $(grep -c 'player: playing after' "$log") of 15 starts, $(grep -cE 'decoder hangs|does not stop|unexpectedly|hardware decoder failed' "$log") hangs or failures" ;;
  extension)
    # The phone page, the extension from the repository's list, the extension as the source, a search, a film, the menus.
    check extension "$START,type 4,wait 300,key down,key enter,wait 20000,shot phone,key esc,wait 500,key down,key enter,wait 500,idle,wait 500,key down,key enter,wait 300,key enter,wait 1000,idle,wait 1000,shot installed,key esc,wait 200,type 1,wait 300,type s,wait 300,key down,key enter,wait 500,idle,wait 2000,shot source,type 2,wait 300,type BigBuckBunny_124,key enter,wait 1000,idle,wait 2000,key down,key right,wait 300,shot found,key enter,wait 500,idle,wait 1000,key enter,wait 45000,shot playing,key esc,wait 300,key esc,wait 300,key esc,wait 300,type 1,wait 300,type r,wait 1000,idle,wait 10000,shot again,quit" \
      "phone page: open|1|5:phone" "phone page: open|1|15:phone page" "extensions: started|1|3:browsing, Java should be 1" "playing link|1|15:film, Java should be 0" "extensions: started|2|3:menus after the film, Java should be 1" ;;
  javafilms)
    KEEP=1 check extension "$START,type 2,wait 300,type BigBuckBunny_124,key enter,wait 1000,idle,wait 2000,key down,key right,wait 300,key enter,wait 500,idle,wait 1000$(for i in 1 2 3 4 5 6; do printf ',key enter,wait 500,idle,wait 15000,key esc,wait 1500'; done),quit" "playing link|1|10:film"
    log=$D/extension/zerostream.log
    echo "  RESULT: $(grep -c 'player: playing after' "$log") starts, $(grep -cE 'decoder hangs|does not stop|unexpectedly|hardware decoder failed' "$log") hangs or failures, $(grep -c 'none was kept' "$log") times the memory was not kept" ;;
  java)
    for out in hdmi lcd hdmi lcd; do ZEROSTREAM_OUTPUT=$out KEEP=1 check extension "$START,wait 6000,quit" "extensions: started|1|2:menus on $out"; done ;;
  stop)
    serve
    check stop "$START,key enter,wait 500,idle,wait 500,key enter,wait 16000,hold esc 6000,wait 60000,quit" "player: playing|1|5:hang" "quitting|1|2:after Esc was held"
    serve no ;;
  *) echo "unknown: $w" ;;
  esac
done; done
echo "  kernel about graphics memory: $(grep -cE 'cma_alloc.*failed|dma alloc.*failed' kernel.txt), out of memory: $(grep -ciE 'out of memory|oom-kill' kernel.txt)"
echo "== end"
