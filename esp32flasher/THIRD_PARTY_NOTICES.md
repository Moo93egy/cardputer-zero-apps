# Third-party notices

ESP32Flasher is MIT licensed (see LICENSE). It includes or links:

| Component | License | Use |
|---|---|---|
| [esp-serial-flasher](https://github.com/espressif/esp-serial-flasher) 2.2.0 by Espressif Systems | Apache-2.0 (see LICENSE-APACHE-2.0) | talks to the chips' boot code (built in, unchanged) |
| [esp-flasher-stub](https://github.com/espressif/esp-flasher-stub) by Espressif Systems, part of the library above | Apache-2.0 OR MIT | the helper program that runs in the chip's RAM |
| MD5 code by Jouni Malinen, part of the library above | BSD | comparing the flash with the file |
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT | user interface (built in) |
| Icons from [Font Awesome](https://fontawesome.com) 5 Free, in LVGL's built-in fonts | SIL OFL 1.1 | icons |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | settings and ESP-IDF build files (built in, header only) |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | Bitstream Vera / public domain (see fonts/LICENSE-DejaVu.txt) | text |
| FreeType, zlib | FreeType License, zlib License | font rendering, compression (system libraries) |
| Keyboard code from [ZeroFin](https://github.com/serginator/ZeroFin) | MIT | Cardputer Zero key map |

No code comes from esptool (GPL-2.0). It was used only as a test partner.

ESP32 is a trademark of Espressif Systems (Shanghai) Co., Ltd. ESP32Flasher is an unofficial app, not affiliated
with or endorsed by Espressif Systems.
