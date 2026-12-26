# PodShelf

**Version 0.4.0**, in the Cardputer Zero store. [Install](#install)

Podcasts and Audiobookshelf for the M5Stack Cardputer Zero (320x170 screen, 46-key keyboard).

<p>
<img src="screenshots/1-home.png" width="320"> <img src="screenshots/4-player.png" width="320">
<img src="screenshots/3-episodes.png" width="320"> <img src="screenshots/10-downloads.png" width="320">
<img src="screenshots/5-audiobookshelf.png" width="320"> <img src="screenshots/6-book.png" width="320">
</p>

- **Easy to find your way:** four tabs, Listen, Podcasts, Books and Settings, switched with Z and C.
  Listen shows what you were playing and the newest episodes of your shows. Every screen shows its
  keys at the bottom, Tab opens a menu of what you can do with the selected row (and shows each
  action's shortcut), and Space opens the player from anywhere.

- **Podcasts:** search the Apple Podcasts directory or paste any RSS feed address, subscribe, browse
  episodes, read show notes. Every episode resumes where you stopped; finished ones are marked played.
  Feeds are cached on the card, so lists open at once and work offline. "Learn a language" lists
  language-learning shows by language; an Apple Podcasts link opens the show's feed.
- **Downloads:** D downloads an episode, A downloads a whole show (all, unplayed or the newest five).
  Progress, space used and space left are shown; downloads resume after a restart or a dropped
  connection and play without Wi-Fi. Auto-download fetches new episodes of chosen shows (feeds are
  checked at start and every hour). Delete one, a show, everything played, or delete after playing.
  Files go to `~/.local/share/podshelf/downloads/<show>/` (`$PODSHELF_DOWNLOADS` changes that).
- **YouTube:** not supported, on purpose. YouTube's terms don't allow apps to save its videos, so an
  app that downloads them can't be in the Store. Most YouTube shows also publish a podcast feed: search
  for the show's name.
- **Audiobookshelf:** sign in to your own server with a password or an API key. Continue listening,
  browse and search libraries (books and podcasts), chapters, multi-file books. Progress syncs back to
  the server (playback sessions, like the official apps), and expired tokens refresh by themselves.
- **Player:** skip back/forward, 0.8x to 2x, sleep timer (minutes or end of chapter), volume.
  Media keys (fn+Q, fn+W, fn+E, fn+S, fn+D) work on every screen.

Audio plays through [mpv](https://mpv.io), which the package depends on, driven over its JSON IPC
socket. The UI is C++17 with LVGL 9.5, like the official CardputerZero Template.

## Install

From the store app on the Cardputer Zero: search for **PodShelf**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/podshelf.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/podshelf_0.4.0_arm64.deb && sudo apt install -y /tmp/podshelf.deb
```

The same command updates an older version.

## Keys

| Where | Key | Action |
|---|---|---|
| Tabs (Listen, Podcasts, Books, Settings) | Z / C (or Left/Right) | previous / next tab |
| Tabs | Esc | back to Listen; on Listen: quit |
| Lists | F / X (or arrows) | up / down |
| Lists | Enter | open or play |
| Lists | Tab | more: a menu of actions for the selected row |
| Anywhere | Space | open the player while something plays |
| Episodes | S / M / I | subscribe, mark played, show notes |
| Episodes | D | download; on a downloading episode: cancel; on a downloaded one, twice: delete |
| Episodes | A | download the whole show, or turn auto-download on |
| Downloads | Enter / D twice | play / delete (Tab: delete a show, everything played, cancel all) |
| Podcasts tab | D twice | remove a subscription |
| Search, library | Tab | jump to the search box |
| Text boxes | Shift+Space | switch typing between English and Arabic |
| Player | Space or Enter | play / pause |
| Player | Z / C | back 15 s / forward 30 s (Settings changes the steps) |
| Player | F / X | volume up / down |
| Player | B / N, K | previous / next chapter, chapter list |
| Player | P, T, O, H | speed, sleep timer, stop, help |

## Arabic

Arabic titles show joined and right to left (LVGL bidi and Arabic shaping; the bundled DejaVu fonts have the
Arabic letters). To type Arabic in a text box, press **Shift+Space** (Ctrl+Space or Alt+Space also work): a
**ع** appears in the box and the keys type the letters of the standard Arabic PC keyboard (Q ض, W ص, E ث, ...,
B لا). Letters that sit on [ ] ; ' , . / ` there are also on Shift here: Shift+P ج, Shift+O د, Shift+L ك, Shift+K ط,
Shift+M و, Shift+N ز, Shift+B ظ, Shift+V ذ; alef forms: Shift+H أ, Shift+Y إ, Shift+J آ, Shift+G لأ, Shift+T لإ; `?` is ؟.
Shift+E/R/A/D/U add fatha, damma, kasra, sukun and shadda. Press Shift+Space again for English. Passwords always
type English letters. A search in Arabic also asks the Saudi, Egyptian and UAE Apple Podcasts
directories, where Arabic shows rank much higher.

## Build and test on a computer

```sh
sudo apt install cmake ninja-build g++ libsdl2-dev libfreetype-dev libcurl4-openssl-dev
cmake -S . -B build-sim -G Ninja
cmake --build build-sim
./build-sim/podshelf_tests              # unit tests (149 checks)
PODSHELF_DEMO=1 ./build-sim/podshelf    # simulator with a fake directory and server, no network needed
```

Simulator keys: arrows, Enter, Esc, Tab, Backspace, typing. F1 to F5 are the media keys.
`tools/screenshots.sh` retakes the Store screenshots.

Two manual checks need real services and are not part of ctest:

```sh
cmake --build build-sim --target mpv_check abs_check
PODSHELF_MPV_AO=null ./build-sim/mpv_check a.wav b.wav            # two 10 s files: resume, seek, multi-file, end
PODSHELF_MPV_AO=null ./build-sim/abs_check 192.168.1.5:13378 user password   # login, browse, play, sync, refresh
```

## Build the .deb for the device

```sh
scripts/build-deb.sh        # Docker, Debian 13 container, cross compiles to arm64; writes dist/podshelf_<version>_arm64.deb
```

Or cross compile directly on Debian/Ubuntu with `g++-aarch64-linux-gnu` and the arm64 `libcurl` and
`libfreetype` packages, using `-DCMAKE_TOOLCHAIN_FILE=cmake/aarch64-toolchain.cmake -DUSE_DESKTOP=OFF`,
then `cpack -G DEB` in the build directory. Without arm64 packages installed, use an extracted sysroot (for
example from `../jellyfin/tools/make-sysroot.sh`) with `cmake/aarch64-sysroot.cmake -DPODSHELF_SYSROOT=<dir>`. The GitHub Actions workflow in this repository does the same
and attaches the .deb to every run.

Install on the Cardputer Zero:

```sh
scp dist/podshelf_*_arm64.deb pi@<cardputer-ip>:
ssh pi@<cardputer-ip> sudo apt install ./podshelf_*_arm64.deb   # also installs mpv
```

PodShelf then shows up in the launcher. Settings and progress live in `~/.config/podshelf/state.json`
(mode 600, it holds the Audiobookshelf tokens). `PODSHELF_MPV_LOG=1` shows mpv's output for debugging.

## Publish to the Cardputer Zero Store

1. Get `czdev`: `git clone https://github.com/CardputerZero/AppBuilder && cd AppBuilder && ./czdev login`
   (GitHub device sign-in as the account in `app-builder.json` → `store.author.github`).
2. From this folder: `../AppBuilder/czdev publish --deb dist/podshelf_0.4.0_arm64.deb`
   It uploads the .deb to a release in your fork of `CardputerZero/packages` and opens a PR with the
   listing from `app-builder.json` (summary, description, icon, 6 screenshots, share code `PDSH`).
3. CI validates the package. The first release is reviewed by a maintainer, who may ask for a short
   device demo (a photo or video of PodShelf running). Later versions merge automatically.
4. For an update, bump `version.txt`, rebuild, and publish again. `czdev publish --meta-only` changes
   only the listing.

The official `prepublish_check.py` from `CardputerZero/skill` passes on this package.

## License

MIT, see [LICENSE](LICENSE) and [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md). Not affiliated with
Apple or with the Audiobookshelf project.
