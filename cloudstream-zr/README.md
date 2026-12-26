# CloudStream ZR

**Version 0.4.0**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

Films and series on the M5Stack Cardputer Zero, with the feel of a phone streaming app: rows of posters, one search over
all your sources, pages with seasons and episodes, a library that remembers where you stopped, and playback on the
built-in screen or over HDMI. It reads the same repositories as the
[CloudStream](https://github.com/recloudstream/cloudstream) app for Android.

Unofficial: not made, endorsed by or affiliated with the CloudStream project. Until 0.3.1 it was called ZeroStream; the new
package replaces the old one and takes over its settings. CloudStream ZR ships with no repositories and recommends none.
Only use sources that are allowed to share what they show.

![screens](screenshots/sheet.png)

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/cloudstream-zr.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/cloudstream-zr_0.4.0_arm64.deb && sudo apt install -y /tmp/cloudstream-zr.deb
```

The same command updates an older version.

## What is in it

- **Public domain films** from the Internet Archive are built in, so there is something to watch at once.
- **Repositories**: type the address the way the Android app takes it (`https://…/repo.json`, `cloudstreamrepo://…`,
  `https://cs.repo/?…` or a short code) and install extensions from its list.
- **Add from a phone**: scan the QR code on the Zero and paste the address on the page that opens. Both must be in the same
  network. The page exists only while the code is on the screen, and its address changes every time.
- **Home** of the source you pick, **search** in all sources together, **library** with favorites and history.
- Resume, next episode by itself, several links per title with the next one tried when one fails, subtitles.
- HDMI: full screen on the monitor, with the Zero as the remote control. The monitor stays black as long as the app is open.

## Which extensions run

An extension comes as a `.cs3` file for Android and, when its author switched on "cross-platform", also as a `.jar`. Only
the `.jar` runs outside Android, so only those can be installed here; the others are listed as **Android only**. Extensions
that need an Android screen, a hidden browser (WebView) or CloudStream's own helpers for file hosts do not work either.

Extensions are programs by other people. CloudStream ZR runs them in a separate Java process inside a sandbox (bubblewrap):
they cannot see your home folder and cannot write to the Zero, but they can use the network. That process takes about
90 MB, so it only runs while a source is being browsed and stops before a video starts. The first page of an extension
therefore takes a while.

## Keys

| Key | Does |
|---|---|
| Arrows, or F X Z C | move |
| Enter | open, play, pause |
| Esc | back; held for 3 seconds: leave CloudStream ZR |
| Up at the top, Tab, or 1 to 5 | Home, Search, Library, Extensions, Settings |
| / | search |
| s, r (home) | choose the source, load the page again |
| h | keep in the library, or take it out |
| i, m (a title) | the whole story, similar titles |
| d (library, extensions) | remove |
| Left, Right (a show) | season |
| Shift+Space | Arabic or English typing |

While a video plays: Left and Right seek 10 seconds, Up and Down change the volume, Space pauses, **l** takes the next
link, **t** the next subtitles, **n** and **p** the next and previous episode, **o** moves between the Zero and the monitor,
Tab shows or hides the bar.

## Build

```sh
cd runtime && gradle :host:installDist && cd ..       # the extension host (JDK 21)
cmake -S . -B build -G Ninja && cmake --build build   # simulator (SDL2, libmpv, curl, FreeType) and tests
build/cszr_tests
CSZR_RUNTIME=$PWD/runtime/host/build/install/host build/cloudstream-zr
scripts/build-deb.sh                                  # arm64 .deb for the Zero
```

`CSZR_DEMO=1` starts with made-up titles and needs no network. Settings, the library and logs are in
`~/.config/cloudstream-zr`.

| Folder | Holds |
|---|---|
| `src/source` | the sources: the Internet Archive, extensions, and the list of both |
| `src/ext` | repositories, downloads, the sandboxed host process |
| `src/ui` | the pages |
| `../shared/video`, `src/player_main.cpp` | playback with libmpv in a process of its own, HDMI (shared with our other video apps) |
| `tools/zero-check.sh` | tries a package on a real Zero over ssh |
| `runtime/host` | the Java side ([protocol](runtime/PROTOCOL.md)) |
| `runtime/library` | the part of CloudStream's library that extensions are built against |

## Licence

The app is MIT ([LICENSE](LICENSE)). `runtime/` contains CloudStream's library and is GPL-3.0
([runtime/library/LICENSE](runtime/library/LICENSE)); it is a separate program. See
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
