#!/bin/sh
# Builds dist/zeronod_<version>_arm64.deb. Needs Go 1.26 or newer and dpkg-deb.
set -eu
cd "$(dirname "$0")/.."
VERSION=$(python3 -c 'import json; print(json.load(open("app-builder.json"))["version"])')
ROOT=$(mktemp -d); trap 'rm -rf "$ROOT"' EXIT; chmod 755 "$ROOT"
APP="$ROOT/usr/share/APPLaunch"
mkdir -p "$APP/bin" "$ROOT/DEBIAN" dist
(cd src && CGO_ENABLED=0 GOOS=linux GOARCH=arm64 go build -trimpath -ldflags "-s -w -X main.version=$VERSION" -o "$APP/bin/zeronod" ./cmd/zeronod)
install -D -m 644 packaging/zeronod.desktop "$APP/applications/zeronod.desktop"
install -D -m 644 assets/images/zeronod.png "$APP/share/images/zeronod.png"
install -D -m 644 LICENSE "$ROOT/usr/share/doc/zeronod/copyright"
cat THIRD_PARTY_NOTICES.md src/ui/fonts/LICENSE* >> "$ROOT/usr/share/doc/zeronod/copyright"
cat > "$ROOT/DEBIAN/control" <<EOF
Package: zeronod
Version: $VERSION
Architecture: arm64
Maintainer: Moo93egy <218486756+Moo93egy@users.noreply.github.com>
Installed-Size: $(du -sk "$ROOT/usr" | cut -f1)
Section: devel
Priority: optional
Homepage: https://github.com/Moo93egy/cardputer-zero-apps
Description: Remote for Claude Code on your PC or in the cloud
 Follows the Claude Code sessions on a PC or server, answers their questions
 and starts new ones, also in the cloud. Unofficial.
EOF
dpkg-deb --root-owner-group -Zxz --build "$ROOT" "dist/zeronod_${VERSION}_arm64.deb"
