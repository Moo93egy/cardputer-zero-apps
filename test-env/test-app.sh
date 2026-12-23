#!/usr/bin/env bash
# Lint + smoke-test one app folder in the VM.
#
#   test-env/test-app.sh podshelf                 newest podshelf/{dist,build}/*.deb
#   test-env/test-app.sh podshelf path/to/x.deb   a specific package
#
# Optional APP/smoke.json tunes the run:
#   {"wait": 15, "keys": ["down", "enter", "sleep:2", "type:hello", "esc"],
#    "user": "pi", "force_depends": false}
# Results (screenshots, app.log, report.json, lint.txt) go to
# test-env/results/<app>/. The 320x170 screenshots are store-ready.
set -uo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
APP=$(realpath "$1"); NAME=$(basename "$APP")
DEB=${2:-$(ls -t "$APP"/dist/*.deb "$APP"/build/*.deb 2>/dev/null | head -n1)}
[ -n "$DEB" ] || { echo "no .deb found for $NAME (build it first)" >&2; exit 1; }
OUT=${CZ_RESULTS:-$HERE/results}/$NAME
rm -rf "$OUT"; mkdir -p "$OUT"

echo "==> lint $NAME"
python3 "$HERE/lint.py" "$APP" "$DEB" | tee "$OUT/lint.txt"
lint_rc=${PIPESTATUS[0]}

echo "==> smoke $NAME"
after=""; [ -x "$APP/vm-test.sh" ] && after=$APP/vm-test.sh
args=()
if [ -f "$APP/smoke.json" ]; then
  mapfile -t args < <(python3 - "$APP/smoke.json" <<'PY'
import json, sys
c = json.load(open(sys.argv[1]))
if "wait" in c: print("--wait"); print(c["wait"])
if c.get("user"): print("--user"); print(c["user"])
if c.get("force_depends"): print("--force-depends")
if c.get("keys"):
    print("--keys")
    for k in c["keys"]: print(k)
PY
)
fi
python3 "$HERE/cz.py" smoke "$DEB" --out "$OUT" ${after:+--after "$after"} ${CZ_SMOKE_ARGS:-} "${args[@]}"
smoke_rc=$?
echo "lint: $([ $lint_rc = 0 ] && echo pass || echo FAIL)  smoke: $([ $smoke_rc = 0 ] && echo pass || echo FAIL)  -> $OUT"
[ $lint_rc = 0 ] && [ $smoke_rc = 0 ]
