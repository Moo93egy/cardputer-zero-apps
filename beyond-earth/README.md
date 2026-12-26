# Beyond Earth

**Version 0.6.0**, in the Cardputer Zero store. [Install](#install)

A living civilization game for the M5Stack Cardputer Zero. Lead a nation from its first towns to a base on
Mars, and zoom from the world map down to one person. Based on Beyond Earth v0.5.0 for the FoloToy AI Passport,
with new full-resolution graphics and deeper rules for the Zero.

![screens](screenshots/sheet.png)

## Install

From the store app on the Cardputer Zero: search for **Beyond Earth**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/beyond-earth.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/beyond-earth_0.6.0_arm64.deb && sudo apt install -y /tmp/beyond-earth.deb
```

The same command updates an older version.

## The game

- **World map**: four nations with borders, roads, boats, seasons and wars; night crosses the map and the cities
  light up; the Moon and Mars once you live there.
- **Towns**: day, night and weather; houses, fields, labs, barracks and people who walk between home and work. Meet them, help them,
  follow them, give them a title or send them to space.
- **Great works**: eight buildings that can stand only once in the world, each with a lasting effect. Rivals want
  them too.
- **Your choices**: aim science at a goal, pass laws, order buildings, sign pacts and alliances, answer events.
- **Charts and families**: the history of people, army, science and cities for all four nations; who leads each family.
- **Your realm**: the current goal of five, the space row, treasury, rivals, heroes, achievements, chronicle.
- **Four eras** with their own words, art, raids and story: Space Age, Age of Dragons, Age of Sail, After the Fall.
  Four kinds of map and four kinds of rivals.

## Keys

| Key | Does |
|---|---|
| Arrows, or F X Z C | move; on the map: the nearest place that way (Right of the map: your realm) |
| Enter | open, choose |
| Esc | back; on the map twice: save and leave |
| Tab | next place on the map, next person in a town |
| Left / Right | change a value, next realm tab, page through a long list |
| Space | pause and resume |
| 1 2 3 | speed; on Your realm 1-4 open a tab |
| R, M, H, P | your realm, the map, help, sleep |

The screen sleeps after 5 minutes without a key (Settings: 1 minute, 5 minutes, off). The world goes on slowly
and a report tells what happened.

## What changed from the Passport version

The simulation, eras and stories come from the Passport version (`src/game/be_sim.c`, `be_era.c`). New for the Zero:

- Graphics redrawn at the full screen resolution and 25 pictures a second: map (`be_world.c`), towns (`be_town.c`),
  Moon, Mars and the other eras' colonies (`be_colony.c`), faces and charts (`be_scene.c`), title (`be_title.c`),
  with light, glow and dithering from `be_paint.c`.
- Great works, science goals, build orders, laws and family screens, history charts, six events, three achievements.
- The 320x170 layout (`src/ui/be_ui.c`), keyboard navigation (`be_view.c`), ALSA sound, saves in files.

Worlds saved by version 0.5.0 do not open in 0.6.0.

Saves: `~/.local/share/beyond-earth/` (`world.sav`, the copy before it `world.bak`, `settings`, a log).

## Build

    # simulator (SDL) + tests
    cmake -S . -B build/sim -G Ninja && cmake --build build/sim && ctest --test-dir build/sim
    build/sim/beyond-earth

    # device .deb (Ubuntu 24.04 with crossbuild-essential-arm64)
    scripts/build-deb.sh                 # -> dist/beyond-earth_<version>_arm64.deb

    tools/screenshots.sh                 # screenshots from the simulator
    ../test-env/test-app.sh beyond-earth # store rules, then install and run in the QEMU VM

Variables: `BEYOND_HOME` (data folder), `BEYOND_FB` (framebuffer), `BEYOND_ALSA` (sound device).

## Status

Version 0.6.0 runs well on a real Cardputer Zero.
