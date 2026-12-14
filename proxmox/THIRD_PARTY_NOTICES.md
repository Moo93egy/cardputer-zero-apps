# Third-party notices

ProxZero is MIT licensed (see LICENSE). It includes or links:

| Component | License | Use |
|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT | user interface (built in) |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | JSON (built in, header only) |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | Bitstream Vera / public domain (see fonts/LICENSE-DejaVu.txt) | text |
| libcurl | curl license (MIT style) | HTTPS (system library) |
| OpenSSL | Apache 2.0 | certificate fingerprints, pinning (system library) |
| zlib | zlib license | VNC Zlib encoding (system library) |
| FreeType | FreeType License | font rendering (system library) |
| Keyboard code from [ZeroFin](https://github.com/serginator/ZeroFin) | MIT | Cardputer Zero key map |

The DES routine used for VNC authentication is our own implementation of the public FIPS 46-3 algorithm.

Proxmox® is a registered trademark of Proxmox Server Solutions GmbH. ProxZero is an unofficial client and is
not affiliated with or endorsed by Proxmox Server Solutions GmbH.
