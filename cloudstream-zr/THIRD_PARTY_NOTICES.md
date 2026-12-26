# Third-party notices

## The app (`src/`)

- **ZeroFin** (https://github.com/serginator/ZeroFin), MIT License, Copyright (c) 2026 ZeroFin contributors.
  The Cardputer Zero keyboard map (`src/platform/keys.*`) is adapted from ZeroFin. The framebuffer, SDL and libmpv
  software-render approach follows ZeroFin's design.
- **CardputerZero Template** (https://github.com/CardputerZero/Template), MIT License, Copyright (c) 2026 M5Stack
  CardputerZero Community. LVGL configuration and package layout.
- **LVGL** v9.5 (https://lvgl.io), MIT License.
- **stb_image / stb_image_write** (https://github.com/nothings/stb), public domain or MIT (`third_party/`).
- **nlohmann/json** (https://github.com/nlohmann/json), MIT License.
- **libmpv** (https://mpv.io), LGPL-2.1+ (linked dynamically, from the Debian package).
- **libcurl** (https://curl.se), curl license. **FreeType**, FreeType License.
- **DejaVu fonts** (assets/fonts), Bitstream Vera / DejaVu license, see `assets/fonts/LICENSE-DejaVu.txt`.

## The extension host (`runtime/`, a separate Java program, GPL-3.0)

- **CloudStream** library (https://github.com/recloudstream/cloudstream), GPL-3.0. The commit is in
  `runtime/library/UPSTREAM_COMMIT`; `runtime/vendor-library.sh` shows what was left out and changed. The complete source of
  the host is in `runtime/` of https://github.com/Moo93egy/cardputer-zero-apps.
- **NewPipeExtractor** (https://github.com/TeamNewPipe/NewPipeExtractor), GPL-3.0; **nanojson**, Apache-2.0 or MIT.
- **NiceHttp** (https://github.com/Blatzar/NiceHttp), MIT.
- **Rhino** (https://github.com/mozilla/rhino), MPL-2.0. **jsoup**, **ksoup** and **SLF4J**, MIT.
- **Protocol Buffers**, BSD-3-Clause.
- **Kotlin** and kotlinx libraries, **Ktor**, **OkHttp**, **Okio**, **Jackson**, **cryptography-kotlin**, **Stately**, AndroidX
  annotations, JetBrains annotations, Apache-2.0. **JSR-305** annotations, BSD-3-Clause. **JSON-java**, public domain.

CloudStream is the name of its project. CloudStream ZR is unofficial: not made, endorsed by or affiliated with it, and it uses none of its artwork.
