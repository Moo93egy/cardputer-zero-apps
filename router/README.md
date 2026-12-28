# ZeroRouter: a router for the Ethernet ports

**Version 0.1.1**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

ZeroRouter makes a router of the Cardputer Zero and its Ethernet ports: the built-in one and USB Ethernet adapters. You
choose which port is the internet side; the others belong to networks behind the Zero, with their own addresses, DHCP
and rules. You manage it on the screen or from a browser.

<p>
<img src="screenshots/01-home.png" width="320"> <img src="screenshots/02-ports.png" width="320">
<img src="screenshots/07-network.png" width="320"> <img src="screenshots/08-machines.png" width="320">
<img src="screenshots/11-one-to-one.png" width="320"> <img src="screenshots/13-routes.png" width="320">
<img src="screenshots/web-ports.png" width="644">
</p>

(Screenshots from the built-in demo and the test lab; machines and addresses are made up.)

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/zerorouter.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/e9e327464854cc4d7321335b7aed7a5582692708/dist/zerorouter_0.1.1_arm64.deb && sudo apt install -y /tmp/zerorouter.deb
```

## Use

1. Plug in the adapters and open ZeroRouter. Go to **Ports**.
2. Choose the port that leads to your router or the plant's network, and make it the **internet side**.
3. Choose the port with your machines and make it **a new network**.
4. Go back and press **Space** to switch the router on.

The machines get addresses like `192.168.10.100` and reach the internet through the Zero.

| Page | What is there |
|---|---|
| **Ports** | what each port does. Any port can be the internet side, also Wi-Fi. Add a VLAN (tagged) to a port, or make Wi-Fi a hotspot for one of the networks. An adapter keeps its job in another USB socket |
| **Networks** | the Zero's address, the range for DHCP, whether machines may use the internet or reach other networks, and a speed limit |
| **Machines** | who is there, with the maker's name. Give a machine a name or a fixed address, or block it |
| **Rules** | port forwards, 1:1 addresses, and names that the Zero answers |
| **Routes** | fixed routes, and OSPF, BGP or RIP with their neighbours and what they learned |
| **Settings** | the web page and its password, starting with the Zero, Tailscale |

The router goes on when the app is closed. After a restart of the Zero it is off, unless **At start** is chosen.

### Machines with awkward addresses

- **1:1 addresses** give a machine an address of its own on the other side: `10.0.0.60` outside is `192.168.20.11`
  inside. This works for one machine or for a whole network (`10.0.50.0/24` to `192.168.20.0/24`).
- **No router set** (Networks) is for machines that can't be told a router. They see the Zero as the sender.
- Two networks behind the Zero can't use the same addresses at the same time.

### Web page

Switch it on under **Settings** and choose a password. Then open `http://192.168.10.1` from a machine behind the Zero.
It is closed to the internet side and to your Tailscale network until you open it there. It works while the router is
on. It is not encrypted, so use it in networks you trust.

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
- Its firewall rules are in a table of their own. Tailscale's rules are not touched.
- Switched off, it takes back its rules, routes, bridges and port settings.
- The router runs as the device's normal user with network rights only. The web page is a program without any rights.
- A small helper in your session passes the port settings to NetworkManager.

## Limits

- IPv4 only. Machines behind the Zero get no IPv6.
- The built-in port has 100 Mbit/s, and all ports share one USB 2 connection. The speed on a real Zero is not measured
  yet.
- The built-in Wi-Fi can be the internet side or a hotspot, not both. As a hotspot it leaves the Wi-Fi it is in.
- To use a Wi-Fi as the internet side, join it in the Zero's own settings first.
- Another app that uses the same ports gets in the way: SiteBox (DHCP) or ZoneKeeper (names). Switch it off first.
- No VPN of its own and no OpenWrt packages. Not tried with real switches and controllers yet.

## Remove

`sudo apt remove zerorouter` keeps the settings for a later installation. To delete them too, run
`sudo systemctl stop zerorouter && sudo systemctl clean --what=state zerorouter` first.

## Build and test

`scripts/build-deb.sh` cross-builds the `.deb` on Ubuntu 24.04. For the desktop simulator:

```sh
cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/zerorouter_tests
ZEROROUTER_DEMO=1 build/sim/zerorouter
sudo tools/net-lab.sh build/sim   # the real router with an internet provider, machines and a neighbour router, all pretend
```

MIT licensed, see [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).
