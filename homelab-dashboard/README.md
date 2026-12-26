# LabDash: homelab dashboard for the Cardputer Zero

<img src="screenshots/dashboard.png" width="320" alt="LabDash dashboard"> <img src="screenshots/setup-proxmox.png" width="320" alt="Adding Proxmox on the device">
<img src="screenshots/detail-truenas.png" width="320" alt="TrueNAS detail"> <img src="screenshots/detail-home.png" width="320" alt="Home Assistant overview">

LabDash shows the state of your homelab on the 320x170 screen of the M5Stack Cardputer Zero.
Each service is a tile with a green, yellow or red bar, its main number and one line of detail.
Open a tile for everything behind it: every monitor, container, guest, download or sensor.

Not an official app of any of the services below.

## Install

**Version 0.2.0**, not in the Cardputer Zero store, available here. Paste this into a terminal on the device:

```sh
curl -fLo /tmp/labdash.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/labdash_0.2.0_arm64.deb && sudo apt install -y /tmp/labdash.deb
```

The same command updates an older version.

## Widgets

| `type` | Service | Tile shows | Detail | Keys |
|---|---|---|---|---|
| `pihole` | Pi-hole v6 (`"api_version": 5` for v5) | % blocked | queries, blocklist, clients | P pause 5 min, O pause 1 h, E enable |
| `adguard` | AdGuard Home | % blocked | queries, avg. response, version | P / O / E like Pi-hole |
| `uptime_kuma` | Uptime Kuma status page | 7/8 up | each monitor: ping, 24 h uptime, error | |
| `proxmox` | Proxmox VE (API token) | cluster CPU | nodes, VMs/CTs, storage use | |
| `truenas` | TrueNAS 25.04+ (websocket API, API key) | 5/6 apps running | alerts, pools (health, use), every app with version and updates, uptime | |
| `docker` | Docker Engine API (TCP, socket proxy or `unix://`) | 10/11 running | each container's status, health | |
| `sonarr` `radarr` `lidarr` `readarr` | Servarr | queue size | queue items with % and ETA, health warnings | |
| `prowlarr` | Prowlarr | working indexers | failing indexers, health | |
| `qbittorrent` | qBittorrent WebUI | download speed | active torrents | A alt speed limits |
| `jellyseerr` `overseerr` | Jellyseerr / Overseerr | pending requests | request counts, version | |
| `homeassistant` | Home Assistant | open doors/windows, or lights on (overview); first entity's state (with `entities`) | overview: open doors and windows, unlocked locks, updates, people, thermostats, lights on. Or every listed entity | |
| `http` | any URL | status + response time, or a JSON value | | |
| `tcp` | any host:port | open + connect time | | |

Health: green is fine, yellow needs a look (paused blocking, unhealthy container, health warning,
storage above 90%), red is down or unreachable. The header counts tiles per colour.
Each widget polls on its own thread, so one slow host never freezes the others.

## Keys

| Key | Action |
|---|---|
| Arrows (fn+F X Z C; the plain letters work too) | move |
| Enter | open the widget |
| Esc | back, quit on the dashboard |
| Tab, 1-9 | next page, jump to a page |
| R | refresh now |
| L | grid (6 tiles) or list (7 rows) |
| T | dark or light theme |
| S | Services: add, edit or delete Proxmox, Home Assistant, TrueNAS |
| H or ? | help |

Actions that change something (pausing blocking) ask you to press the key twice.

## Setup

### On the device (Proxmox, Home Assistant, TrueNAS)

1. Install LabDash from the Store (or `sudo apt install ./labdash_*.deb`) and start it.
2. Press **Enter** on the first screen (or **S** on the dashboard later), pick the service, and fill
   in the address and your user name and password. Only the address is needed in full:
   `192.168.1.10` becomes `https://192.168.1.10:8006` for Proxmox, `homeassistant.local` becomes
   `http://homeassistant.local:8123`, and TrueNAS uses `https://`.
3. Press **Connect**. If your account has two-factor sign-in, LabDash asks for the code.

LabDash signs in once and then keeps only a token, never your password:

