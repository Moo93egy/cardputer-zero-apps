# SiteBox: the small server for commissioning

**Version 0.1.0**, not in the store. [Install](#install)

SiteBox turns the Cardputer Zero into the server you need on site when you set up switches, PLCs, drives and panels.
Plug a network cable into the Zero and switch on what you need: addresses (DHCP and BOOTP), files (TFTP and FTP), time
(NTP) and messages (syslog). Each has its own switch.

<p>
<img src="screenshots/01-home.png" width="320"> <img src="screenshots/02-addresses.png" width="320">
<img src="screenshots/05-files.png" width="320"> <img src="screenshots/06-transfers.png" width="320">
<img src="screenshots/10-time.png" width="320"> <img src="screenshots/12-messages.png" width="320">
</p>

(Screenshots from the built-in demo; devices and addresses are made up.)

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/sitebox.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/9521ed17c5a22cf0df005969026accedcd9f2281/dist/sitebox_0.1.0_arm64.deb && sudo apt install -y /tmp/sitebox.deb
```

## Use

1. Connect the Zero's Ethernet port to the device or the switch.
2. Open SiteBox, choose a service with Up and Down and press **Space** to switch it on.
3. Press **Enter** to see what it does and to change its settings.

The Zero has the address `192.168.50.1` on the cable while a service is on. Change it under **Ethernet port**. There
the Zero can also take its address from the network's own router; it then hands out none itself.

| Service | On its page |
|---|---|
| **Addresses** (DHCP, BOOTP) | who has which address, with the maker's name. Enter: give a device a name or a fixed address. S: range, how long an address is valid, router, name server, start file |
| **Files** (TFTP, FTP) | the shared folder. A: add from a USB drive. Enter on a file: how a device gets it, copy to USB, delete. T: transfers. S: what devices may store, FTP name and password |
| **Time** (NTP) | the Zero's clock, how far it can be trusted, and who asked. S: set the clock by hand |
| **Messages** (syslog) | what the devices report. P: only the problems. D: one device. U: copy to a USB drive |

A device that asks by BOOTP (some Rockwell modules, for example) keeps its address for good, so it gets one only when
you choose it: it shows up as "wants an address", press Enter there.

The services go on when the app is closed. After a restart of the Zero they are all off.

Files can also come over the network: `scp firmware.bin <user>@<zero>:/var/lib/sitebox/files/`. Messages are in
`/var/lib/sitebox/messages/`, one text file per day.

## Safety

- It works on the Ethernet port only, never on Wi-Fi, and everything is off until you switch it on.
- Before it hands out addresses it looks for another DHCP server on the cable. If there is one, it hands out none, says
  whose address answered, and looks again later. It checks that an address is free before it gives it away, and that
  nobody else has the Zero's own one.
- Devices see one folder and nothing outside it. They may store nothing until you allow new files, or replacing files.
- TFTP, FTP and syslog are not encrypted, and TFTP knows no passwords: use them on a cable you trust.
- NTP tells devices honestly how good the clock is. While the date is obviously wrong, it says that it has no time.
- The server runs as the device's normal user and may only use low port numbers. A small helper process sets the
  address and the clock and looks for other DHCP servers.

## Limits

- IPv4 only. One Ethernet port, one address range, and no requests that another router passes on (DHCP relay).
- The clock is right to about a second when it was set from the internet; set by hand, it is as good as your typing.
- Messages are kept up to 100 MB; the oldest days go first. The screen shows the last 1000.
- No automatic backup of device settings yet. Devices that store their configuration by TFTP or FTP can do so.
- If another program on the Zero uses a port (Hirschy's FTP server, for example), the service says so and tries again.
- Not tried on real switches and controllers yet.

## Remove

`sudo apt remove sitebox` keeps the files, messages and settings for a later installation. To delete them too, run
`sudo systemctl stop sitebox && sudo systemctl clean --what=state sitebox` first.

## Build and test

`scripts/build-deb.sh` cross-builds the `.deb` on Ubuntu 24.04. For the desktop simulator:

```sh
cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/sitebox_tests
SITEBOX_DEMO=1 build/sim/sitebox
sudo tools/net-lab.sh build/sim/siteboxd   # the real server with other programs' clients on a pretend cable
```

MIT licensed, see [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).
