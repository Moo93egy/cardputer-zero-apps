# ZeroShark

**Version 0.2.0** (light and dark theme). The store has 0.1.0, the 0.2.0 update is pending. [Install](#install)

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
curl -fLo /tmp/zeroshark.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/7fa19e8b0e4a2fb7bf5f7993d70ee8656cdc204e/dist/zeroshark_0.2.0_arm64.deb && sudo apt install -y /tmp/zeroshark.deb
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

## Keys

| Where | Key | Does |
|---|---|---|
| Start | Enter / S | start capturing (or open the row) |
| Start | I, O, H | interfaces, open a file, help |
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
over SSH once.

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

    scp dist/zeroshark_0.2.0_arm64.deb pi@<cardputer>:/tmp/
    ssh pi@<cardputer> sudo apt install -y /tmp/zeroshark_0.2.0_arm64.deb

Only capture on networks you are allowed to monitor.
