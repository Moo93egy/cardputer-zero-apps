# Third-party notices

FieldRack is MIT licensed (see LICENSE). It includes or links:

| Component | License | Use |
|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT | user interface (built in) |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | configuration files (built in, header only) |
| [pugixml](https://github.com/zeux/pugixml) 1.15 | MIT | GSDML files (built in) |
| [open62541](https://github.com/open62541/open62541) 1.5.11 | MPL-2.0 | OPC UA (built in, unchanged; its source is at the link, tag v1.5.11) |
| [OpenSSL](https://www.openssl.org/) 3 | Apache-2.0 | OPC encryption and sign-in (system library) |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | Bitstream Vera / public domain (see fonts/LICENSE-DejaVu.txt) | text |
| FreeType | FreeType License | font rendering (system library) |
| Keyboard code from [ZeroFin](https://github.com/serginator/ZeroFin) | MIT | Cardputer Zero key map |

The Modbus and PROFINET code is our own. The byte layout of the PROFINET blocks was learned from
[pnio-rs](https://github.com/core-engineering/pnio-rs) (MIT OR Apache-2.0), and the captured frames in
`tests/data/` come from its test data. They are used in the unit tests only and are not in the package.

Modbus is a registered trademark of Schneider Electric, licensed to the Modbus Organization, Inc.
PROFINET and PROFIBUS are registered trademarks of PROFIBUS Nutzerorganisation e.V. (PNO).
OPC and OPC UA are trademarks of the OPC Foundation. FieldRack is an
unofficial app, not certified by and not affiliated with or endorsed by any of them. Its PROFINET device uses
a development vendor ID (0xFFFF), not one assigned by PI, and must not be sold or used as a product.
