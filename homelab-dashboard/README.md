# LabDash: homelab dashboard for the Cardputer Zero

<img src="screenshots/overview.png" width="320" alt="The whole lab on one screen"> <img src="screenshots/graphs-proxmox.png" width="320" alt="Proxmox graphs">
<img src="screenshots/detail-wazuh.png" width="320" alt="Wazuh detail"> <img src="screenshots/detail-jellyfin.png" width="320" alt="Jellyfin detail">

LabDash shows the state of your homelab on the 320x170 screen of the M5Stack Cardputer Zero.
It opens on the **lab overview**: every service with its health and main number, and under them what
needs you now, worst first (a server that is down, a failed backup, an outdated agent, a full pool, an
open door). Open a line for everything behind it, and press **G** there for graphs.
The **tiles** (Tab) show more of each service at once.

Proxmox, Home Assistant, TrueNAS, Jellyfin, Wazuh and Hermes Agent are added on the device by signing in.

Not an official app of any of the services below.

## Install

**Version 0.3.0**, not in the Cardputer Zero store, available here. Paste this into a terminal on the device:

```sh
curl -fLo /tmp/labdash.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/bc8a8094ec96b3b8f27f3e0f878de9397f0551d1/dist/labdash_0.3.0_arm64.deb && sudo apt install -y /tmp/labdash.deb
```

The same command updates an older version.

## Widgets

