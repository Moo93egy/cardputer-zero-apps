#!/usr/bin/env bash
# Submit apps to the Cardputer Zero store with czdev (CardputerZero/AppBuilder).
#
#   store/publish-all.sh              # every app that is in the store or meant for it
#   store/publish-all.sh podshelf     # only some (folder names)
#   DRY_RUN=1 store/publish-all.sh    # lint only, nothing uploaded
#
# Runs on Linux, macOS, WSL or the Cardputer itself (needs git, python3,
# dpkg-deb). The first run asks you to sign in to GitHub (czdev login, device
# code). czdev forks CardputerZero/packages to your account, uploads each .deb
# to a release in that fork and opens one PR per app. First releases wait for
# a maintainer: post a short real-device video as a comment on each PR.
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
AB="${CZDEV_HOME:-$HOME/.cache/cz-appbuilder}"

# Every app folder with the newest .deb of its package in dist/, as folder:file.
# ZeroLink (companion/) and ZeroNod (zeronod/) are not in the store, so they are only used when you name them.
APPS=()
for json in "$ROOT"/*/app-builder.json; do
  d=$(basename "$(dirname "$json")")
  if [[ " companion zeronod " == *" $d "* && " $* " != *" $d "* ]]; then continue; fi
  pkg=$(python3 -c 'import json,sys;print(json.load(open(sys.argv[1]))["package_name"])' "$json")
  best="" bestver=""
  for f in "$ROOT"/dist/*.deb; do
    [ "$(dpkg-deb -f "$f" Package)" = "$pkg" ] || continue
    ver=$(dpkg-deb -f "$f" Version)
    if [ -z "$best" ] || dpkg --compare-versions "$ver" gt "$bestver"; then best=$f bestver=$ver; fi
  done
  if [ -n "$best" ]; then APPS+=("$d:$(basename "$best")"); else echo "no .deb for $pkg in dist/" >&2; fi
done

want=("$@")
selected() { [ ${#want[@]} -eq 0 ] && return 0; local w; for w in "${want[@]}"; do [ "$w" = "$1" ] && return 0; done; return 1; }

for w in "${want[@]}"; do
  [[ " ${APPS[*]%%:*} " == *" $w "* ]] || { echo "unknown app, or no .deb in dist/: $w" >&2; exit 1; }
done

(cd "$ROOT/dist" && sha256sum -c --quiet SHA256SUMS) || { echo "dist/ checksums do not match" >&2; exit 1; }

if [ ! -d "$AB/.git" ]; then git clone -q --depth 1 https://github.com/CardputerZero/AppBuilder.git "$AB"; else git -C "$AB" pull -q --ff-only; fi
CZDEV="$AB/czdev"

if [ -z "${DRY_RUN:-}" ] && [ ! -s "$HOME/.czdev/credentials" ]; then
  echo "== Sign in to GitHub for czdev (one time)"; "$CZDEV" login
fi

fail=0
for entry in "${APPS[@]}"; do
  dir=${entry%%:*}; deb="$ROOT/dist/${entry#*:}"
  selected "$dir" || continue
  echo; echo "================ $dir  ($(basename "$deb"))"
  python3 "$ROOT/test-env/lint.py" "$ROOT/$dir" "$deb" || { echo "lint failed, skipping $dir"; fail=1; continue; }
  [ -n "${DRY_RUN:-}" ] && continue
  (cd "$ROOT/$dir" && "$CZDEV" publish --deb "$deb") || { echo "publish failed for $dir"; fail=1; }
done
exit $fail
