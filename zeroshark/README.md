# ZeroShark

**Version 0.4.0** (Modbus, PROFINET and OPC UA decoding, content filters, follow stream, live view in Wireshark). The store has 0.3.0; 0.4.0 is on GitHub for now. [Install](#install)

A pocket network analyzer for the M5Stack Cardputer Zero, in the style of Wireshark: capture
packets on the Ethernet port (or a USB Ethernet adapter, Wi-Fi, any interface), watch them
decoded live, and save them as `.pcap` files on the SD card or a USB drive / SSD to open in
Wireshark on a computer.

Unofficial app, not affiliated with or endorsed by the Wireshark Foundation.

![screens](screenshots/sheet.png)

Dark theme (Settings > Theme):

![dark screens](screenshots/dark/sheet.png)

## Install

From the store app on the Cardputer Zero: search for **ZeroShark** (0.3.0 for now). Or paste this into a terminal on the device for 0.4.0:

```sh
curl -fLo /tmp/zeroshark.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/03e5b30202d82466b90f6232772daddf5b6a9a5e/dist/zeroshark_0.4.0_arm64.deb && sudo apt install -y /tmp/zeroshark.deb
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
- **Industrial protocols**: Modbus/TCP, PROFINET and OPC UA binary (see below).
- **Display filters on packet contents** with Wireshark's field names (see below); capture
  filters use pcap/BPF syntax plus shortcuts (`dns`, `tls`, `ip.addr==10.0.0.2`,
  `tcp.port==443`). The editor checks the filter as you type and offers recent filters and
  examples. `A` filters on the selected packet's conversation.
- **Follow stream** (`V`): the whole TCP or UDP conversation as text or hex (see below).
- **Live view in Wireshark on a PC** over SSH, also while the tap runs (see below).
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

## Industrial protocols

![industrial](screenshots/18-industrial.png) ![modbus](screenshots/19-modbus-values.png) ![opc ua](screenshots/21-opcua-details.png) ![profinet](screenshots/22-profinet-dcp.png)

- **Modbus/TCP** (port 502): every common function code with its name, start address, count,
  register and coil values, Read Device Identification, exception codes, several requests in one
  segment. Info like Wireshark's: `Query: Read Holding Registers 100, 10 registers`.
- **PROFINET** (EtherType 0x8892 and UDP 34964): DCP Identify / Get / Set / Hello with station
  name, IP, vendor and device ID, role and Set results; cyclic RT frames (RTC1/2/3) with cycle
  counter and data status (`Valid, Primary, Ok, Run`); alarms; PTCP; PNIO connect, release,
  control, read and write records (I&M0 with order and serial number), PNIO error codes.
- **OPC UA binary** (port 4840, or any port that starts with a Hello): Hello / Acknowledge /
  Error, secure channel and its security policy, sessions and the kind of login, Read and Write
  with node IDs and values, Browse, Call, subscriptions and their data changes, status codes
  such as `BadNotWritable`.
- Own colouring rules: **PROFINET problem** (data status Stop or Problem, alarms, errors) and
  **OPC UA error** (a Bad status).

Checked against Wireshark 4.2 on real pymodbus and asyncua sessions and on PROFINET frames built
to the specification. Limits: encrypted OPC UA channels (Sign / SignAndEncrypt) show only their
headers; Modbus responses carry no start address, so only the values are shown (as in Wireshark
without request tracking); cyclic PROFINET data is shown as bytes, because its meaning comes from
the device's GSDML file.

## Display filters on packet contents

![field filter](screenshots/17-field-filter.png) ![filtered](screenshots/20-opcua-filtered.png)

The display filter (`/` on the packet list) understands Wireshark's field names and operators:

    modbus.func_code == 3 and modbus.reference_num >= 100
    modbus.exception_code
    opcua.nodeid contains "Temp"
    opcua.value == "BadNotWritable"
    pn_dcp.name == "plc-line1"          pn_rt.ds_operate == 0
    http.request.method == "GET"        http.host matches "github"
    frame contains "password"           tcp.payload contains 00:64:00:0a
    ip.addr == 10.0.0.0/8               tcp.port in {502 4840}
    eth.dst == 00:0c:29:aa:bb:01        !(tcp.srcport == 502) && frame.len > 100

Comparisons `== != > < >= <=` (and `eq ne gt lt ge le`), `contains`, `matches` (regular
expression, case ignored), `in {...}`, `and or not && || !`, brackets. Protocol names (`modbus`,
`profinet`, `pn_dcp`, `opcua`, `http`, `dns`...) match packets that have them. A field that
appears more than once matches if any occurrence does; `!=` means the field is there and none is
equal, as in Wireshark. An unknown field name is reported while you type. Plain BPF (`tcp port
502`) still works. Capture filters stay BPF: the kernel checks them before ZeroShark sees a packet.

## Follow stream

![follow http](screenshots/08-follow-http.png) ![follow modbus](screenshots/23-follow-modbus.png)

`V` on the packet list or in the details shows the selected packet's whole conversation, put back
in order like Wireshark's Follow TCP Stream: repeated segments are skipped, missing data is
marked. Client text in red, server text in blue. `Tab` switches text / hex (binary protocols
start in hex), `B` shows both sides, only the client or only the server, `Enter` keeps only this
conversation in the packet list. Up to 512 kB are shown.

## Live view in Wireshark on a PC

![live view](screenshots/15-live-view.png)

Wireshark's **SSH remote capture (sshdump)** logs in to the Zero and runs ZeroShark there
without its screen; packets show up live in Wireshark on the PC. Start page > **Live view on a PC**
(`L`) shows the settings with the Zero's addresses:

1. Wireshark: Capture > Options, **SSH remote capture: sshdump**, then the cog.
2. Server: the Zero's address, port 22. Authentication: your user and password or SSH key.
3. Capture: command selection **Other**, remote capture command

       /usr/share/APPLaunch/bin/zeroshark -i eth0 -w -

   (`-i tap` for the network tap, `-i wlan0` for Wi-Fi; a capture filter can follow, for
   example `... -w - tcp port 502`).
4. Start.

**With the network tap**: start the tap on the Zero first (from the launcher: NetworkManager
only lets the person at the Zero release the ports, not an SSH login), then use `-i tap`. Both
directions reach Wireshark. The capture stops when Wireshark stops, when the SSH connection
drops or when the tap stops. On an interface other than the tap, the PC's own SSH session is left
out so it does not capture itself. Without Wireshark, to a file:
`ssh user@zero /usr/share/APPLaunch/bin/zeroshark -i eth0 -w - > capture.pcap`. Options:
`zeroshark -h` over SSH.

Tested end to end with Wireshark 4.2's sshdump over SSH while the tap ran on two virtual ports;
not yet on the Zero itself.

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
| Start | I, T, L, O, H | interfaces, network tap, live view on a PC, open a file, help |
| List | Enter | packet details |
| List | Space / S | stop, or start a new capture |
| List | `/` or D | display filter |
| List | A | conversation filter |
| List, Details | V | follow stream |
| Follow | Tab, B, Enter | text / hex, side, keep this conversation |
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

    tools/screenshots.sh            # store screenshots from the simulator (demo traffic and
                                    # tools/samples/plant-floor.pcap)
    build/sim/zeroshark_dump -v -Y 'modbus' file.pcap   # decode a file on the PC
    python3 ../test-env/lint.py .   # store rules
    ../test-env/test-app.sh zeroshark   # install + run in the QEMU Cardputer Zero VM

Environment: `ZEROSHARK_IFACE` (interface to use), `ZEROSHARK_HOME` (settings), `ZEROSHARK_SCRIPT`
(drive the UI from a script), `ZEROSHARK_HEADLESS` (simulator without a window).

## Install your own build

    scp dist/zeroshark_0.4.0_arm64.deb pi@<cardputer>:/tmp/
    ssh pi@<cardputer> sudo apt install -y /tmp/zeroshark_0.4.0_arm64.deb

Only capture on networks you are allowed to monitor.
