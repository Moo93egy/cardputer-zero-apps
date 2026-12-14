# Third-party components

| Component | Use | License |
| --- | --- | --- |
| [LVGL](https://github.com/lvgl/lvgl) v9.5.0 | UI toolkit (compiled in) | MIT |
| [QR Code generator](https://github.com/nayuki/QR-Code-generator) (bundled in LVGL) | QR code on the web console screen | MIT, © Project Nayuki |
| [CardputerZero/Template](https://github.com/CardputerZero/Template) | Build scripts, cross toolchain file, LVGL config | MIT, © 2026 M5Stack Technology CO LTD |
| [ZeroFin](https://github.com/serginator/ZeroFin) | Cardputer Zero keyboard map (`src/platform/keys.cpp`) and evdev approach | MIT, © 2026 ZeroFin contributors |
| [phc-winner-argon2](https://github.com/P-H-C/phc-winner-argon2) 20190702 | Argon2d/Argon2id key derivation (compiled in) | CC0 1.0 or Apache-2.0 |
| [pugixml](https://github.com/zeux/pugixml) v1.15 | XML parser (compiled in) | MIT |
| [OpenSSL](https://www.openssl.org/) libcrypto 3 | SHA-2, HMAC, AES, ChaCha20 (system library) | Apache-2.0 |
| [zlib](https://zlib.net/) | gzip decompression (system library) | zlib |
| [FreeType](https://freetype.org/), libpng | Font rendering, screenshots (system libraries) | FTL / libpng |
| [DejaVu fonts](https://dejavu-fonts.github.io/) | `assets/fonts/DejaVu*.ttf` | Bitstream Vera / DejaVu (free, see below) |

KeePass and KDBX are the work of Dominik Reichl; this project is an independent reader of the
format and is not affiliated with KeePass or KeePassXC.

## DejaVu fonts

Fonts are (c) Bitstream (see below). DejaVu changes are in public domain. Glyphs imported from
Arev fonts are (c) Tavmjong Bah (see below).

Bitstream Vera Fonts Copyright: Copyright (c) 2003 by Bitstream, Inc. All Rights Reserved.
Bitstream Vera is a trademark of Bitstream, Inc.

Permission is hereby granted, free of charge, to any person obtaining a copy of the fonts
accompanying this license ("Fonts") and associated documentation files (the "Font Software"),
to reproduce and distribute the Font Software, including without limitation the rights to use,
copy, merge, publish, distribute, and/or sell copies of the Font Software, and to permit persons
to whom the Font Software is furnished to do so, subject to the following conditions: The above
copyright and trademark notices and this permission notice shall be included in all copies of
one or more of the Font Software typefaces. The Font Software may be modified, altered, or added
to, and in particular the designs of glyphs or characters in the Fonts may be modified and
additional glyphs or characters may be added to the Fonts, only if the fonts are renamed to names
not containing either the words "Bitstream" or the word "Vera". The full license text is in
`assets/fonts/LICENSE-DejaVu.txt`.
