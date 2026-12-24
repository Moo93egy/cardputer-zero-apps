#!/bin/sh
# Installs the ZeroNod helper on a Linux PC, a server or WSL, for your user only.
#   curl -fsSL https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/zeronod/install.sh | sh
# "sh -s -- <commit>" installs the helper of that commit.
set -eu
BASE="https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/${1:-main}/dist"
case "$(uname -s)-$(uname -m)" in
  Linux-x86_64) FILE=zeronod-pc-linux-amd64 ;;
  Linux-aarch64) FILE=zeronod-pc-linux-arm64 ;;
  *) echo "There is no helper for $(uname -s) $(uname -m) yet." >&2; exit 1 ;;
esac
TMP=$(mktemp -d); trap 'rm -rf "$TMP"' EXIT
curl -fsSL "$BASE/$FILE" -o "$TMP/$FILE"
curl -fsSL "$BASE/SHA256SUMS" | grep " \*\?$FILE\$" > "$TMP/sum"
(cd "$TMP" && sha256sum -c sum >/dev/null) || { echo "The download is damaged. Try again." >&2; exit 1; }
BIN="$HOME/.local/bin/zeronod-pc"
WAS=no; if [ -x "$BIN" ] && "$BIN" stop >/dev/null 2>&1; then WAS=yes; fi
install -D -m 755 "$TMP/$FILE" "$BIN"
if [ "$WAS" = yes ]; then "$BIN" start; echo "Updated to $("$BIN" version)."; exit; fi
echo "Installed. Now open ZeroNod on the Zero, press P, and type here:"
case ":$PATH:" in *":$HOME/.local/bin:"*) echo "  zeronod-pc pair <address> <code>" ;; *) echo "  ~/.local/bin/zeronod-pc pair <address> <code>" ;; esac
