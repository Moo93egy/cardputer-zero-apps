# Cardputer Zero apps

Unofficial apps for the [M5Stack Cardputer Zero](https://github.com/CardputerZero), one folder per app.
Each app builds an arm64 `.deb` and is published to the on-device Store with
[`czdev publish`](https://github.com/CardputerZero/AppBuilder).

| Folder | App | What it does | Status |
|---|---|---|---|
| [`podshelf/`](podshelf/) | PodShelf | Podcasts and Audiobookshelf player | In development |
| [`jellyfin/`](jellyfin/) | Finch | Jellyfin videos and music | In development |
| [`homelab-dashboard/`](homelab-dashboard/) | LabDash | Homelab dashboard: Pi-hole, Proxmox, Docker, Uptime Kuma, *arr and more | In development |
| [`keepass/`](keepass/) | KeeZero | Read-only KeePass (KDBX) viewer with TOTP codes | Ready for device testing |
| [`zeroshark/`](zeroshark/) | ZeroShark | Packet capture and analyzer (Wireshark-style), .pcap to SD card or USB drive | Ready for device testing |
| [`cardping/`](cardping/) | CardPing | Ping pong over Wi-Fi, also against a Cardputer ADV, or solo against the computer | Ready for device testing |
| [`beyond-earth/`](beyond-earth/) | Beyond Earth | Living civilization game, from the first towns to Mars, in four eras | Ready for device testing |
| [`dirt-duel/`](dirt-duel/) | Dirt Duel | Turn-based tank battles with 20 weapons: over Wi-Fi, on one device, or against the computer | Ready for device testing |
| [`soccer/`](soccer/) | ZeroKick | Six-a-side football in 3D: 30 countries, 5 clubs, against the computer or another Zero over Wi-Fi, with controllers and HDMI | Ready for device testing |
| [`companion/`](companion/) | ZeroLink | Android companion app (pairing, Wi-Fi setup, store, file sharing, device info) and its device service | Ready for device testing |

## Conventions

- Each app folder is self-contained: its own `CMakeLists.txt` (or other build), `app-builder.json`
  (store listing), `README.md`, and build scripts.
- Apps follow the CardputerZero Template stack where it fits: C++17, LVGL 9.5, FreeType, SDL2 desktop simulator.
- Store package names and share codes must be unique across the whole Store.

## Testing before publishing

[`test-env/`](test-env/) runs each app's arm64 `.deb` in an emulated Cardputer Zero
(QEMU, 320×170 screen, keyboard) and checks it against the Store rules:
`test-env/setup.sh` once, then `test-env/test-app.sh <app>`. CI does the same for every app.
