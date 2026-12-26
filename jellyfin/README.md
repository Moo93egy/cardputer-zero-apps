# Finch: a Jellyfin client for the Cardputer Zero

**Version 0.3.1**, in the Cardputer Zero store. [Install](#install)

Videos and music from your [Jellyfin](https://jellyfin.org) server on the M5Stack Cardputer Zero
(320x170 screen, 46-key keyboard). Not an official Jellyfin app.

<p>
<img src="screenshots/03-home.png" width="320"> <img src="screenshots/05-movies.png" width="320">
<img src="screenshots/06-detail.png" width="320"> <img src="screenshots/08-series.png" width="320">
<img src="screenshots/10-episodes.png" width="320"> <img src="screenshots/14-now-playing.png" width="320">
<img src="screenshots/19-player-hdmi.png" width="320"> <img src="screenshots/18-settings.png" width="320">
</p>

(Screenshots from the built-in demo library; the artwork is generated.)

## Install

From the store app on the Cardputer Zero: search for **Finch**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/finch-jellyfin.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/finch-jellyfin_0.3.1_arm64.deb && sudo apt install -y /tmp/finch-jellyfin.deb
```

The same command updates an older version.

## Features

- Sign in with **Quick Connect** (a 6-digit code) or user name and password. Servers on the LAN are found
  automatically; a typed address is tried in its likely forms (`192.168.1.5` → `http://192.168.1.5:8096`, ...).
- A look in the spirit of the Jellyfin apps (dark theme, blue accent, purple-to-blue highlights, poster art),
  redrawn for a 320x170 screen and arrow keys. No Jellyfin logos or assets are used.
- **Home**: rows of cards for My Media, Continue Watching, Next Up and the latest movies, shows and music, with
  progress bars, watched ticks and unwatched counts. Up from the first row reaches Search, Favorites and Settings.
- **Libraries** are poster walls (6 across) with the focused title, year, rating and runtime on top. Lists page in
  100 at a time however big the library is. Type a letter to jump.
- **Details**: the backdrop behind the page, the poster, genres, year, rating, runtime and "Ends at", round action
  buttons (Resume, Play from the start, audio track, subtitles, watched, favorite, go to the show, screen choice),
  and the overview. Shows list their seasons; episodes show the rest of their season and play on into it.
- **Seasons** list episodes with stills, runtime, rating and a line of the summary. **Albums** show the cover and
  the tracks side by side.
- **Video** on the LCD: the server sends a small H.264 stream (320 px, 350 kbps to 1.2 Mbps by the quality
  setting), so the CP0 decodes it easily and Wi-Fi hiccups do not stall it.
- **Video on an HDMI monitor**: full screen at 720p (3 Mbps) or 1080p at 30 fps (8 Mbps), sound on the monitor or the
  Cardputer. The LCD becomes a remote (title, progress, controls). See [HDMI output](#hdmi-output).
- **Music** keeps playing while you browse, with the album or list queued, a mini player on Home, and a Now Playing
  page with the cover.
- Progress is reported to the server (resume points and watched marks sync with your other Jellyfin apps).
- A **demo mode** with a built-in pretend server: `FINCH_DEMO=1` (no network needed).

## Keys

| Where | Keys |
|---|---|
| Home | Up/Down (or F/X) between rows, Left/Right (or Z/C) along a row, Enter open, Up from the top row: toolbar (Search, Favorites, Settings), `/` search, Space: Now Playing, Esc twice quits |
| Poster walls | arrows move, Enter open, a letter jumps, Esc back |
| Details | Left/Right between the buttons, Enter press, Down to the seasons / episodes row, Esc back |
| Lists | Up/Down, Left/Right page, Enter open, Esc back |
| Player | Enter or Space pause, Left/Right seek 10 s (held: 30 s), Up/Down volume, `n`/`p` next/previous, `s` stop, `o` move the video between the LCD and the HDMI monitor, Tab shows the bar, Esc back (music keeps playing; video stops) |
| Anywhere | fn+Q play/pause, fn+W/fn+E previous/next, fn+S/fn+D volume |

## Arabic

Arabic titles show joined and right to left (LVGL bidi and Arabic shaping; the bundled DejaVu fonts have the
Arabic letters). To type Arabic in a text box, press **Shift+Space** (Ctrl+Space or Alt+Space also work): a
**ع** appears in the box and the keys type the letters of the standard Arabic PC keyboard (Q ض, W ص, E ث, ...,
B لا). Letters that sit on [ ] ; ' , . / ` there are also on Shift here: Shift+P ج, Shift+O د, Shift+L ك, Shift+K ط,
Shift+M و, Shift+N ز, Shift+B ظ, Shift+V ذ; alef forms: Shift+H أ, Shift+Y إ, Shift+J آ, Shift+G لأ, Shift+T لإ; `?` is ؟.
Shift+E/R/A/D/U add fatha, damma, kasra, sukun and shadda. Press Shift+Space again for English. Passwords always
type English letters.

## HDMI output

The Cardputer Zero (Raspberry Pi CM0, BCM2837) puts out at most **1080p at 30 fps** on its HDMI port, and its
H.264 decoder is rated for the same ([M5Stack docs](https://docs.m5stack.com/en/CardputerZero)). Finch decodes in
software (the Pi's hardware decoder hung on 720p and 1080p streams in ZeroFin's tests on this device) and draws with
mpv's GPU output on the DRM display, which ZeroFin measured as smooth at 720p.

- **Settings → Play videos on**: *Auto* (the monitor when one is plugged in, the default), *Cardputer screen*, or
  *HDMI monitor*. The detail page has the same choice as a button when a monitor is connected, and `o` in the
  player moves a playing video across at the same spot.
- **Settings → HDMI quality**: *720p* (3 Mbps, the safe choice) or *1080p 30 fps* (8 Mbps; Jellyfin only sends 1080p at
  about 8 Mbps or more). At 1080p the CP0's CPU is near its limit, so frames may drop on busy scenes.
- **Settings → HDMI sound**: the monitor's speakers (`alsa/hdmi:CARD=vc4hdmi`) or the Cardputer's.
- On the Cardputer Zero's OS, plugging in a monitor starts the Raspberry Pi desktop on it, and the desktop then owns
  the screen. Finch finds that desktop (a Wayland socket in `$XDG_RUNTIME_DIR`, else an X11 display in
  `/tmp/.X11-unix`) and plays in a full-screen window on it, with sound through the desktop's sound server (the HDMI
  sink for "Monitor speakers"). With no desktop running, mpv draws straight to the screen through DRM.
- The monitor is found in `/sys/class/drm/card*-HDMI-A-*/status`. If it cannot be opened or no picture reaches it
  within 10 s, the video moves to the LCD at the same spot. `FINCH_OUTPUT=lcd|hdmi` overrides the setting,
  `FINCH_HDMI_MODE=drm` skips the desktop.

## Built not to crash

Another Jellyfin app in the store (ZeroFin) crashed on our device. We could not reproduce that exact crash, so we
read its source and designed around the risks we found there:

| Risk found in ZeroFin's code | What Finch does |
|---|---|
| Background jobs run with no `try/catch` (`src/app/ui/async.cpp`): any exception in a network job or its result handler ends the app. | Every job and every result handler is wrapped; an exception is logged and the screen shows an error. Tested with throwing jobs. |
| LVGL's default assert handler is `while(1)`: an LVGL assert freezes the app with the screen stuck. | `LV_ASSERT_HANDLER` is `abort()`: the crash report is written and the launcher gets the screen back. |
| Every request forks `/usr/bin/curl` through `popen`, with temp files in `/tmp` (release builds use `ZEROFIN_WITH_CURL=OFF`). | libcurl in-process: one handle per thread, `CURLOPT_NOSIGNAL`, connect and total timeouts, answers over 8 MB refused. |
| Direct play of files up to 720p/6 Mbps, decoded in software (and 1080p on HDMI). | The server always transcodes to a 320 px stream sized for the LCD. mpv's cache capped at 12 MB. |
| Poster grids: JPEG decoding, 3 MB of posters in RAM plus a 2 MB image cache. | Posters are asked for at the exact size shown (48x72 px on a wall), decoded on their own thread, and kept in a 3 MB cache that drops the oldest. Only the cards on screen exist (reused while scrolling), and at most 40 picture requests wait (newest first). Bad or huge pictures are refused (fuzzed in the tests). |

Also:

- JSON from the server is parsed with exceptions off and type-checked getters (nulls, floats for ints, junk
  bodies from proxies). The unit tests feed 20,000 randomly damaged answers to every parser.
- Screens are only created and deleted between key presses (no screen deletes itself mid-handler); results of
  background requests for a closed screen are dropped.
- Settings are written atomically (temp file, fsync, rename), so a power cut never leaves a broken file. A broken
  file is reset with a notice, not a crash.
- `SIGPIPE` ignored. Missing fonts fall back to built-in ones. A keyboard unplugged at runtime is dropped cleanly.
- **Crash reports**: if Finch ever dies, `~/.config/finch/crash.log` gets the reason and a backtrace, and the next
  start says so. Logs are in `~/.config/finch/finch.log` (tokens are redacted).

Stress test: about 25,000 random key presses across all screens, signed in to the demo server, under
AddressSanitizer and UBSan, with no finding (`tools/stress.sh`).

## Build

Simulator (Linux, SDL2):

```sh
sudo apt install cmake ninja-build g++ libsdl2-dev libfreetype-dev libcurl4-openssl-dev libmpv-dev nlohmann-json3-dev
cmake -S . -B build -G Ninja && cmake --build build
./build/finch_tests                 # unit tests
FINCH_DEMO=1 ./build/finch          # demo server; or no variable for a real server
```

Simulator keys: arrows, Enter, Esc, Tab, Backspace, typing; F1-F5 are the media keys.

Device package (cross-build on an Ubuntu 24.04 x86_64 host, no Docker needed):

```sh
scripts/build-deb.sh                  # makes an arm64 sysroot the first time, then dist/finch-jellyfin_<ver>_arm64.deb
scp dist/finch-jellyfin_*.deb pi@<cardputer>:
ssh pi@<cardputer> sudo apt install ./finch-jellyfin_*.deb
```

Other tools: `tools/screenshots.sh` (store screenshots from the demo), `tools/stress.sh` (sanitizer build:
`cmake -B build-asan -DFINCH_SANITIZE=ON`), `tools/mock_jellyfin.py` (a small HTTP server to test the real network
code on a computer).

Environment variables: `FINCH_DEMO=1`, `FINCH_HOME` (data folder), `FINCH_FB` (framebuffer, default `/dev/fb_lcd`
then `/dev/fb0`), `FINCH_HEADLESS=1`, `FINCH_SCRIPT` (scripted keys, see `src/ui/script.h`), `FINCH_OUTPUT=lcd|hdmi`,
`FINCH_DRM_DIR` (where to look for the HDMI connector, default `/sys/class/drm`), `FINCH_AO` (mpv audio output).

## Publish to the store

```sh
czdev login
czdev publish --deb dist/finch-jellyfin_<version>_arm64.deb   # reads app-builder.json
```

The first release needs a demo video recorded on a real device. The store listing points `source_repo` at this
repository; reviewers need to be able to read it.

## Code layout

```
src/core      logging, crash handler, background worker, picture decoding (stb_image)
src/net       HTTP (libcurl), Jellyfin API, models and parsers, address handling
src/store     settings file
src/player    libmpv (software render to the LCD, or full screen on HDMI), HDMI detection, a fake player for tests
src/platform  framebuffer + evdev (device), SDL (simulator), CP0 key map
src/ui        app loop, navigation, playback queue, picture cache, cards and rows, screens, demo server, script runner
tests         unit tests (no framework)
```

## Changes

- 0.3.1: fonts are installed in a folder named after the package, as the store requires.
- 0.3.0: Arabic: titles show joined and right to left, and Shift+Space switches the keyboard to Arabic for
  search and other text boxes.
- 0.2.2: on the device the desktop had two Wayland sockets and the window did not open on the first one. Finch
  now tries every Wayland socket (GPU, then plain shared memory) and every X display it may use, in turn, and logs
  mpv's reason for each one that fails. A larger sound buffer stops the crackle when the desktop keeps the CPU busy.
- 0.2.1: HDMI playback works when the Raspberry Pi desktop is running on the monitor (it starts when a monitor is
  plugged in and holds the screen, so 0.2.0 could not draw there). Finch now plays in a full-screen window on that
  desktop (Wayland or X11) and sends the sound to its HDMI output. Settings shows whether a desktop is running.
- 0.2.0: new look inspired by the Jellyfin apps: poster and backdrop art, a home page of card rows (My Media,
  Continue Watching, Next Up, Latest), poster walls, detail pages with action buttons, season and album pages, a
  Now Playing page and a mini player. Video can play on an HDMI monitor (720p or 1080p at 30 fps, sound on the monitor
  or the Cardputer), chosen in Settings, on the detail page, or with `o` while playing.
- 0.1.1: real playback. 0.1.0 packages were built without libmpv (a cross-build pkg-config bug) and only
  showed the demo picture with no sound. The build now fails without libmpv, and a build that has no
  media engine says so instead of faking playback. Stream URLs use `ApiKey` plus the Authorization
  header on every playlist and segment request (Jellyfin 12 refuses the old `api_key`). mpv logs
  warnings and the chosen audio output to the app log; `FINCH_AO` overrides the audio output.

## License

MIT. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for ZeroFin (MIT, the CP0 key map is adapted from it),
LVGL, libmpv, libcurl, FreeType and the DejaVu fonts.
