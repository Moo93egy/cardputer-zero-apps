# Third-party notices

ZeroRouter is MIT licensed (see LICENSE). It includes or links:

| Component | License | Use |
|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT | user interface (built in) |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | JSON (built in, header only) |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | Bitstream Vera / public domain (see fonts/LICENSE-DejaVu.txt) | text |
| FreeType | FreeType License | font rendering (system library) |
| Keyboard code from [ZeroFin](https://github.com/serginator/ZeroFin) | MIT | Cardputer Zero key map |

These programs do part of the work. They are not included; Debian's packages are used, unchanged:

| Program | License | Use |
|---|---|---|
| [NetworkManager](https://networkmanager.dev/) | GPL-2.0-or-later | ports, bridges, VLANs, hotspot |
| [dnsmasq](https://thekelleys.org.uk/dnsmasq/doc.html) | GPL-2.0 or GPL-3.0 | DHCP and names |
| [nftables](https://netfilter.org/projects/nftables/) | GPL-2.0 | firewall and NAT |
| [FRRouting](https://frrouting.org/) (optional) | GPL-2.0-or-later | OSPF, BGP, RIP |
