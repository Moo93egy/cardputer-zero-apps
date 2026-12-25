# Third-party notices

- **ZeroFin** (https://github.com/serginator/ZeroFin), MIT License, Copyright (c) 2026 ZeroFin contributors.
  The Cardputer Zero keyboard map (`src/platform/keys.*`) is adapted from ZeroFin. The framebuffer, SDL and libmpv
  software-render approach follows ZeroFin's design.
- **CardputerZero Template** (https://github.com/CardputerZero/Template), MIT License, Copyright (c) 2026 M5Stack
  CardputerZero Community. LVGL configuration and package layout.
- **LVGL** v9.5 (https://lvgl.io), MIT License.
- **stb_image / stb_image_write** (https://github.com/nothings/stb), public domain or MIT (`third_party/`).
- **iptv-org** (https://github.com/iptv-org/iptv), The Unlicense: the lists of free channels by country, downloaded when
  you open them. ZLC contains none of them.
- The HDMI playback approach (mpv `vo=gpu` with the DRM context, connector found in `/sys/class/drm`, 720p/1080p
  stream sizes) follows ZeroFin's measurements on the Cardputer Zero.
- **nlohmann/json** (https://github.com/nlohmann/json), MIT License.
- **libmpv** (https://mpv.io), LGPL-2.1+ (linked dynamically, from the Debian package).
- **libcurl** (https://curl.se), curl license. **FreeType**, FreeType License.
- **DejaVu fonts** (assets/fonts), Bitstream Vera / DejaVu license, see `assets/fonts/LICENSE-DejaVu.txt`.

VLC and VideoLAN are trademarks of the VideoLAN non-profit organization. ZLC is an unofficial app, not made or endorsed by
them. It contains no VLC code and none of VLC's artwork; it plays through libmpv.
