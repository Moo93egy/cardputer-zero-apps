# ZLC: a media player with VLC's keys for the Cardputer Zero

Plays your videos, music, playlists and network streams on the M5Stack Cardputer Zero (320x170 screen, 46-key keyboard) or
on a monitor on its HDMI port, from the **SD card**, a **USB stick or SSD**, or the **network**.

<p>
<img src="screenshots/01-videos.png" width="320"> <img src="screenshots/02-player.png" width="320">
<img src="screenshots/03-menu.png" width="320"> <img src="screenshots/04-music.png" width="320">
<img src="screenshots/05-countries.png" width="320"> <img src="screenshots/06-hdmi.png" width="320">
</p>

(The films, songs and covers in the pictures are made up.)

## Not affiliated

ZLC is an unofficial, independent app. It follows the way VLC works and its keys, but contains no VLC code and none of its
artwork; it plays through libmpv. It is not affiliated with or endorsed by VideoLAN. VLC and VideoLAN are trademarks of
the VideoLAN non-profit organization.

## Features

- **Videos and music** are found by themselves on the card and on USB drives, with pictures from the film, lengths, covers,
  artists and albums. **Browse** walks through the folders.
- **USB drives** show up when they are plugged in. If one is pulled out while it plays, the film stops with a message,
  and **Continue** goes on at the same place later.
- **Subtitles** from the film, from a file with the same name, or from any file you pick; size, delay, language; Arabic
  is joined and runs right to left. **Audio tracks**, sound delay, preferred languages.
- **10-band equalizer** with presets, evening out loud and quiet parts, volume up to 200 %.
- **Speed**, frame steps, **A-B loop**, chapters, go to a time, crop, aspect ratio, zoom, deinterlacing, saved pictures.
- **Queue** with repeat and random order that you can save as a playlist; sleep timer.
- **Playlists**: M3U, M3U8, PLS and XSPF, added by link or from a file, with search and categories.
- **Free channels by country**, and a search by name through all countries.
- **Network streams**: http(s), HLS, rtsp, rtmp, udp, ftp. Streams can be **recorded**.
- **HDMI**: the film on the monitor, the Cardputer as the remote control.

## Keys

`f` `x` `z` `c` are the arrows, as in the other apps on the Zero, so where VLC uses these letters ZLC takes them with Shift.
The arrow keys with fn work, too. `?` shows the keys in the app.

| While playing | |
|---|---|
| Space, Enter | pause, go on |
| Left / Right | 10 s (held: 30 s), with Shift 3 s, with Ctrl 1 min |
| Up / Down | volume; on a live channel the next channel |
| `n` / `p` | next, previous |
| `s`, Esc | stop; Esc on a song goes back to the lists and the music plays on |
| Esc held for 3 s | leave ZLC |
| Backspace | from the start |
| Tab | menu with everything below |
| `v`, Shift+V | next subtitles; show or hide them |
| `b` | next audio track |
| `g` / Shift+H, `j` / `k` | subtitles earlier / later, sound earlier / later |
| `+` / `-`, `]` / `[`, `=` | faster / slower, a little faster / slower, normal (on a live channel `+` and `-` are the volume) |
| `e` | next picture |
| `a`, Shift+C, Shift+Z / Shift+X, `d` | aspect ratio, crop, zoom in / out, deinterlace |
| `l`, `r`, Shift+L | repeat, random order, loop from A to B |
| Shift+N / Shift+P, Ctrl+T | next / previous chapter, go to a time |
| Shift+S, Shift+R | save the picture, record a stream |
| Shift+F or `o` | HDMI monitor or this screen |
| `m`, `t`, `u`, `q`, `h` | mute, time and title, equalizer, queue, keep in favorites |

| In lists | |
|---|---|
| 1 to 8 | the entries on the left of the first page |
| `/` or Tab | search in the list |
| `g`, `s` | choose a category, sort |
| `h`, `a`, `p` | keep in favorites, add to the queue, play all |
| `r` | read again |
| `e` on a drive | eject it |
| Space | back to what plays |
| Ctrl+N, Ctrl+Q | open an address, quit |

To type Arabic in a box, press Shift+Space.

## USB drives

- FAT, exFAT, NTFS and ext4 work. The Host / Slave switch on the left side has to be on **Host**.
- A USB stick runs from the Zero alone. For an **SSD or a hard disk use a powered USB hub**: they can draw more than a
  USB 2.0 port has to give (500 mA), above all when they start, and then vanish in the middle of a film or make the Zero restart.
  M5Stack gives no figure for the port ([specifications](https://docs.m5stack.com/en/CardputerZero)).
- Eject a drive with `e` in **Browse** before you pull it out. ZLC only reads from drives, but the system may not have finished.
- ZLC mounts drives through `udisks2`, and with `sudo` where that is not allowed and sudo needs no password.
  If neither works, the drive is listed with the reason.

## Free channels

**Network → Free channels by country** reads the public lists of [iptv-org](https://github.com/iptv-org/iptv) when you open
it. ZLC contains no channels and does not run or check any: some are off at times, and those marked
`[Geo-blocked]` play only in their own country.

## HDMI and speed

Playback on the monitor started as a copy of [IPTV SmartZeros](../iptv/#hdmi-output): a window of its own, black between videos, and
the choice of the right sound output. The Zero has only 64 MB of graphics memory, and a 1920x1200 desktop takes a third of
it. So unless the desktop shows pictures straight from the 3D chip, the processor draws them (864x540, or 576x360 when it
cannot keep up), which needs none of it. `ZLC_HDMI_WINDOW=copy` lets the chip draw, `plain` never does. **Settings → Play videos on** is *auto* by default.

The Zero decodes films up to 720p H.264 well. 1080p and HEVC may drop pictures; **Settings → Hardware decoding** can
help with 1080p H.264, but needs 24 MB of free graphics memory and can hang; ZLC then goes on without it.

## Files

Settings, history and the log are in `~/.config/zlc`, pictures of the films in `~/.cache/zlc`. Saved pictures go to
`~/Pictures`, recordings to `~/Videos`, saved playlists to `~/Playlists`.

## Build

```sh
sudo apt install cmake ninja-build g++ libsdl2-dev libfreetype-dev libcurl4-openssl-dev libmpv-dev nlohmann-json3-dev
cmake -S . -B build -G Ninja && cmake --build build
./build/zlc_tests                  # unit tests
./build/zlc film.mkv               # simulator; without a file it opens the first page
scripts/build-deb.sh               # arm64 package in dist/, cross-built on Ubuntu 24.04
```

`tools/demo-media.sh` makes films and songs to try, `tools/screenshots.sh` takes the pictures above, `tools/stress.sh`
presses random keys under the sanitizers, and `vm-test.sh` plays from the card in the
[test VM](../test-env/). `tools/hdmi-check.sh`, run on the Zero while a film plays on a monitor, collects what to look at
when picture or sound are wrong.

| Folder | What is in it |
|---|---|
| `src/media` | files, playlists, USB drives, pictures and facts of files (in a process of its own, so a broken file cannot take the app down) |
| `src/player`, `src/tv` | libmpv, HDMI output, the window on the monitor (shared with IPTV SmartZeros) |
| `src/ui` | the playback logic and queue (`app.cpp`) and the pages (`screens/`) |
| `src/store`, `src/net`, `src/platform`, `src/core` | settings and history, downloads, screen and keyboard, helpers |

## License

MIT, see [LICENSE](LICENSE). Libraries, fonts and lists: [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
