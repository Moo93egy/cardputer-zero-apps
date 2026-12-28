# IPTV SmartZeros: an IPTV player for the Cardputer Zero

**Version 0.4.2**; the Cardputer Zero store has 0.4.1. [Install](#install)

Watch live TV, movies and series from **your own IPTV subscription** on the M5Stack Cardputer Zero
(320x170 screen, 46-key keyboard), or on a monitor on its HDMI port. It works with **Xtream Codes** logins and
**M3U / M3U8 playlist** links, like the popular IPTV player apps on phones and TV boxes.

SmartZeros provides no channels, films or other content. You need a subscription or playlist from a provider, and you
are responsible for what you watch with it.

<p>
<img src="screenshots/02-dashboard.png" width="320"> <img src="screenshots/04-live-channels.png" width="320">
<img src="screenshots/05-player-live.png" width="320"> <img src="screenshots/07-guide.png" width="320">
<img src="screenshots/12-movies.png" width="320"> <img src="screenshots/16-show.png" width="320">
</p>

(Screenshots from the built-in demo provider; channel names, logos and posters are made up.)

## Install

From the store app on the Cardputer Zero: search for **IPTV SmartZeros**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/iptv-smartzeros.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/iptv-smartzeros_0.4.1_arm64.deb && sudo apt install -y /tmp/iptv-smartzeros.deb
```

The same command updates an older version.

## Not affiliated

IPTV SmartZeros is an unofficial, independent app. Its workflow follows what people know from the IPTV player apps on
Android (profiles, a home menu with Live TV, Movies, Series and Catch-up, categories, EPG, favorites, recently
watched, search), but its code, icon, artwork and visual design are its own. It is not affiliated with or endorsed by
IPTV Smarters or any IPTV provider; IPTV Smarters is a trademark of its owners.

## Features

- **Profiles**: as many providers as you like, each Xtream Codes (server, user name, password) or M3U (playlist
  link plus an optional XMLTV guide link). Pasting a `get.php?username=...&password=...` link turns it into an Xtream
  login. The last profile opens by itself at start. Account page: status, expiry date, connections.
- **Home**: a menu rail (Live TV, Movies, Series, Catch-up, Favorites, Recently watched, Search, Account, Settings)
  next to a preview of what you watched last and your favorites, with the clock and days left on the subscription.
- **Live TV**: categories on the left, channels with logos on the right, the programme now and next with a
  progress bar. Number keys jump to a channel number. While watching, Up/Down zaps, Backspace goes back to the last
  channel. `g` opens the **EPG** for a channel (today and the coming days).
- **Catch-up / TV archive**: channels that keep an archive show it in the guide; past programmes play from the
  start with seeking (Xtream `timeshift`, and M3U `catchup="shift|append|default|flussonic"` with `catchup-source`).
- **Movies** and **Series**: categories, poster walls (6 across, sort by added, name, year or rating), a movie page
  with plot, cast, genre, rating, runtime, Resume / Play from start, and series pages with seasons and episodes.
  The next episode plays on by itself (Settings).
- **Favorites** and **Recently watched** per profile, with resume points for movies and episodes.
- **Search** across live channels, movies and series at once, or inside one category (`/` or Tab in its list).
- **Guide data**: Xtream `get_short_epg` / `get_simple_data_table`, or an XMLTV file (plain or `.gz`, read as it
  downloads, so even big guides fit in memory). A guide time offset in Settings for providers with the wrong zone.
- **Video on the Cardputer screen** (scaled to 320x170) or **on an HDMI monitor** (full screen, sound on the monitor
  or the Cardputer). See [HDMI and speed](#hdmi-and-speed).
- **Settings**: live stream format (MPEG-TS or HLS), buffer size, video decoding, hide adult categories, 12/24 h
  clock, guide offset, autoplay next episode, output and HDMI sound.
- A **demo mode** with a built-in pretend provider: `SMARTZEROS_DEMO=1` (no network needed).

## Keys

| Where | Keys |
|---|---|
| Everywhere | Esc held for 3 seconds: quits, even when a video hangs |
| Lists and menus | Up/Down, Left/Right between panes, Enter open, Esc back (Esc twice on Home quits), a letter jumps in category lists, `r` or the row ↻ Refresh downloads the lists again |
| Profiles | Enter connect, `a` add, `e` edit, `d` delete |
| Live channels | Enter watch, `/` or Tab search in the category, `h` favorite, `r` refresh the lists, `g` guide, digits: channel number, Space: back to the playing video |
| Poster walls | arrows move, Enter open, `/` or Tab search in the category, `s` sort, `h` favorite, `r` refresh the list |
| Player (live) | Up/Down zap, Backspace last channel, `+`/`-` volume, `g` guide, `h` favorite, `o` LCD/HDMI, Tab info bar, Esc stop. A channel that does not play says so, and Up/Down or `n` go on |
| Player (movie, episode, catch-up) | Enter or Space pause, Left/Right seek 10 s (held: 30 s), Up/Down volume, `n`/`p` next/previous episode, `o` LCD/HDMI, Esc stop |

## Arabic

Arabic titles show joined and right to left (LVGL bidi and Arabic shaping; the bundled DejaVu fonts have the
Arabic letters). To type Arabic in a text box, press **Shift+Space** (Ctrl+Space or Alt+Space also work): a
**ع** appears in the box and the keys type the letters of the standard Arabic PC keyboard (Q ض, W ص, E ث, ...,
B لا). Letters that sit on [ ] ; ' , . / ` there are also on Shift here: Shift+P ج, Shift+O د, Shift+L ك, Shift+K ط,
Shift+M و, Shift+N ز, Shift+B ظ, Shift+V ذ; alef forms: Shift+H أ, Shift+Y إ, Shift+J آ, Shift+G لأ, Shift+T لإ; `?` is ؟.
Shift+E/R/A/D/U add fatha, damma, kasra, sukun and shadda. Press Shift+Space again for English. Passwords always
type English letters.

## HDMI and speed

The monitor stays black as long as SmartZeros is open, also in the menus and between channels, and videos play there and
not on the small screen, unless you choose so (`o`) or unplug it. **Settings → Play videos on** is *Auto* by default.

IPTV streams are sent at full size, unlike Jellyfin, which can shrink a stream for a small device. What the Cardputer Zero
can do with them on the monitor:

| Video | |
|---|---|
| H.264 up to 1280x720 | the hardware decoder writes the pictures, and the desktop shows them as they are |
| other formats and 1080p at 25 or 30 pictures a second | the processor does it all: not smooth, and SmartZeros says so |
| 1080p at 50 or 60, 4K | too much for the Zero: SmartZeros says so instead of stuttering |

Ask your provider for a 720p or SD line, or try the HLS format in the settings: when a channel comes in several sizes,
SmartZeros takes the best one up to 720p for the monitor and the smallest one for the small screen.

- **Settings → HDMI video decoding**: *Processor only* never uses the hardware decoder, for a channel it does not like.
- **Settings → HDMI sound**: the monitor's speakers or the Cardputer's.
- On the Cardputer Zero's OS, plugging in a monitor starts the Raspberry Pi desktop on it, and SmartZeros plays in a
  full-screen window there. Playback is in a program of its own (`smartzeros-player`), so a video that hangs never holds up
  the app. How this works, and why: [shared/video](../shared/video).
- Tests: `SMARTZEROS_OUTPUT=lcd|hdmi` overrides the setting, `SMARTZEROS_HDMI_MODE=drm` skips the desktop,
  `SMARTZEROS_HDMI_WINDOW=direct|plain` chooses how the video is shown.

## Built not to crash

SmartZeros reuses the playback, network and app core of our Jellyfin client Finch, which was built around the crash
risks we found in other apps:

- Every background job and result handler is wrapped; an exception is logged and the screen shows an error.
- libcurl in-process with timeouts; provider lists are capped (48 MB for an Xtream list, 96 MB for an M3U) and
  parsed with a filter that keeps only the fields SmartZeros uses, so a 50,000-channel playlist fits in memory.
- JSON and M3U from providers are parsed with type-checked getters (numbers as strings, nulls, HTML in names,
  base64 guide titles). The unit tests feed thousands of randomly damaged answers to every parser.
- Settings and favorites are written atomically (temp file, fsync, rename); passwords are kept in a file only your
  user can read (mode 0600) and never logged.
- **Crash reports**: if SmartZeros ever dies, `~/.config/smartzeros/crash.log` gets the reason and a backtrace. Logs are in
  `~/.config/smartzeros/smartzeros.log`.

## Build

Simulator (Linux, SDL2):

```sh
sudo apt install cmake ninja-build g++ libsdl2-dev libfreetype-dev libcurl4-openssl-dev libmpv-dev nlohmann-json3-dev zlib1g-dev
cmake -S . -B build -G Ninja -DSMARTZEROS_BUILD_TESTS=ON && cmake --build build
./build/smartzeros_tests                 # unit tests
SMARTZEROS_DEMO=1 ./build/smartzeros        # demo provider
```

Device package (cross-build on an Ubuntu 24.04 x86_64 host, no Docker needed):

```sh
scripts/build-deb.sh                    # makes an arm64 sysroot the first time, then dist/iptv-smartzeros_<ver>_arm64.deb
scp dist/iptv-smartzeros_*.deb pi@<cardputer>:
ssh pi@<cardputer> sudo apt install ./iptv-smartzeros_*.deb
```

`tools/screenshots.sh` makes the store screenshots from the demo; `tools/stress.sh` runs random keys under the
sanitizers.

Environment variables: `SMARTZEROS_DEMO=1`, `SMARTZEROS_HOME` (data folder), `SMARTZEROS_FB` (framebuffer, default
`/dev/fb_lcd` then `/dev/fb0`), `SMARTZEROS_HEADLESS=1`, `SMARTZEROS_SCRIPT` (scripted keys), `SMARTZEROS_OUTPUT=lcd|hdmi`,
`SMARTZEROS_AO` (mpv audio output).

## Code layout

```
src/core      logging, crash handler, background worker, picture decoding (stb_image)
src/net       HTTP (libcurl), address handling
src/iptv      Xtream Codes API, M3U and XMLTV parsers, models, the Source that hides which kind a profile is
src/store     settings, profiles, favorites and history
src/player    a fake player for the demo and tests; the real one is shared/video (smartzeros-player)
src/platform  framebuffer + evdev (device), SDL (simulator), CP0 key map
src/ui        app loop, navigation, playback, picture cache, widgets, screens, demo provider, script runner
tests         unit tests (no framework)
```

## Changes

- 0.4.2: absurd numbers from a provider (catch-up days, lengths, channel numbers, dates) no longer overflow. With a very
  large number of catch-up days the past programmes could disappear.
- 0.4.1: smooth video on the monitor: H.264 up to 720p is decoded by the hardware and goes to the desktop as it is. The
  monitor stays black as long as the app is open, whatever the output setting, and a video never moves to the small screen
  by itself. Playback runs in a program of its own; Esc held for 3 seconds always quits. Channels whose playlist comes
  without a length no longer hang while opening, a channel that does not answer says so, and HLS films start at their
  beginning.
- 0.3.1: `r`, or the row ↻ Refresh in the category lists, downloads the live channels, films or series again; when the
  server does not answer, the old lists stay. Favorite is now `h` (heart) everywhere: `f` is the up arrow in lists.
- 0.3.0: search inside a category of films, series or live channels, filtered while typing. Words in any order; accents
  and the different spellings of Arabic letters (أ/ا, ة/ه, ى/ي) do not matter, also in the search over everything.
- 0.2.4: the app keeps the monitor as long as the output is Auto or HDMI: black between channels and in the menus
  instead of the Pi desktop. The video moves to the LCD when the monitor is unplugged and back when it returns. A
  channel that does not work no longer moves the picture to the LCD.
- 0.2.3: keeps more graphics memory free for the video, makes the picture on the monitor smaller when memory runs out
  anyway, and tries which ALSA name of the monitor's sound card really opens.
- 0.2.2: on the monitor, sound no longer lands on the Cardputer's speaker when only ALSA knows the HDMI sound card, and
  the video uses a window of at most 1280x720 that the display hardware enlarges, which takes far less graphics memory.
- 0.2.1: fonts are installed in a folder named after the package, as the store requires.
- 0.2.0: Arabic: channel and film names show joined and right to left, and Shift+Space switches the keyboard to
  Arabic for search.
- 0.1.0: first release (first built as "Kestrel", renamed IPTV SmartZeros before release).

## License

MIT. See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md) for ZeroFin (MIT, the CP0 key map is adapted from it),
LVGL, libmpv, libcurl, FreeType, zlib, stb_image and the DejaVu fonts.
