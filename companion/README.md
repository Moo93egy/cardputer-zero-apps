# ZeroLink

**Version 0.6.0**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

An Android companion app for the Cardputer Zero, and the small service on the device that it talks to.

<p>
<img src="screenshots/01-pair.png" width="320" alt="Pairing page on the device"> <img src="screenshots/02-info.png" width="320" alt="Info screen on the device">
<img src="screenshots/03-iphone.png" width="320" alt="The code for an iPhone or iPad, on the device">
</p>

<p>
<img src="screenshots/04-android-device.png" width="210" alt="Android app: the device"> <img src="screenshots/05-android-me.png" width="210" alt="Android app: apps, updates and settings">
</p>

| | |
|---|---|
| Pair | Scan the QR code on the device. Works over Bluetooth LE when the device has no Wi-Fi |
| Wi-Fi | Choose the device's network and type its password on the phone |
| Apps | Browse the Cardputer Zero store, install and update apps on the device |
| Share | Send files from any Android app to `~/Downloads`; a `.deb` is installed |
| GitHub | Install a `.deb` from the releases or a branch of any repository, private ones with a token |
| Resources | Processor, memory, swap, disks, network, battery, and what uses the memory; restart and power off |
| On the device | An info screen (packages, apps, storage, memory and more) and a page to pair phones and remove them |

Holding ESC for 3 seconds on the device closes ZeroLink completely: the background service ends and stays off, also
after a restart, until ZeroLink is opened there again. Short ESC, then ENTER, only leaves the screen, so that the phone
can still connect.

ZeroLink is an independent project and not affiliated with M5Stack or FoloToy.

## Install

**1. On the Cardputer Zero**, paste this into a terminal:

```sh
curl -fLo /tmp/zerolink.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/zerolink_0.6.0_arm64.deb && sudo apt install -y /tmp/zerolink.deb
```

The same command updates an older version.

**2. On an Android phone**, download and open [ZeroLink.apk](https://github.com/Moo93egy/cardputer-zero-apps/raw/67381070af057fa59791547c7affcafe6e2b24aa/dist/ZeroLink.apk) (version 0.6.0). An iPhone or iPad
needs no app.

## iPhone and iPad

They need no app. On the device's pairing page, ENTER switches to a code for the camera of an iPhone or iPad, which opens
a page of the device in Safari with the screens of the Android app: the device and its resources, Wi-Fi, the store with
pictures and details, saved apps, GitHub repositories, files, in English and Arabic. Both must be in the same Wi-Fi.

A web page cannot use Bluetooth, tell about updates while it is closed, or be in the share menu, so these need the
Android app. A token for a private GitHub repository is kept only until the page is closed.

The phone loads the store and its pictures itself. Without internet it gets a shorter list from the device.

Pairing is as strict as for the app: a code works once and for 10 minutes, each phone gets its own key, and the device's
pairing page removes phones. The page itself comes over plain http, because browsers trust no certificate of a device at
home. What it sends is encrypted, also the password, but somebody who controls the Wi-Fi could change the page
before it arrives. Use it in a network you trust.

If the router gives the device another address, scan the code again.

## Parts

- `PROTOCOL.md`: how the two talk (pairing, encryption, messages). Change it first, then both sides.
- `device/`: the service and the device's own screens, in Go. Package `zerolink`. `device/web` is the page for iPhone and iPad.
- `tools/webcrypto`: builds the page's `crypto.js`. `tools/make_web.py`: makes its icons and texts from the Android app's.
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
BROWSER=webkit node scripts/web-test.mjs /tmp/zerolink shots      # the page for iPhone, needs Playwright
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
- ZeroLink removes no other apps. An install that would need another app removed is refused.
