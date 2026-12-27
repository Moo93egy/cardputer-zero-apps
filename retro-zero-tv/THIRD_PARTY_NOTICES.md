# Credit and licences

**Retro-Zero is by [geo-tp](https://github.com/geo-tp/Retro-Zero).** Retro-Zero TV is an unofficial changed version of it
and is not supported by geo-tp. The menus, the launcher, the choice of emulators and the way games run are their work.

The original's public source carries no licence file, so its source is not copied into this repository. This folder has
only our own changes: a patch and new files. `scripts/build-deb.sh` fetches the original from its author, at the commit
named in `UPSTREAM`. Ask the author before passing on a built package.

| Part | By | Licence |
|---|---|---|
| Retro-Zero | geo-tp | none declared in the source |
| Our new files (`src/`, `tests/`) and changes (`patches/`) | Moo93egy | MIT, see `LICENSE` |
| [LVGL](https://github.com/lvgl/lvgl) 9, part of the original | LVGL Kft and others | MIT, with parts listed in its COPYRIGHTS.md |
| [libretro.h](https://github.com/libretro/RetroArch), part of the original | The RetroArch team | MIT |

The emulators ("cores") are not included. As in the original, each one is downloaded from geo-tp's repository when it is
first needed, and has its own licence; some, such as Snes9x, may not be used commercially. No games and no system files
(BIOS) are included or linked.
