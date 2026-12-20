# Third-party notices

PacketZero is MIT licensed (see LICENSE). It includes or links:

| Component | License | Use |
|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT | user interface (built in) |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | settings file (built in, header only) |
| [libpcap](https://www.tcpdump.org/) | BSD 3-clause | packet capture, BPF filters, .pcap files (system library) |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | Bitstream Vera / public domain (see fonts/LICENSE-DejaVu.txt) | text |
| FreeType | FreeType License | font rendering (system library) |
| Keyboard code from [ZeroFin](https://github.com/serginator/ZeroFin) | MIT | Cardputer Zero key map |

The protocol decoders are our own code. The packet-list colours follow the default colouring
rules of Wireshark so that the list looks familiar; no Wireshark code is used.

Wireshark® is a registered trademark of the Wireshark Foundation. PacketZero is an unofficial app and
is not affiliated with or endorsed by the Wireshark Foundation.
