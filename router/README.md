# ZeroRouter: a router for the Ethernet ports and Wi-Fi

**Version 2.2.1**, 0.1.1 is in store review. [Install](#install)

ZeroRouter makes a router of the Cardputer Zero and its ports: the built-in Ethernet port, USB Ethernet adapters and
Wi-Fi. You answer two questions and it runs. You manage it on the screen or from a browser.

<p>
<img src="screenshots/01-home.png" width="320"> <img src="screenshots/02-setup.png" width="320">
<img src="screenshots/04-machines.png" width="320"> <img src="screenshots/05-traffic.png" width="320">
<img src="screenshots/06-web-page.png" width="320"> <img src="screenshots/08-advanced.png" width="320">
<img src="screenshots/28-access-from-home.png" width="320"> <img src="screenshots/33-home-open.png" width="320">
<img src="screenshots/web-overview.png" width="644">
</p>

(Screenshots from the built-in demo; machines and addresses are made up.)

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/zerorouter.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/bff5376c89146a0722ada2ceaff8e2981506acbb/dist/zerorouter_2.2.1_arm64.deb && sudo apt install -y /tmp/zerorouter.deb
```

Coming from 0.1.0: your settings stay. The app opens in the simple mode, and **A** switches to the advanced one.

## Use

1. Plug in the adapters, open ZeroRouter and press **Enter** for the setup.
2. **Where does the internet come from?** Choose a port or Wi-Fi. Ports that found internet say so.
3. **Where are your machines?** Choose one or more ports. A Wi-Fi becomes a hotspot.
4. **Enter** switches the router on.

The machines get addresses like `192.168.10.100` and reach the internet through the Zero. If something is missing, the
main screen says what it is, and **Enter** fixes it. **Space** switches the router on and off.

| Simple | What is there |
|---|---|
| **Set up** | the two questions, any time again |
| **Machines** | who is there, with the maker's name and the traffic. Give a machine a name or a fixed address, block it or wake it up |
| **Traffic** | the internet side's speed over the last minutes and its answer time. Right shows each port |
| **Web page** | its address and password, with a QR code |
| **Settings** | simple or advanced, starting with the Zero, name servers, access from home |

**A** switches to the advanced mode: a menu with six lines. Each opens a short list that says how things are set, and
the details are one step deeper.

| Advanced | What is there |
|---|---|
| **Ports** | what each port is used for: internet side, backup internet, or part of a network. In a port: its address, sharing, VLANs, the hotspot with band and channel |
| **Networks** | in a network: name and address, ports, giving addresses, who may reach what (guests too), speed limits |
| **Machines** | as in the simple mode |
| **Rules** | port forwards, 1:1 addresses, names that the Zero answers, the firewall as text |
| **Routes** | fixed routes, OSPF, BGP or RIP, the routes in use and the neighbours |
| **Settings** | the setup again, the web page and who may open it, access from home, traffic and events, name servers, start and access |

The router goes on when the app is closed. After a restart of the Zero it is off, unless **At start** is chosen.

**Backup internet:** when the internet side stops working, the router moves to the backup port and goes back later.

### Machines with awkward addresses

- **1:1 addresses** give a machine an address of its own on the other side: `10.0.0.60` outside is `192.168.20.11`
  inside. This works for one machine or for a whole network (`10.0.50.0/24` to `192.168.20.0/24`).
- **No router set** (Networks) is for machines that can't be told a router. They see the Zero as the sender.
- Two networks behind the Zero can't use the same addresses at the same time.

### Web page

The setup switches it on and shows its password. Open `http://192.168.10.1` from a machine behind the Zero, or scan the
QR code under **Web page**. It shows the network as a picture, the ports, a traffic graph, the machines and the events,
and changes the same settings, also from a phone. It can save all settings to a file and bring them back.

It is closed to the internet side and to your Tailscale network until you open it there. It works while the router is
on. It is not encrypted, so use it in networks you trust.

### Access from home

Leave the Zero on site and reach the machines behind it from anywhere, through your own
[Tailscale](https://tailscale.com/download) network. It is closed until you open it: **Settings > Access from home**, on
the screen or in the web page.

1. **What to share**, `N`: one port of a machine, a whole machine, or a whole network. Nothing else can be reached.
2. **Open it.** It closes by itself after 8 hours, or what you choose. While it is open, the main screen says so.
3. **How to get there** says what is missing and which addresses to use at home.

| Share | Needs once | At home you use |
|---|---|---|
| One port | nothing | the Zero's Tailscale address and that port |
| A machine or a network | a yes on the Zero and one in Tailscale's page | the machine's own address |

The yes on the Zero is one of these two commands, in a terminal:

- `sudo tailscale set --advertise-routes=...`, which the screen shows complete. It counts for this list only.
- `sudo tailscale set --operator=$USER`. ZeroRouter then does it by itself and takes it back when the access closes. Every
  program of your user on the Zero can change Tailscale's settings after that. `sudo tailscale set --operator=` undoes it.

The other yes is at [console.tailscale.com/admin/machines](https://console.tailscale.com/admin/machines): in the Zero's
menu, "Edit subnet routes".

- Machines need no router set, they see the Zero as the sender.
- Does home use the same addresses as the site? Share single machines, or give the network other addresses for the way
  from home (advanced mode): 192.168.20.11 is then 10.77.2.11, for example.
- PLCs often ask for no password. Everybody in your Tailscale network can reach what you share, so share as little as you can.
- Opening and closing the access does not interrupt Tailscale. Switching the whole router on or off can, for about a
  second, because the internet port changes hands.
- After a restart of the Zero it stays closed, unless you choose "Opens again with the router".
- Tailscale's sign-in ends after 180 days by default. For a Zero that stays on site, switch key expiry off in its page.

### Wi-Fi dongles

The built-in Wi-Fi can be the internet side or a hotspot, not both. With a USB dongle you can have both. A dongle
shows up as a port of its own and keeps its job in another USB socket.

The chipset decides what works. The Zero's system has drivers for these:

| Chipset | Join a Wi-Fi | Hotspot |
|---|---|---|
| MT7921AU, MT7612U, MT7610U | yes | yes |
| RTL8812AU, RTL8814AU, RTL8821AU, RTL8822BU, RTL8821CU, RTL8822CU | yes | yes |
| AR9271 (2.4 GHz only) | yes | yes |
| MT7601U | yes | no |

Hotspot support is from [this list of USB Wi-Fi chipsets](https://github.com/morrownr/USB-WiFi/blob/main/home/USB_WiFi_Chipsets.md).
**No real dongle has been tried as a port of the router yet**, only the Linux kernel's pretend Wi-Fi radios. If a dongle can't be a
hotspot, ZeroRouter says so.

A dongle that is plugged in but did not start is listed below the ports as "didn't start", or "no driver", and **Enter**
says what to do. Most often it needs a USB hub with its own power supply.

### OSPF, BGP and RIP

These come from [FRRouting](https://frrouting.org/), Debian's package. Install it once, in a terminal:

```sh
sudo /usr/share/zerorouter/setup-frr
```

It needs about 50 MB of memory while it runs. The rest of ZeroRouter works without it.

## Safety

- Before it hands out addresses, ZeroRouter looks for another DHCP server on the cable. If there is one, it stays
  silent, says whose address answered, and looks again later.
- The networks are apart from each other, and nobody can come in from the internet side, until you allow it.
- When the internet side is gone, machines do not slip out over the Zero's own Wi-Fi.
- Its firewall rules are in a table of their own. Tailscale's rules are not touched, and of its settings only the list
  of shared routes, only while access from home is open, and only the entries that ZeroRouter added.
- Switched off, it takes back its rules, routes, bridges and port settings.
- The router runs as the device's normal user with network rights only. The web page is a program without any rights.
- A small helper in your session passes the port settings to NetworkManager.

## Limits

- IPv4 only. Machines behind the Zero get no IPv6.
- The built-in port has 100 Mbit/s, and all ports share one USB 2 connection. The speed on a real Zero is not measured
  yet.
- As a hotspot, the built-in Wi-Fi leaves the Wi-Fi it is in.
- Another app that uses the same ports gets in the way: SiteBox (DHCP) or ZoneKeeper (names). Switch it off first.
- Access from home needs Tailscale. There is no WireGuard server of its own yet, and there are no OpenWrt packages. Not tried with real switches and controllers yet.

## Remove

`sudo apt remove zerorouter` keeps the settings for a later installation. To delete them too, run
`sudo systemctl stop zerorouter && sudo systemctl clean --what=state zerorouter` first.

## Build and test

`scripts/build-deb.sh` cross-builds the `.deb` on Ubuntu 24.04. For the desktop simulator:

```sh
cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/zerorouter_tests
ZEROROUTER_DEMO=1 build/sim/zerorouter
tools/page-demo.py 8099 build/sim   # the web page with the demo network, password: demo password
sudo tools/net-lab.sh build/sim   # the real router with an internet provider, machines and a neighbour router, all pretend
```

MIT licensed, see [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).