| Service | What LabDash creates |
|---|---|
| Proxmox VE | API token `user@realm!labdash-<device>`, privilege separated, with the read-only **PVEAuditor** role. If your user may not hand out roles, the token gets your user's rights instead (the screen says so). |
| Home Assistant | A long-lived access token "LabDash (...)" (Profile > Security lists it; delete it there to revoke). Shows the whole-home overview, or press **P** after connecting to pick favourite entities. |
| TrueNAS | An API key "LabDash ..." for your user (Credentials > API keys). TrueNAS revokes API keys used over plain HTTP, so keep `https://`. |

You can also paste an existing token or key: switch "Sign in with" to *API token*, *Token* or
*API key*. "Certificate: Accept self-signed" (the default) is for the self-signed certificates
Proxmox and TrueNAS ship with; choose *Must be valid* when the server has a real certificate.

The **Services** screen lists what you added: Enter edits (sign in again), Del twice deletes (the
token stays on the server until you delete it there). Over SSH the same works as questions:
`labdash --add proxmox` (or `homeassistant`, `truenas`).

Services added on the device are saved in `~/.config/labdash/services.json` (mode 600). LabDash
never rewrites your `config.json`.

### With a config file (every other service)

Pi-hole, AdGuard, Docker, Uptime Kuma, the *arr apps and the rest are set up in a JSON file:

```sh
mkdir -p ~/.config/labdash
cp /usr/share/labdash/config.example.json ~/.config/labdash/config.json
nano ~/.config/labdash/config.json
```

The config is JSON with comments allowed. LabDash looks for it in `$LABDASH_CONFIG`,
`~/.config/labdash/config.json`, then `/etc/labdash/config.json`, and adds the services from
`services.json` after its widgets. A widget with a mistake shows as a red "config error" tile that
says what is missing. See [config/config.example.json](config/config.example.json) for every option.

Credentials stay in those files on the device (`chmod 600` them). Prefer read-only access where the
service offers it: a Proxmox token with the PVEAuditor role, a docker-socket-proxy with only
`CONTAINERS=1`, a Pi-hole app password.

## Build

Simulator (Linux; macOS works the same with Homebrew packages):

```sh
sudo apt install build-essential cmake ninja-build libsdl2-dev libfreetype-dev libcurl4-openssl-dev
cmake -S . -B build/sim -G Ninja -DUSE_DESKTOP=ON
cmake --build build/sim
./build/sim/labdash_tests
./build/sim/labdash --demo                     # sample data
python3 tools/mock_server.py &                 # fake services over real HTTP and websockets
./build/sim/labdash --config tools/mock-config.json
./build/sim/labdash --add proxmox              # address http://127.0.0.1:8099/pve, root / secret
```

Device package (arm64 Debian 13, in Docker):

```sh
scripts/build-deb.sh dist      # -> dist/labdash_0.2.0_arm64.deb
```

Store screenshots: `LABDASH_HEADLESS=1 ./build/sim/labdash --screenshots out/` writes 320x170
images of the demo (convert the `.ppm` files to PNG).

## Layout

- `src/core/`: config, HTTP (libcurl), a small websocket client (on libcurl's connection, for
  TrueNAS and Home Assistant), the poller, the sign-in flows (`services.cpp`), and one file per
  service in `widgets/`. No LVGL, so it is unit tested on any machine (`tests/`).
- `src/app/`: LVGL UI (`ui.cpp` dashboard, `wizard.cpp` Services screens), keyboard map, SDL and
  framebuffer platforms.
- `assets/demo/`: sample API answers (regenerate with `tools/make_demo_data.py`). The demo mode,
  the tests and the mock server all use them.

Adding a service: write `src/core/widgets/<name>.cpp` with a `Widget` subclass (`fetch` returns a
`WidgetState`), register it in `src/core/widget.cpp`, add sample answers and a test.

## Publish

`app-builder.json` holds the Store listing. Build the .deb, then
`czdev login` and `czdev publish --deb dist/labdash_0.2.0_arm64.deb`. The first release needs a
short video of the app on a real device in the Store PR.

## Changes

- 0.2.0: add Proxmox, Home Assistant and TrueNAS on the device by signing in (2FA supported);
  LabDash creates its own token or key. New TrueNAS widget (apps, pools, alerts) over the
  websocket API. Home Assistant shows a whole-home overview when no entities are listed.
  `labdash --add` for SSH.
- 0.1.0: first release.

## License

MIT. Fonts: DejaVu (see `assets/fonts/LICENSE-DejaVu.txt`). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