| `type` | Service | Tile shows | Detail | Keys |
|---|---|---|---|---|
| `pihole` | Pi-hole v6 (`"api_version": 5` for v5) | % blocked | queries, blocklist, clients | P pause 5 min, O pause 1 h, E enable |
| `adguard` | AdGuard Home | % blocked | queries, avg. response, version | P / O / E like Pi-hole |
| `uptime_kuma` | Uptime Kuma status page | 7/8 up | each monitor: ping, 24 h uptime, error | |
| `proxmox` | Proxmox VE (API token) | cluster CPU | nodes, VMs/CTs, storage use, tasks and backups that failed in the last 24 h | G CPU and memory of each node, 24 h |
| `truenas` | TrueNAS 25.04+ (websocket API, API key) | 5/6 apps running | alerts, pools (health, use), every app with version and updates, CPU, memory, disk temperatures, uptime | G CPU and memory, 24 h |
| `docker` | Docker Engine API (TCP, socket proxy or `unix://`) | 10/11 running | each container's status, health | |
| `sonarr` `radarr` `lidarr` `readarr` | Servarr | queue size | queue items with % and ETA, health warnings | |
| `prowlarr` | Prowlarr | working indexers | failing indexers, health | |
| `qbittorrent` | qBittorrent WebUI | download speed | active torrents | A alt speed limits |
| `jellyseerr` `overseerr` | Jellyseerr / Overseerr | pending requests | request counts, version | |
| `homeassistant` | Home Assistant | open doors/windows, or lights on (overview); first entity's state (with `entities`) | overview: open doors and windows, unlocked locks, updates, alarms, low batteries, people, thermostats, lights on. Or every listed entity | G up to four number sensors, 24 h |
| `jellyfin` | Jellyfin (10.11+ for disk space) | streams playing | who watches what, on which device, direct or transcoding; failed tasks, library counts, disk space, version | G since LabDash started |
| `wazuh` | Wazuh 4.x and 5.x | agents connected | disconnected agents, alerts of level 12+ (4.x) or high and critical (5.x) in 24 h, open vulnerabilities, every agent | G alerts, 24 h |
| `hermes` | [Hermes Agent](https://github.com/NousResearch/hermes-agent) (API server) | state | components, connected chat platforms, scheduled jobs and failed ones, sessions | G since LabDash started |
| `http` | any URL | status + response time, or a JSON value | | |
| `tcp` | any host:port | open + connect time | | |

Health: green is fine, yellow needs a look (paused blocking, unhealthy container, health warning,
storage above 90%), red is down or unreachable. The header counts services per colour.
Every widget with a number also has a graph of what LabDash has seen since it started.
Each widget polls on its own thread, so one slow host never freezes the others.

## Keys

| Key | Action |
|---|---|
| Arrows (fn+F X Z C; the plain letters work too) | move |
| Enter | open the service |
| G | graphs of the open service |
| Esc | back, quit on the overview |
| Tab, 0, 1-9 | next page, overview, jump to a page of tiles |
| R | refresh now |
| L | grid (6 tiles) or list (7 rows) |
| T | dark or light theme |
| S | Services: add, edit or delete the services you signed in to |
| H or ? | help |

Actions that change something (pausing blocking) ask you to press the key twice.

## Setup

### On the device (Proxmox, Home Assistant, TrueNAS, Jellyfin, Wazuh, Hermes)

1. [Install LabDash](#install) and start it.
2. Press **Enter** on the first screen (or **S** on the overview later), pick the service, and fill
   in the address and your user name and password. Only the address is needed in full:
   `192.168.1.10` becomes `https://192.168.1.10:8006` for Proxmox, `homeassistant.local` becomes
   `http://homeassistant.local:8123`, TrueNAS uses `https://`, Jellyfin port 8096, Wazuh 55000 and Hermes 8642.
3. Press **Connect**. If your account has two-factor sign-in, LabDash asks for the code.

LabDash signs in once and then keeps only what it made, never the password you typed
(unless you choose *Use this one* for Wazuh):

| Service | What LabDash creates |
|---|---|
| Proxmox VE | API token `user@realm!labdash-<device>`, privilege separated, with the read-only **PVEAuditor** role. If your user may not hand out roles, the token gets your user's rights instead (the screen says so). |
| Home Assistant | A long-lived access token "LabDash (...)" (Profile > Security lists it; delete it there to revoke). Shows the whole-home overview, or press **P** after connecting to pick favourite entities. |
| TrueNAS | An API key "LabDash ..." for your user (Credentials > API keys). TrueNAS revokes API keys used over plain HTTP, so keep `https://`. |
| Jellyfin | An API key "LabDash (...)" (Dashboard > API Keys) if you sign in as an administrator. **Jellyfin has no read-only keys**: LabDash only reads, but the key itself can do everything. Any other user works too and sees only their own streams, without the server's tasks. |
| Wazuh | Its own user `labdash-<device>` with a random password and Wazuh's **readonly** role, and the same user in the indexer with a role `labdash_read` that can only read alerts and vulnerabilities. Needs an administrator of both once. Leave the indexer password empty to see agents only. |
| Hermes Agent | Nothing: paste `API_SERVER_KEY` from `~/.hermes/.env`. **The key is not read-only**: whoever has it can run the agent, and LabDash can't get a smaller one. |

You can also paste an existing token or key: switch "Sign in with" to *API token*, *Token* or
*API key*. "Certificate: Accept self-signed" (the default) is for the self-signed certificates
Proxmox, TrueNAS and Wazuh ship with; choose *Must be valid* when the server has a real certificate.

Two of them may need a setting on the server first:

- **Wazuh alerts** are in the indexer, port 9200. If it only listens on `127.0.0.1` (check
  `network.host` in `/etc/wazuh-indexer/opensearch.yml`), LabDash can't reach it from the network.
- **Hermes** serves its API only when `API_SERVER_ENABLED=true`, and to other machines only with
  `API_SERVER_HOST=0.0.0.0` in `~/.hermes/.env`. Keep it inside your own network.

The **Services** screen lists what you added: Enter edits (sign in again), Del twice deletes (the
token or user stays on the server until you delete it there). Over SSH the same works as questions:
`labdash --add proxmox` (or `homeassistant`, `truenas`, `jellyfin`, `wazuh`, `hermes`).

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
says what is missing. `"start": "tiles"` opens on the tiles instead of the overview. See [config/config.example.json](config/config.example.json) for every option.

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
scripts/build-deb.sh dist      # -> dist/labdash_0.3.0_arm64.deb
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
`czdev login` and `czdev publish --deb dist/labdash_0.3.0_arm64.deb`. The first release needs a
short video of the app on a real device in the Store PR.

## Changes

- 0.3.0: the lab overview, which says what needs attention across all services; graphs (24 hours from
  Proxmox, TrueNAS, Home Assistant and Wazuh); Jellyfin, Wazuh and Hermes Agent, added on the device.
  Proxmox shows failed tasks and backups, TrueNAS CPU, memory and disk temperatures, Home Assistant
  alarms and low batteries.
- 0.2.0: add Proxmox, Home Assistant and TrueNAS on the device by signing in (2FA supported);
  LabDash creates its own token or key. New TrueNAS widget (apps, pools, alerts) over the
  websocket API. Home Assistant shows a whole-home overview when no entities are listed.
  `labdash --add` for SSH.
- 0.1.0: first release.

## License

MIT. Fonts: DejaVu (see `assets/fonts/LICENSE-DejaVu.txt`). See [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
