# ZeroShark

**Version 0.3.0** (network tap), in the Cardputer Zero store. [Install](#install)

A pocket network analyzer for the M5Stack Cardputer Zero, in the style of Wireshark: capture
packets on the Ethernet port (or a USB Ethernet adapter, Wi-Fi, any interface), watch them
decoded live, and save them as `.pcap` files on the SD card or a USB drive / SSD to open in
Wireshark on a computer.

Unofficial app, not affiliated with or endorsed by the Wireshark Foundation.

![screens](screenshots/sheet.png)

Dark theme (Settings > Theme):

![dark screens](screenshots/dark/sheet.png)

## Install

From the store app on the Cardputer Zero: search for **ZeroShark**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/zeroshark.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/03e5b30202d82466b90f6232772daddf5b6a9a5e/dist/zeroshark_0.3.0_arm64.deb && sudo apt install -y /tmp/zeroshark.deb
```

The same command updates an older version.

## Features

- **Two themes**: Wireshark's light look or a dark theme with dark tints of the colouring rules
  (Settings > Theme, applied at once).
- **Packet list** with Wireshark's default colouring rules (TCP lavender, UDP blue, HTTP green,
  ARP tan, ICMP pink, TCP SYN/FIN grey, TCP RST red, ICMP errors black). Columns No., Time,
  Protocol, Info; Tab switches to Source, Destination, Length. The list follows new packets. The
  toolbar shows the state (REC, LIVE, STOPPED, FILE), the running time and a packets/s sparkline.
- **Packet details**: protocol layers as a foldable tree; **packet bytes** in hex + ASCII with
  the selected field highlighted. N / P step through packets.
- **Decoders**: Ethernet, 802.1Q, ARP, IPv4, IPv6 (extension headers), ICMP, ICMPv6, IGMP, TCP
  (flags, options), UDP, DNS / mDNS / LLMNR, DHCP, DHCPv6, NTP, HTTP, SSDP, TLS (record types,
  Client Hello SNI), QUIC, SSH, NetBIOS-NS, SNMP, Syslog, LLDP, STP, EAPOL, GRE, Linux cooked
  capture (v1, v2), raw IP, loopback, 802.11 + radiotap.
- **Filters**: capture filter and display filter, both pcap/BPF syntax plus shortcuts
  (`dns`, `http`, `tls`, `dhcp`, `quic`, `lldp`, `ip.addr==10.0.0.2`, `tcp.port==443`,
  `frame.len>1000`, `&&` `||` `!`). The editor checks the filter as you type and offers recent
  filters and examples. `A` filters on the selected packet's conversation.
- **Saving**: packets are written to a `.pcap` while capturing (SD card: `~/Captures`, USB drive:
  `<drive>/ZeroShark`). Optional split every 10 MB to 1 GB, stop after a time or a packet count.
  `W` saves the list (all, or only the displayed packets) later.
- **Drives**: mounted USB sticks, SSDs and card readers are listed with their free space;
  unmounted ones are mounted from the app (udisks2) and can be ejected safely.
- **Open** saved `.pcap` / `.pcapng` files again on the device.
- **Statistics**: summary, protocol hierarchy and endpoints with share bars, conversations,
  packets per second graph with a scale.
- **Demo** interface with built-in sample traffic (no cable needed).
- **Network tap**: the Zero sits between two devices on two Ethernet ports and captures both
  directions (see below).

## Network tap

Put the Zero between two devices, for example a PLC and its switch: one cable into the built-in
Ethernet port, one into a USB Ethernet adapter. Start page > **Network tap** (or `T`), pick the two
ports (built-in / USB adapter, link and speed are shown; Left/Right or Enter changes a port), then
**Start the tap**. The devices keep talking to each other and ZeroShark captures what passes, in
both directions.

![tap](screenshots/13-tap.png) ![tap packets](screenshots/14-tap-packets.png)

How it works: the two ports are joined in a Linux bridge (`zstap0`). While the tap runs:

- **The Zero stays silent**: NetworkManager lets go of both ports (no DHCP), they and the bridge
  have no IPv4 address and IPv6 is off, STP and multicast snooping are off. Tested: not one frame
  from the Zero on either side.
- **Passes**: all unicast, broadcast and multicast, VLAN tags, LLDP and PTCP delay
  (01-80-C2-00-00-0E), PROFINET DCP (01-0E-CF-...), 802.1X (-03), STP BPDUs (-00).
  **Does not pass**: Ethernet pause frames (-01, the network chip eats them) and LACP (-02, the
  Linux kernel never forwards it). Do not tap a LACP link.
- **Safety**: before joining, it listens on both ports for 3 s and refuses when the same device is
  heard on both (same network: joining would make a loop) or the ports are plugged into each other.
  While it runs, a broadcast storm on both ports stops it, and so does an unplugged adapter. It
  warns before taking the port the Zero's own network connection uses (the default pair never
  does).
- **Putting things back**: Stop, closing the app and a crash all remove the bridge and give the
  ports back to NetworkManager as they were (a state file covers a power cut: the next start puts
  things back).
- **The devices lose their connection** when the tap stops or the Zero turns off. Cable them
  directly again afterwards.

Limits: the built-in port is 10/100 Mb/s and all ports share one USB 2.0 connection, so the tap is
much slower than gigabit, and every frame takes a detour through USB and the Linux bridge. On a
virtual network the bridge added about 2 µs per ping; on the Zero expect more delay and some
jitter from the USB adapters (not measured on the device yet). That is fine for looking at PROFINET traffic on a test setup, but
the tap is not a hardware tap: try it on a test bench before putting it into a running plant, and
do not use it where IRT / isochronous timing matters.

## Keys

| Where | Key | Does |
|---|---|---|
| Start | Enter / S | start capturing (or open the row) |
| Start | I, T, O, H | interfaces, network tap, open a file, help |
| List | Enter | packet details |
| List | Space / S | stop, or start a new capture |
| List | `/` or D | display filter |
| List | A | conversation filter |
| List | Tab | Info columns / address columns |
| List | T, W, I, G | statistics, save, capture info, follow newest |
| Details | Enter | fold / unfold the layer |
| Details | Tab | tree + bytes, tree only, bytes only |
| Details | N / P | next / previous packet |
| Stats | Tab or 1-5 | next tab |
| Files | Del | delete the file |

F X Z C act as arrow keys (up, down, left, right) outside text fields; Left/Right page.

## Permissions

Capturing needs `CAP_NET_RAW` (and `CAP_NET_ADMIN` for promiscuous mode). The package's
`postinst` runs

    setcap cap_net_raw,cap_net_admin=eip /usr/share/APPLaunch/bin/zeroshark

so the app captures without running as root. If capturing says "No permission", run that line
over SSH once. The network tap uses the same `CAP_NET_ADMIN` to build its bridge, and asks
NetworkManager with `nmcli` (as the person signed in at the Zero, not as root) to let go of the two
ports while it runs.

Mounting a drive uses `udisksctl` (package `udisks2`, recommended by the .deb). Without it the app
shows the `mount` command to run over SSH.

## Build

    # simulator (SDL) + unit tests
    cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/zeroshark_tests
    ZEROSHARK_IFACE=demo build/sim/zeroshark

    # device .deb (Ubuntu 24.04 host, cross-compiles against an arm64 sysroot)
    scripts/build-deb.sh            # -> dist/zeroshark_<version>_arm64.deb

    tools/screenshots.sh            # store screenshots from the simulator (demo traffic)
    python3 ../test-env/lint.py .   # store rules
    ../test-env/test-app.sh zeroshark   # install + run in the QEMU Cardputer Zero VM

Environment: `ZEROSHARK_IFACE` (interface to use), `ZEROSHARK_HOME` (settings), `ZEROSHARK_SCRIPT`
(drive the UI from a script), `ZEROSHARK_HEADLESS` (simulator without a window).

## Install your own build

    scp dist/zeroshark_0.3.0_arm64.deb pi@<cardputer>:/tmp/
    ssh pi@<cardputer> sudo apt install -y /tmp/zeroshark_0.3.0_arm64.deb

Only capture on networks you are allowed to monitor.
