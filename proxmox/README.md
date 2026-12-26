# ProxZero: a Proxmox VE client for the Cardputer Zero

**Version 0.1.0**, in the Cardputer Zero store. [Install](#install)

Manage your **Proxmox VE** servers and clusters from the M5Stack Cardputer Zero (320x170 screen, 46-key
keyboard): see how nodes and guests are doing, start and stop VMs and containers, open a shell or a VM's
screen, watch graphs and tasks, and take backups and snapshots. It covers the everyday parts of the Proxmox
web GUI and the Proxmox mobile app.

<p>
<img src="screenshots/02-summary.png" width="320"> <img src="screenshots/03-guests.png" width="320">
<img src="screenshots/04-guest.png" width="320"> <img src="screenshots/05-graph.png" width="320">
<img src="screenshots/10-shell.png" width="320"> <img src="screenshots/07-backups.png" width="320">
</p>

(Screenshots from the built-in demo cluster; names and numbers are made up.)

## Install

From the store app on the Cardputer Zero: search for **ProxZero**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/proxzero.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/proxzero_0.1.0_arm64.deb && sudo apt install -y /tmp/proxzero.deb
```

The same command updates an older version.

## Not affiliated

ProxZero is an unofficial, independent app that talks to the public Proxmox VE API. It is not affiliated with
or endorsed by Proxmox Server Solutions GmbH. Proxmox is a registered trademark of Proxmox Server Solutions GmbH.

## Features

- **Servers**: as many as you like, each a host name or IP (port 8006 is added; a full `https://` URL is used
  as written, for reverse proxies).
  - Sign in with a **user and password** in any realm (`pam`, `pve`, LDAP, AD).
  - **Two-factor sign-in** is supported: TOTP authenticator codes, recovery keys and Yubico OTP.
  - You can also sign in with an **API token** (`user@realm!name` + secret).
  - Tickets are renewed by themselves, so a restart within two hours needs no new sign-in or code.
  - The last server opens at start.
- **Self-signed certificates**: the app shows the certificate's SHA-256 fingerprint, the same one the web UI shows
  under *node > System > Certificates*. Once you accept it, it pins that exact key, and a changed certificate is
  refused until you accept it again.
- **Datacenter**: tabs Summary, Guests, Nodes, Storage, Tasks.
  - **Summary** shows CPU, memory and storage meters for the cluster, quorum, nodes online, running guests and
    failed tasks.
  - **Guests** has a filter that cycles all / VMs / containers / running / stopped.
  - **Cluster log** opens with `L`.
- **VMs and containers**:
  - Live CPU, memory, disk and network figures, uptime, HA state and tags.
  - Power: start, shutdown, reboot, stop, reset, pause/suspend, resume and hibernate.
  - Graphs, snapshots, backups, task history and the hardware/config view.
  - Migrate (online), clone (linked or full, next free ID), convert to template, and destroy (you type the ID
    to confirm).
- **Consoles**:
  - **Shell** on a node, the **console** of a container and the **serial console** of a VM. These use a built-in
    VT100/xterm terminal with colours and scroll-back, and are enough for `top`, `htop`, `nano`, `vim` and `apt`.
  - The **VM screen** uses noVNC's protocol: scaled to fit, or 2x zoom with a movable view, and Ctrl+Alt+Del.
- **Graphs** (RRD): CPU, memory, network, disk IO and node load, over an hour, day, week, month or year,
  as average or maximum.
- **Nodes**:
  - Status: CPU, memory, swap, root disk, load, IO wait, kernel, PVE version and CPU model.
  - Shell, services (start, stop, restart) and updates (refresh the package list).
  - The system journal, storage, guests on the node, and reboot or shutdown.
- **Storage**: usage, plus content filtered by backups, ISO images, CT templates or disks.
  - Restore a backup over its guest or as a new one.
  - Delete volumes, and see backup notes and protection.
- **Backups**: back up now (storage, snapshot/suspend/stop mode, compression, notes, protected), list, restore and
  delete.
- **Snapshots**: create (with or without RAM), roll back and delete.
- **Tasks**: cluster or node task lists, an errors-only filter, the live task log and stopping a running task.
  Every action you start is followed and reported when it ends.
- **Settings**: refresh interval, ask before actions, 24-hour clock, show templates.

Not included (use the web GUI for these): creating new VMs or containers, editing hardware, firewall, users and
permissions, HA groups, Ceph and SDN management. Security keys (WebAuthn/U2F) can't be used as a second factor
from the device; use TOTP or a recovery key, or an API token.

