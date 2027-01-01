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
| **ZLC** | Media player with VLC's keys for files on the SD card or a USB drive, playlists, streams and free channels by country, on the screen or HDMI | [`zlc/`](zlc/) | [`dist/`](dist/), store review pending |
| **CloudStream ZR** | Films and series from sources you choose; reads CloudStream repositories (unofficial) | [`cloudstream-zr/`](cloudstream-zr/) | [`dist/`](dist/), store review pending |

### Games

| App | What it does | Folder | Get it |
|---|---|---|---|
| **CardPing** | Ping pong over Wi-Fi, also against a Cardputer or Cardputer ADV, or solo | [`cardping/`](cardping/) | Store |
| **Beyond Earth** | A living civilization, from the first towns to Mars, in four eras | [`beyond-earth/`](beyond-earth/) | Store |
| **Dirt Duel** | Turn-based tank battles with 20 weapons: over Wi-Fi, on one device or solo | [`dirt-duel/`](dirt-duel/) | Store |
| **ZeroKick** | Six-a-side football in 3D, solo, two on one Zero or over Wi-Fi, with controllers and HDMI | [`soccer/`](soccer/) | Store |
| **Zero Eleven** | 11-a-side football in 3D with 36 national teams, formations and strategies, solo, two on one Zero or over Wi-Fi | [`zero-eleven/`](zero-eleven/) | Store |

### Tools

