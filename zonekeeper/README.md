# ZoneKeeper: a name server for your network

**Version 0.2.0**, not in the store. [Install](#install)

ZoneKeeper makes the Cardputer Zero the primary name server (DNS) of a home, lab or bench network. Machines on Wi-Fi
or Ethernet ask it for names such as `nas.home.arpa`. You manage the zones, the records and the machines on the
Zero's own screen.

<p>
<img src="screenshots/01-home.png" width="320"> <img src="screenshots/02-machines.png" width="320">
<img src="screenshots/05-records.png" width="320"> <img src="screenshots/08-questions.png" width="320">
<img src="screenshots/03-machine.png" width="320"> <img src="screenshots/17-ethernet.png" width="320">
</p>

(Screenshots from the built-in demo network; names and addresses are made up.)

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/zonekeeper.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/1ce9e7af4fbb1259cba458ff0f1feb732f44621e/dist/zonekeeper_0.2.0_arm64.deb && sudo apt install -y /tmp/zonekeeper.deb
```

## Use

1. Open ZoneKeeper and press **O**. Choose a zone (the common end of your names) and the networks to answer.
2. Press **M** for the machines, **S** there to search the network, and Enter to give one a name.
3. Press **H** for the address to enter as DNS server: in one machine's network settings, or in the router's DHCP
   settings for all of them. Let the router always give the Zero the same address.

| Key | On the first screen |
|---|---|
| O | turn the server on or off |
| M | machines: name, address, what each may ask for |
| D | zones and records |
| Q | live list of questions |
| N | which networks are answered, and the fixed Ethernet address |
| U | who answers for names on the internet |
| H | how machines use this server |
| T | test a name |
| S | settings |

### Machines on an Ethernet cable

If a router is on the cable, choose Ethernet like the Wi-Fi. On a direct cable, or a switch without a router, nobody
hands out addresses:

1. Press **N**, choose Ethernet and Enter. Set **Address** to fixed and type one, for example `192.168.50.1`.
2. Give each other machine an address by hand: `192.168.50.2`, `.3` and so on, mask `255.255.255.0`, and
   `192.168.50.1` as DNS server.

It can be set before the cable is in. Names on the internet work too while the Zero is on Wi-Fi: it asks for them. The
machines don't get the internet itself through the Zero.

The server runs in the background, also after the app is closed and after a restart. Keep the Zero on: while it is
off, the machines that use it find no names.

## What it does

- **Zones and records:** A, AAAA, CNAME, MX, TXT, SRV, PTR, NS and CAA, wildcards, a time to keep per zone or record.
  SOA, NS and the names of addresses (reverse) come by themselves. `home.arpa` is reserved for home networks.
- **Machines:** a name follows its machine when the router gives it another address. It is recognised by its hardware
  address; the change is noticed within about a minute. Each machine may ask for every name, your zones only, or nothing.
- **Names on the internet** go to the network's own name server, Quad9, Cloudflare, Google or addresses you type.
  Answers are remembered for as long as they are valid. `.local`, `.lan`, `.internal`, single words and private
  reverse names are not sent to servers on the internet.
- **Secondary servers:** enter their addresses in the zone settings (P). They may copy the zone (AXFR) and are told
  about every change (NOTIFY). Tested with BIND 9.
- **Zone files:** the zone settings write a standard file to `~/ZoneKeeper/`.

## Safety

- Off until you turn it on. It answers only networks you chose, recognised by interface, addresses and router, so it
  stays silent on another Wi-Fi with the same numbers.
- Questions from outside the network are ignored: it is no open resolver.
- It does not touch the Zero's own name resolution, Tailscale or NetworkManager's settings, and it hands out no
  addresses (no DHCP).
- The fixed Ethernet address is there only while the server is on and a cable is in. It must be a private address, not
  one of the Wi-Fi's network, and not one that another machine already has (asked first, RFC 5227).
- The service runs as a user of its own. The server's only right is port 53; a small helper process sets the address. Only the device's normal user (uid 1000) can manage it.
- The list of the last 400 questions is in memory only and can be switched off.

## Limits

- IPv4 networks only. AAAA records work, but the server itself is asked over IPv4.
- No DNSSEC signing or checking, no encrypted DNS (DoT, DoH), no dynamic updates (RFC 2136).
- The rules per machine are no firewall: a machine can ask another name server.
- A Wi-Fi hotspot or shared connection made on the Zero starts its own name server on that address. ZoneKeeper then
  says that port 53 is taken.
- On a cable without a router, NetworkManager looks for an address a few times (about three minutes) and clears the port each
  time. The fixed address is back after about a second.

## Remove

`sudo apt remove zonekeeper` keeps your zones for a later installation. To delete them too, run
`sudo systemctl stop zonekeeper && sudo systemctl clean --what=state zonekeeper` first.

## Build and test

`scripts/build-deb.sh` cross-builds the `.deb` on Ubuntu 24.04. For the desktop simulator:

```sh
cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/zonekeeper_tests
ZONEKEEPER_DEMO=1 build/sim/zonekeeper
sudo tools/dns-lab.sh build/sim/zonekeeperd   # the real server with dig, BIND and a router on a pretend network
```

MIT licensed, see [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).
