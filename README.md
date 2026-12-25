# Cardputer Zero apps

Unofficial, open source apps and games for the [M5Stack Cardputer Zero](https://github.com/CardputerZero).
Not affiliated with M5Stack.

<p>
<img src="podshelf/screenshots/4-player.png" width="260" alt="PodShelf"> <img src="jellyfin/screenshots/03-home.png" width="260" alt="Finch"> <img src="proxmox/screenshots/02-summary.png" width="260" alt="ProxZero">
<img src="cardping/screenshots/01-play.png" width="260" alt="CardPing"> <img src="beyond-earth/screenshots/04-map.png" width="260" alt="Beyond Earth"> <img src="soccer/screenshots/01-play.png" width="260" alt="ZeroKick">
</p>

## Apps

Each app has its own folder, and its README explains the keys and features.

### Media

| App | What it does | Folder | Get it |
|---|---|---|---|
| **PodShelf** | Podcasts and Audiobookshelf player with offline downloads | [`podshelf/`](podshelf/) | Store |
| **Finch** | Jellyfin client for films, shows and music, on the screen or HDMI | [`jellyfin/`](jellyfin/) | Store |
| **IPTV SmartZeros** | Live TV, guide, films and series from your own Xtream or M3U provider | [`iptv/`](iptv/) | Store |
| **ZLC** | Media player with VLC's keys for files on the SD card or a USB drive, playlists, streams and free channels by country, on the screen or HDMI | [`zlc/`](zlc/) | [`dist/`](dist/) |
| **CloudStream ZR** | Films and series from sources you choose; reads CloudStream repositories (unofficial) | [`cloudstream-zr/`](cloudstream-zr/) | [`dist/`](dist/) |

### Games

| App | What it does | Folder | Get it |
|---|---|---|---|
| **CardPing** | Ping pong over Wi-Fi, also against a Cardputer or Cardputer ADV, or solo | [`cardping/`](cardping/) | Store |
| **Beyond Earth** | A living civilization, from the first towns to Mars, in four eras | [`beyond-earth/`](beyond-earth/) | Store |
| **Dirt Duel** | Turn-based tank battles with 20 weapons: over Wi-Fi, on one device or solo | [`dirt-duel/`](dirt-duel/) | [`dist/`](dist/), store review pending |
| **ZeroKick** | Six-a-side football in 3D, solo, two on one Zero or over Wi-Fi, with controllers and HDMI | [`soccer/`](soccer/) | [`dist/`](dist/), store review pending |

### Tools

| App | What it does | Folder | Get it |
|---|---|---|---|
| **ProxZero** | Manage Proxmox VE: VMs, containers, consoles, backups and snapshots | [`proxmox/`](proxmox/) | Store |
| **KeeZero** | KeePass password manager with editing, 2FA codes and a web console | [`keepass/`](keepass/) | Store |
| **ZeroShark** | Wireshark-style packet capture that saves `.pcap` to SD card or USB | [`zeroshark/`](zeroshark/) | Store |
| **FieldRack** | Modbus and PROFINET simulator: plays a device or a controller over Ethernet or RS-485, with your own signal list | [`fieldrack/`](fieldrack/) | [`dist/`](dist/) |
| **LabDash** | Homelab dashboard: Pi-hole, Proxmox, Docker, Home Assistant, TrueNAS and more | [`homelab-dashboard/`](homelab-dashboard/) | [`dist/`](dist/) |
| **ZeroLink** | Phone companion for Android, and for iPhone in the browser: Wi-Fi setup, app installs, files and device info | [`companion/`](companion/) | [`dist/`](dist/), with the [Android app](https://github.com/Moo93egy/cardputer-zero-apps/raw/main/dist/ZeroLink.apk) |

## Install

**From the store:** open the store app on the Cardputer Zero and search for the app's name.

**From here:** [`dist/`](dist/) has the newest package of every app. Open the file you want, copy the link of its
*Download raw file* button, then on the device:

```sh
curl -fLo /tmp/app.deb "<link>" && sudo apt install -y /tmp/app.deb
```

## What else is in the repository

| Folder | What it holds |
|---|---|
| [`dist/`](dist/) | The newest `.deb` of every app, the ZeroLink APK, a ZeroKick graphics test, and `SHA256SUMS` |
| [`test-env/`](test-env/) | An emulated Cardputer Zero that installs, runs and checks the packages |
| [`store/`](store/) | How the apps are published to the store, and the script that does it |
| [`shared/`](shared/) | The Arabic keyboard code that several apps carry a copy of |

## For developers

- Every app folder is self-contained: sources, `app-builder.json` (store listing), `README.md`, `LICENSE`,
  `screenshots/`, and `scripts/build-deb.sh`, which builds the arm64 `.deb` into `<app>/dist/`.
- Most apps are C++ with CMake, and most of the non-game ones use LVGL 9.5. ZeroLink is Go and Kotlin.
- Folder names stay as they are, also where they differ from the app's name, because the store and posts link to them.
- When a new version goes into `dist/`, remove the old `.deb` and update `SHA256SUMS`.
- `test-env/setup.sh` once, then `test-env/test-app.sh <folder>`, checks a package before publishing. CI does the same
  for every app.

## License

MIT, see [LICENSE](LICENSE). Bundled fonts and libraries are listed in each app's `THIRD_PARTY_NOTICES.md`.
