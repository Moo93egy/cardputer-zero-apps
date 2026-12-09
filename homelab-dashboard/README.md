# LabDash: homelab dashboard for the Cardputer Zero

<img src="screenshots/dashboard.png" width="320" alt="LabDash dashboard"> <img src="screenshots/detail-uptime.png" width="320" alt="Uptime Kuma detail">

LabDash shows the state of your homelab on the 320x170 screen of the M5Stack Cardputer Zero.
Each service is a tile with a green, yellow or red bar, its main number and one line of detail.
Open a tile for everything behind it: every monitor, container, guest, download or sensor.

Not an official app of any of the services below.

## Widgets

| `type` | Service | Tile shows | Detail | Keys |
|---|---|---|---|---|
| `pihole` | Pi-hole v6 (`"api_version": 5` for v5) | % blocked | queries, blocklist, clients | P pause 5 min, O pause 1 h, E enable |
| `adguard` | AdGuard Home | % blocked | queries, avg. response, version | P / O / E like Pi-hole |
| `uptime_kuma` | Uptime Kuma status page | 7/8 up | each monitor: ping, 24 h uptime, error | |
| `proxmox` | Proxmox VE (API token) | cluster CPU | nodes, VMs/CTs, storage use | |
| `docker` | Docker Engine API (TCP, socket proxy or `unix://`) | 10/11 running | each container's status, health | |
| `sonarr` `radarr` `lidarr` `readarr` | Servarr | queue size | queue items with % and ETA, health warnings | |
| `prowlarr` | Prowlarr | working indexers | failing indexers, health | |
| `qbittorrent` | qBittorrent WebUI | download speed | active torrents | A alt speed limits |
| `jellyseerr` `overseerr` | Jellyseerr / Overseerr | pending requests | request counts, version | |
| `homeassistant` | Home Assistant | first entity's state | every listed entity | |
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
| H or ? | help |

Actions that change something (pausing blocking) ask you to press the key twice.

## Setup

1. Install LabDash from the Store (or `sudo apt install ./labdash_*.deb`).
2. Start it. Without a config it shows where to put one, and **D** opens the demo with sample data.
3. Copy the annotated example and keep the services you have:

   ```sh
   mkdir -p ~/.config/labdash
   cp /usr/share/labdash/config.example.json ~/.config/labdash/config.json
   nano ~/.config/labdash/config.json
   ```

The config is JSON with comments allowed. LabDash looks for it in `$LABDASH_CONFIG`,
`~/.config/labdash/config.json`, then `/etc/labdash/config.json`. A widget with a mistake shows as
a red "config error" tile that says what is missing. See [config/config.example.json](config/config.example.json)
for every option.

Credentials stay in that file on the device (`chmod 600` it). Prefer read-only access where the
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
python3 tools/mock_server.py &                 # fake services over real HTTP
./build/sim/labdash --config tools/mock-config.json
```

Device package (arm64 Debian 13, in Docker):

```sh
tools/build-deb.sh dist      # -> dist/labdash_0.1.0_arm64.deb
```

Store screenshots: `LABDASH_HEADLESS=1 ./build/sim/labdash --screenshots out/` writes 320x170
images of the demo (convert the `.ppm` files to PNG).

## Layout

- `src/core/`: config, HTTP (libcurl), the poller, and one file per service in `widgets/`.
  No LVGL, so it is unit tested on any machine (`tests/`).
- `src/app/`: LVGL UI, keyboard map, SDL and framebuffer platforms.
- `assets/demo/`: sample API answers (regenerate with `tools/make_demo_data.py`). The demo mode,
  the tests and the mock server all use them.

Adding a service: write `src/core/widgets/<name>.cpp` with a `Widget` subclass (`fetch` returns a
`WidgetState`), register it in `src/core/widget.cpp`, add sample answers and a test.

## Publish

`app-builder.json` holds the Store listing. Build the .deb, then
`czdev login` and `czdev publish --deb dist/labdash_0.1.0_arm64.deb`. The first release needs a
short video of the app on a real device in the Store PR.

## License

MIT. Fonts: DejaVu (see `assets/fonts/LICENSE-DejaVu.txt`). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
