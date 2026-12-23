# ZeroLink

An Android companion app for the Cardputer Zero, and the small service on the device that it talks to.

| | |
|---|---|
| Pair | Scan the QR code on the device. Works over Bluetooth LE when the device has no Wi-Fi |
| Wi-Fi | Choose the device's network and type its password on the phone |
| Apps | Browse the Cardputer Zero store, install, update and remove apps on the device |
| Share | Send files from any Android app to `~/Downloads`; a `.deb` is installed |
| GitHub | Install a `.deb` from the releases or a branch of any repository, private ones with a token |
| Resources | Processor, memory, swap, disks, network, battery, and what uses the memory; restart and power off |
| On the device | An info screen (packages, apps, storage, memory and more) and a page to pair phones and remove them |

Holding ESC for 3 seconds on the device closes ZeroLink completely: the background service ends and stays off, also
after a restart, until ZeroLink is opened there again. Short ESC, then ENTER, only leaves the screen, so that the phone
can still connect.

Android app: [ZeroLink.apk](https://github.com/Moo93egy/cardputer-zero-apps/raw/main/dist/ZeroLink.apk)

ZeroLink is an independent project and not affiliated with M5Stack or FoloToy.

## Parts

- `PROTOCOL.md`: how the two talk (pairing, encryption, messages). Change it first, then both sides.
- `device/`: the service and the device's own screens, in Go. Package `zerolink`.
- `android/core`: protocol, encryption and store catalogue in plain Kotlin, without Android.
- `android/app`: the app (Jetpack Compose, Android 8 and newer).

## Build

```sh
scripts/build-deb.sh                          # dist/zerolink_<version>_arm64.deb, needs Go
cd android && ./gradlew :app:assembleRelease  # needs the Android SDK
```

`android/app/sideload.keystore` is public and only for test builds. The APK people install, `dist/ZeroLink.apk`,
is signed with a private key: `scripts/make-signing-key.sh` made it once and put it in the repository's secrets, and
`.github/workflows/zerolink-apk.yml` builds with it. A test build does not install over it. To sign locally, set
`ZEROLINK_KEYSTORE` and `ZEROLINK_KEYSTORE_PASSWORD` (alias `zerolink`).

## Test

No device needed for any of these; CI (`.github/workflows/companion.yml`) runs them all.

```sh
(cd device && go test ./... && go build -o /tmp/zerolink .)
(cd android && ZEROLINK_BIN=/tmp/zerolink ./gradlew :core:test)  # Kotlin against the Go service
scripts/emulator-test.sh shots                                   # the app in a running emulator
ARCH=amd64 scripts/build-deb.sh && (cd device && go test -c -o ../dist/radio.test .)
sudo test-radio/vm.sh logs                                       # real BlueZ and NetworkManager in a VM with simulated radios
```

`zerolink serve -mock` is a pretend device for work on the app: its Wi-Fi network `Workshop` has the
password `password`, and its sudo password is `zero`.

## Security

- The QR code carries a one-time secret. Pairing gives each phone its own key; the device lists and removes phones.
- Everything is encrypted (P-256 ECDH with the shared key, HKDF, AES-256-GCM), over Bluetooth and Wi-Fi alike.
- The service runs as the device's normal user. Root steps (apt, power) need that user's sudo password,
  which is kept in memory for 10 minutes and never written down.
- A paired phone can install software, so pair only your own.
