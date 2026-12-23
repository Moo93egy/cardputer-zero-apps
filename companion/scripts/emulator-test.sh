#!/usr/bin/env bash
# Runs the app's journey test in a running emulator, against the device service in -mock mode.
# Needs the release APKs (gradlew :app:assembleRelease :app:assembleReleaseAndroidTest).
# Usage: scripts/emulator-test.sh <folder for screenshots>
set -euo pipefail
OUT=$(realpath -m "${1:?output folder}"); mkdir -p "$OUT"
cd "$(dirname "$0")/.."
PKG=io.github.moo93egy.zerolink
WORK=$(mktemp -d)
(cd device && go build -o "$WORK/zerolink" .)
"$WORK/zerolink" serve -mock -no-ble -dir "$WORK/state" > "$OUT/service.log" 2>&1 & SERVICE=$!
trap 'kill $SERVICE 2>/dev/null; rm -rf "$WORK"' EXIT
sleep 1
# 10.0.2.2 is this computer as the emulator sees it.
LINK=$("$WORK/zerolink" link -dir "$WORK/state" | sed -E 's/([?&]h=)[^&]*/\110.0.2.2/')
adb install -r -g android/app/build/outputs/apk/release/app-release.apk
adb install -r -g android/app/build/outputs/apk/androidTest/release/app-release-androidTest.apk
adb shell settings put global hide_error_dialogs 1 # a slow launcher of the emulator must not cover the app
adb logcat -c
adb shell "am instrument -w -e link '$LINK' $PKG.test/androidx.test.runner.AndroidJUnitRunner" | tee "$OUT/test.log"
adb logcat -d > "$OUT/logcat.txt" || true
adb root > /dev/null || true; sleep 2; adb wait-for-device
adb pull "/sdcard/Android/data/$PKG/files/shots/." "$OUT" || true
grep -q "^OK (" "$OUT/test.log"
