#!/bin/sh
# Builds the helper for PCs and servers into dist/. Needs Go 1.26 or newer.
set -eu
cd "$(dirname "$0")/.."
VERSION=$(python3 -c 'import json; print(json.load(open("app-builder.json"))["version"])')
mkdir -p dist
build() {
  (cd src && CGO_ENABLED=0 GOOS=$1 GOARCH=$2 go build -trimpath -ldflags "-s -w -X main.version=$VERSION" -o "../dist/zeronod-pc-$1-$2$3" ./cmd/zeronod-pc)
}
build linux amd64 ""
build linux arm64 ""
build windows amd64 .exe
