# Third-party notices

Zutty is MIT licensed (see LICENSE). It includes or links:

| Component | License | Use |
|---|---|---|
| [LVGL](https://github.com/lvgl/lvgl) 9.5 | MIT | user interface (built in) |
| Icons from [Font Awesome](https://fontawesome.com) 5 Free, in LVGL's built-in fonts | SIL OFL 1.1 | icons |
| [nlohmann/json](https://github.com/nlohmann/json) | MIT | settings (built in, header only) |
| "misc-fixed" fonts of the X Window System | public domain | the letters in the terminal (built in) |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | Bitstream Vera / public domain (see fonts/LICENSE-DejaVu.txt) | text in the menus |
| FreeType | FreeType License | font rendering (system library) |
| Keyboard code from [ZeroFin](https://github.com/serginator/ZeroFin) | MIT | Cardputer Zero key map |

SSH connections run the system's own [OpenSSH](https://www.openssh.com) programs (`ssh`, `ssh-keygen`), installed as a
separate package. They are not part of Zutty.

No code comes from PuTTY, or from the Zutty terminal for X11 by Tom Szilagyi, which is a different program.
Zutty for the Cardputer Zero is an unofficial app, not affiliated with or endorsed by the makers of either.