| App | What it does | Folder | Get it |
|---|---|---|---|
| **ProxZero** | Manage Proxmox VE: VMs, containers, consoles, backups and snapshots | [`proxmox/`](proxmox/) | Store |
| **KeeZero** | KeePass password manager with editing, 2FA codes and a web console | [`keepass/`](keepass/) | Store |
| **ZeroShark** | Wireshark-style packet capture with Modbus, PROFINET and OPC UA decoding; saves `.pcap` to SD card or USB | [`zeroshark/`](zeroshark/) | Store (0.3.0), 0.4.0 on GitHub |
| **FieldRack** | Modbus, PROFINET and OPC (UA, DA, AE) simulator: plays a device or connects to one over Ethernet or RS-485, with your own signals and values | [`fieldrack/`](fieldrack/) | [`dist/`](dist/) |
| **ZeroRouter** | Router for the Ethernet ports: NAT, firewall, DHCP, VLANs, 1:1 addresses, OSPF, BGP and RIP, with a web page | [`router/`](router/) | [`dist/`](dist/) |
| **Zutty** | Terminal in the manner of PuTTY: USB serial consoles, SSH, Telnet and raw TCP, with saved sessions | [`zutty/`](zutty/) | [`dist/`](dist/) |
| **SiteBox** | The small server for setting up switches and PLCs: DHCP, TFTP and FTP, time (NTP) and syslog on the Ethernet port | [`sitebox/`](sitebox/) | [`dist/`](dist/) |
| **ESP32Flasher** | Writes firmware to ESP32 boards over USB, backs them up, and has a serial monitor | [`esp32flasher/`](esp32flasher/) | [`dist/`](dist/) |
| **LabDash** | The whole homelab on one screen: Proxmox, Home Assistant, TrueNAS, Jellyfin, Wazuh, Hermes Agent, Pi-hole, Docker and more | [`homelab-dashboard/`](homelab-dashboard/) | [`dist/`](dist/) |
| **PortalPass** | Signs in to Wi-Fi networks with a login page and says why it fails | [`portalpass/`](portalpass/) | [`dist/`](dist/) |
| **ZeroLink** | Phone companion for Android, and for iPhone in the browser: Wi-Fi setup, app installs, files and device info | [`companion/`](companion/) | [`dist/`](dist/), with the [Android app](https://github.com/Moo93egy/cardputer-zero-apps/raw/main/dist/ZeroLink.apk) |

## Install

**From the store:** open the store app on the Cardputer Zero and search for the app's name.

**From here:** paste the app's command into a terminal on the Cardputer Zero. The same command updates an older version.

**PodShelf** 0.4.0, also in the store

```sh
curl -fLo /tmp/podshelf.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/podshelf_0.4.0_arm64.deb && sudo apt install -y /tmp/podshelf.deb
```

**Finch** 0.3.1, also in the store

```sh
curl -fLo /tmp/finch-jellyfin.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/finch-jellyfin_0.3.1_arm64.deb && sudo apt install -y /tmp/finch-jellyfin.deb
```

**IPTV SmartZeros** 0.4.2, also in the store

```sh
curl -fLo /tmp/iptv-smartzeros.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/03fac0316b0e2cd2516687a2c4682c3327df44bb/dist/iptv-smartzeros_0.4.2_arm64.deb && sudo apt install -y /tmp/iptv-smartzeros.deb
```

**ZLC** 0.2.1, also in the store

```sh
curl -fLo /tmp/zlc.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/zlc_0.2.1_arm64.deb && sudo apt install -y /tmp/zlc.deb
```

**CloudStream ZR** 0.4.0, store review pending

```sh
curl -fLo /tmp/cloudstream-zr.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/cloudstream-zr_0.4.0_arm64.deb && sudo apt install -y /tmp/cloudstream-zr.deb
```

**CardPing** 0.4.0, also in the store

```sh
curl -fLo /tmp/cardping.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/cardping_0.4.0_arm64.deb && sudo apt install -y /tmp/cardping.deb
```

**Beyond Earth** 0.7.0, also in the store

```sh
curl -fLo /tmp/beyond-earth.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/c3b7a8be273133330a19f7e19e9cb0cc349f44fa/dist/beyond-earth_0.7.0_arm64.deb && sudo apt install -y /tmp/beyond-earth.deb
```

**Dirt Duel** 0.2.0, also in the store

```sh
curl -fLo /tmp/dirt-duel.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/dirt-duel_0.2.0_arm64.deb && sudo apt install -y /tmp/dirt-duel.deb
```

**ZeroKick** 0.8.4, also in the store

```sh
curl -fLo /tmp/zerokick.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/zerokick_0.8.4_arm64.deb && sudo apt install -y /tmp/zerokick.deb
```

**Zero Eleven** 0.5.4, also in the store

```sh
curl -fLo /tmp/zeroeleven.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/38403b792927ab260181f47072145cca789ca059/dist/zeroeleven_0.5.4_arm64.deb && sudo apt install -y /tmp/zeroeleven.deb
```

**ProxZero** 0.1.0, also in the store

```sh
curl -fLo /tmp/proxzero.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/proxzero_0.1.0_arm64.deb && sudo apt install -y /tmp/proxzero.deb
```

**KeeZero** 0.2.0, also in the store

```sh
curl -fLo /tmp/keezero.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/KeeZero_0.2.0_rev1_arm64.deb && sudo apt install -y /tmp/keezero.deb
```

**ZeroShark** 0.4.0 (Modbus, PROFINET, OPC UA, content filters, follow stream, live view in Wireshark); the store has 0.3.0

```sh
curl -fLo /tmp/zeroshark.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/9a07ba4460ab813521a6ee94413cd6a2d8d6dce0/dist/zeroshark_0.4.0_arm64.deb && sudo apt install -y /tmp/zeroshark.deb
```

**ESP32Flasher** 0.1.4, store review pending

```sh
curl -fLo /tmp/esp32flasher.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/68f01afbaf9a9fafb3354061da7de61e44e0a31f/dist/esp32flasher_0.1.4_arm64.deb && sudo apt install -y /tmp/esp32flasher.deb
```

**FieldRack** 0.6.0, store review pending

```sh
curl -fLo /tmp/fieldrack.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/938903922da1415a30420bc780abc2344659114f/dist/fieldrack_0.6.0_arm64.deb && sudo apt install -y /tmp/fieldrack.deb
```

**ZeroRouter** 0.1.1, store review pending

```sh
curl -fLo /tmp/zerorouter.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/e9e327464854cc4d7321335b7aed7a5582692708/dist/zerorouter_0.1.1_arm64.deb && sudo apt install -y /tmp/zerorouter.deb
```

**Zutty** 0.1.1, store review pending

```sh
curl -fLo /tmp/zutty-zero.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/849861fa95e5a22155193dd1de027e06baa4b027/dist/zutty-zero_0.1.1_arm64.deb && sudo apt install -y /tmp/zutty-zero.deb
```

**SiteBox** 0.1.0, only here

```sh
curl -fLo /tmp/sitebox.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/9521ed17c5a22cf0df005969026accedcd9f2281/dist/sitebox_0.1.0_arm64.deb && sudo apt install -y /tmp/sitebox.deb
```

**LabDash** 0.3.0, only here

```sh
curl -fLo /tmp/labdash.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/bc8a8094ec96b3b8f27f3e0f878de9397f0551d1/dist/labdash_0.3.0_arm64.deb && sudo apt install -y /tmp/labdash.deb
```

**PortalPass** 0.1.2, store review pending

```sh
curl -fLo /tmp/portalpass.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/6e6ec2a63545501432ee6692286e58eb6aa06bd2/dist/portalpass_0.1.2_arm64.deb && sudo apt install -y /tmp/portalpass.deb
```

**ZeroLink** 0.6.0, also in the store

```sh
curl -fLo /tmp/zerolink.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/zerolink_0.6.0_arm64.deb && sudo apt install -y /tmp/zerolink.deb
```

ZeroLink also needs its [Android app](companion/#install) on the phone; an iPhone needs none.

## What else is in the repository

| Folder | What it holds |
|---|---|
| [`dist/`](dist/) | The newest `.deb` of every app, the ZeroLink APK, a ZeroKick graphics test, and `SHA256SUMS` |
| [`test-env/`](test-env/) | An emulated Cardputer Zero that installs, runs and checks the packages |
| [`store/`](store/) | How the apps are published to the store, and the script that does it |
| [`shared/`](shared/) | Code that several apps carry a copy of: the Arabic keyboard and the video player for the screen and HDMI |

## For developers

- Every app folder is self-contained: sources, `app-builder.json` (store listing), `README.md`, `LICENSE`,
  `screenshots/`, and `scripts/build-deb.sh`, which builds the arm64 `.deb` into `<app>/dist/`.
- Most apps are C++ with CMake, and most of the non-game ones use LVGL 9.5. ZeroLink is Go and Kotlin.
- Folder names stay as they are, also where they differ from the app's name, because the store and posts link to them.
- When a new version goes into `dist/`, remove the old `.deb` and update `SHA256SUMS`. Then set the new version, store
  status and install command in the app's README and in this one. The commands name a commit on `main` that holds the
  package, so they keep working after the file is replaced.
- `test-env/setup.sh` once, then `test-env/test-app.sh <folder>`, checks a package before publishing. CI does the same
  for every app.

## License

MIT, see [LICENSE](LICENSE). Bundled fonts and libraries are listed in each app's `THIRD_PARTY_NOTICES.md`.
