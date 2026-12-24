#!/bin/sh
# Builds dist/zerolink_<version>_arm64.deb. Needs Go 1.25 or newer and dpkg-deb.
# ARCH=amd64 builds one for a PC, which the radio test uses.
set -eu
ARCH=${ARCH:-arm64}
cd "$(dirname "$0")/.."
VERSION=$(python3 -c 'import json; print(json.load(open("app-builder.json"))["version"])')
ROOT=$(mktemp -d); trap 'rm -rf "$ROOT"' EXIT; chmod 755 "$ROOT"
APP="$ROOT/usr/share/APPLaunch"
(cd device && CGO_ENABLED=0 GOOS=linux GOARCH=$ARCH go build -trimpath -ldflags "-s -w -X main.version=$VERSION" -o "$ROOT/zerolink" .)
install -D -m 755 "$ROOT/zerolink" "$APP/bin/zerolink"; rm "$ROOT/zerolink"
install -D -m 644 packaging/zerolink.desktop "$APP/applications/zerolink.desktop"
install -D -m 644 assets/images/zerolink.png "$APP/share/images/zerolink.png"
install -D -m 644 packaging/zerolink.service "$ROOT/usr/lib/systemd/system/zerolink.service"
install -D -m 644 packaging/zerolink.socket "$ROOT/usr/lib/systemd/system/zerolink.socket"
install -D -m 644 LICENSE "$ROOT/usr/share/doc/zerolink/copyright"
cat THIRD_PARTY_NOTICES.md >> "$ROOT/usr/share/doc/zerolink/copyright"
(echo; cat android/licenses/Lucide-LICENSE.txt) >> "$ROOT/usr/share/doc/zerolink/copyright"
mkdir "$ROOT/DEBIAN"
install -m 755 packaging/postinst packaging/prerm packaging/postrm "$ROOT/DEBIAN/"
cat > "$ROOT/DEBIAN/control" <<EOF
Package: zerolink
Version: $VERSION
Architecture: $ARCH
Maintainer: Moo93egy <218486756+Moo93egy@users.noreply.github.com>
Installed-Size: $(du -sk "$ROOT/usr" | cut -f1)
Depends: bluez, network-manager, sudo, systemd, ca-certificates
Section: net
Priority: optional
Homepage: https://github.com/Moo93egy/cardputer-zero-apps
Description: Link to the ZeroLink Android companion app
 Pairs an Android phone over Bluetooth LE or Wi-Fi: Wi-Fi setup, app store,
 file sharing and device status. iPhone and iPad use a page in their browser.
EOF
mkdir -p dist
dpkg-deb --root-owner-group -Zxz --build "$ROOT" "dist/zerolink_${VERSION}_$ARCH.deb"
