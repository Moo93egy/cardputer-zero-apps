#!/bin/bash
# Signs in to a pretend captive portal over a virtual cable, with the real network code, the simulator and
# Chromium. The "Zero" side has Tailscale's name server in /etc/resolv.conf, which never answers there.
# Needs root (network namespaces), openssl, python3 and Chromium. Usage: sudo tools/portal-lab.sh [build-dir] [out-dir] [form cert cisco script dead]
# Several can run at the same time.
set -u
cd "$(dirname "$0")/.."
BUILD="$(realpath "${1:-build/sim}")"; OUT="${2:-/tmp/portal-lab}"; MODES="${*:3}"; MODES="${MODES:-form cert cisco script dead}"
mkdir -p "$OUT"; OUT="$(realpath "$OUT")"
W="$(mktemp -d)"; P=; FAILED=0
Z=ppz$$; G=ppg$$
cleanup() { [ -n "$P" ] && kill "$P" 2>/dev/null; ip netns del $Z 2>/dev/null; ip netns del $G 2>/dev/null; rm -rf "$W" "/etc/netns/$Z"; }
trap cleanup EXIT
ip netns add $Z; ip netns add $G
ip link add wlan0 netns $Z type veth peer name up0 netns $G
ip -n $Z addr add 10.77.0.20/24 dev wlan0; ip -n $G addr add 10.77.0.1/24 dev up0; ip -n $G addr add 10.77.0.2/24 dev up0
for n in $Z $G; do ip -n $n link set lo up; done
ip -n $Z link set wlan0 up; ip -n $G link set up0 up; ip -n $Z route add default via 10.77.0.1
mkdir -p /etc/netns/$Z; echo "nameserver 100.100.100.100" > /etc/netns/$Z/resolv.conf
openssl req -x509 -newkey rsa:2048 -nodes -keyout "$W/key.pem" -out "$W/cert.pem" -days 30 -subj /CN=ctl.lab 2>/dev/null
mkdir "$W/bin"
cat > "$W/bin/nmcli" <<'N'
#!/bin/sh
case "$*" in
  *"wifi list"*) echo "yes:Lab Works:80:" ;;
  *"device show"*) printf 'GENERAL.HWADDR:02:00:00:00:00:01\nIP4.ADDRESS[1]:10.77.0.20/24\nIP4.GATEWAY:10.77.0.1\nIP4.DNS[1]:10.77.0.1\n' ;;
  *DEVICE,TYPE*) echo "wlan0:wifi:connected:Lab Works" ;;
esac
N
chmod +x "$W/bin/nmcli"

run() {  # run <mode> <name>  (keys on stdin)
  local home="$W/home-$2"
  mkdir -p "$home"; cat > "$W/script"
  ip netns exec $G python3 tools/lab-portal.py 10.77.0.1 10.77.0.2 "$W/cert.pem" "$W/key.pem" "$1" > "$W/portal.log" 2>&1 & P=$!
  for _ in $(seq 50); do grep -q ready "$W/portal.log" && break; sleep 0.1; done
  # What an ordinary program gets on the way from the page to the controller.
  ip netns exec $Z timeout 4 curl -s -o /dev/null http://ctl.lab/ && { echo "FAIL $2: the lab does not reproduce the standstill"; FAILED=1; }
  PATH="$W/bin:$PATH" PORTALPASS_HOME="$home" PORTALPASS_HEADLESS=1 PORTALPASS_SCRIPT="$W/script" PORTALPASS_SHOT_DIR="$OUT" \
    ip netns exec $Z timeout 90 "$BUILD/portalpass" > "$OUT/$2.log" 2>&1 || { echo "FAIL $2: the app ended with $?"; FAILED=1; }
  kill $P; wait $P 2>/dev/null; P=
  grep -m1 -E "ERROR: AddressSanitizer|runtime error" "$OUT/$2.log" && FAILED=1
  cat "$home"/reports/report-*.txt > "$OUT/$2.txt" 2>/dev/null
  cp "$home/config.json" "$OUT/$2.json" 2>/dev/null
  [ -e "$home/browser" ] && { echo "FAIL $2: the browser profile was left behind"; FAILED=1; }
  grep -qE '4711|worker|8f14e45f|1234567890abcdef' "$OUT/$2.txt" && { echo "FAIL $2: a secret is in the report"; FAILED=1; }
}
expect() { grep -q "$2" "$OUT/$1.txt" && echo "ok   $1: $2" || { echo "FAIL $1: no '$2'"; FAILED=1; }; }

form() {
run form form <<'K'
idle
wait 300
shot form-1
type worker
key down
type 1111
key down
key down
key enter
idle
wait 300
shot form-2
key up
key up
key bs
key bs
key bs
key bs
type 4711
key down
key down
key enter
idle
wait 300
shot form-3
quit
K
expect form "RESULT: online (after signing in)"
expect form "Tailscale cannot find ctl.lab"
expect form "id<4> token<32>"
expect form "POST http://ctl.lab/login"
}

cert() {
run cert cert <<'K'
idle
wait 300
type worker
key down
type 4711
key down
key down
key down
key enter
idle
wait 300
shot cert-1
key enter
wait 200
shot cert-2
key enter
idle
wait 300
key enter
idle
wait 300
shot cert-3
quit
K
expect cert "is not trusted"
expect cert "RESULT: online (after signing in)"
}

# The terms are not ticked at first, then the ID is wrong once.
cisco() {
run cisco cisco <<'K'
idle
wait 300
shot cisco-1
type worker
key down
type 1111
key down
key down
key down
key enter
wait 300
shot cisco-2
key enter
key down
key down
key enter
idle
wait 300
shot cisco-3
key up
key up
key up
key bs
key bs
key bs
key bs
type 4711
key down
key down
key down
key enter
idle
wait 500
shot cisco-4
quit
K
expect cisco "Cisco controller form"
expect cisco "RESULT: online (after signing in)"
}

# The page is opened in Chromium, filled in from the menu, and its own button is pressed.
in_browser() {
run "$1" "$1" <<K
idle
wait 300
type b
wait 5000
shot $1-1
key esc
wait 200
key down
key enter
wait 200
type worker
key down
type 4711
key down
key down
key enter
wait 1200
key tab
wait 300
key enter
wait 1500
shot $1-2
wait 8000
shot $1-3
key esc
wait 200
key up
key enter
idle
wait 500
shot $1-4
quit
K
expect "$1" "fields: id user"
}
script() { in_browser script; }
dead() { in_browser dead; expect dead "connection to gone.lab:81 FAILED: refuses"; }

for m in $MODES; do
  case "$m" in
    form|cert|cisco) $m ;;
    script|dead) if [ -n "${PORTALPASS_CHROMIUM:-}" ] || command -v chromium >/dev/null; then $m; else echo "skip $m: no Chromium"; fi ;;
  esac
done
pgrep -f "user-data-dir=$W" >/dev/null && { echo "FAIL: Chromium still runs"; FAILED=1; }
[ $FAILED = 0 ] && echo "portal lab: all good, pictures in $OUT"
exit $FAILED