## Keys

The Cardputer Zero has no arrow keys without fn, so outside text fields **F X Z C** work as Up, Down, Left,
Right (like the other apps of this repo).

| Where | Keys |
|---|---|
| Everywhere | Enter open/choose, Esc back, R refresh |
| Server list | A add, E edit, D delete, S settings, T try the demo cluster, Esc twice quit |
| Datacenter | Left/Right or 1-5 tabs, Tab guest filter, L cluster log, S settings, Esc sign out |
| Graphs | Left/Right metric, Up/Down time frame, Tab or M average/maximum |
| Tasks | E errors only; in a task log S stops the task |
| Snapshots / backups | N new snapshot, B back up now |
| Storage | Tab content filter |
| Updates | U refresh the package list |
| Shell / console | every key goes to the server (Ctrl+letter too); **fn+Q leaves**, fn+W / fn+E scroll back |
| VM screen | fn+Q leaves, fn+E zoom, fn+W move the zoomed view, fn+S Ctrl+Alt+Del |
| Forms | Up/Down move, Left/Right change a choice, Enter next field (Enter in a password or code field signs in) |

## Setting up the Proxmox side

A password sign-in with `root@pam` works for everything. For a safer setup:

1. In the web GUI, open *Datacenter > Permissions > API Tokens > Add*, choose the user (for example
   `root@pam`) and a token ID (`cardputer`).
2. Leave *Privilege Separation* on and give the token a role, for example `PVEVMAdmin` on `/vms`, plus
   `PVEAuditor` on `/` to see nodes and storage.
3. In ProxZero, add the server with *Sign in with: API token*, token ID `root@pam!cardputer`, and the secret.

The node shell needs `Sys.Console` (root or an admin role); without it the other screens still work.

## Try it without a server

Press **T** on the server list for a demo cluster that the app answers by itself: three nodes (one offline),
VMs, containers, storage, backups, snapshots, tasks, graphs, a pretend shell and VM screen. In the simulator,
`PROXZERO_DEMO=1` also adds a self-signed server (password `demo`) and a 2FA one (user `tfa`, realm `pve`,
password `demo`, code `123456`).

## Build

Requirements: CMake 3.25+, a C++17 compiler, libcurl, OpenSSL, zlib, FreeType, SDL2 (simulator only).
LVGL 9.5 is fetched by CMake.

```sh
# Simulator (SDL window, 3x zoom) and unit tests
cmake -S . -B build/sim && cmake --build build/sim -j
./build/sim/proxzero_tests
PROXZERO_DEMO=1 ./build/sim/proxzero

# arm64 .deb for the device (cross build from Ubuntu 24.04 x86_64; makes a sysroot on first run)
scripts/build-deb.sh            # -> dist/proxzero_<version>_arm64.deb

# Store screenshots from the demo cluster
tools/screenshots.sh
```

To install your own build, copy it to the device and run `sudo apt install ./proxzero_0.1.0_arm64.deb`. It appears in the launcher as ProxZero.
Settings, the saved sign-in and logs are in `~/.config/proxzero/` (files mode 0600). Passwords are only stored
when you tick *Remember*; tokens and tickets are stored so the app can reconnect.

Environment variables: `PROXZERO_DEMO=1` demo servers, `PROXZERO_HOME` settings folder,
`PROXZERO_NO_AUTOCONNECT=1` stay on the server list, `PROXZERO_SCRIPT` / `PROXZERO_SHOT_DIR` scripted runs and
screenshots (see `src/ui/script.h`).

## Layout

| Path | What |
|---|---|
| `src/pve/client.*` | Proxmox API client: sign-in, tickets, TFA, tokens, typed calls, parsers |
| `src/pve/console.*`, `term.*`, `rfb.*` | termproxy/vncproxy sessions, the terminal emulator, the VNC client |
| `src/net/` | libcurl HTTP with certificate pinning, websocket client, TLS helpers |
| `src/demo/` | the in-app demo cluster, its shell and VM screen |
| `src/ui/` | LVGL screens, forms, widgets, navigation |
| `tests/tests.cpp` | unit tests (terminal, VNC/DES, websocket frames, API flows against the demo) |

## Status

Version 0.1.0 was tested with the simulator, the unit tests and the demo cluster, and runs on the device. It has **not
been confirmed on a real Proxmox server yet**; please report what breaks (the log is `~/.config/proxzero/proxzero.log`).
