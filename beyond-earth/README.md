# Beyond Earth

**Version 0.7.0**, new and not yet in the Cardputer Zero store, which has 0.6.0. [Install](#install)

A living civilization game for the M5Stack Cardputer Zero. Lead a nation from its first towns to a base on
Mars, and zoom from the world map down to one person. Based on Beyond Earth for the FoloToy AI Passport and the
reTerminal Sticky, with full-resolution graphics in colour for the Zero.

![screens](screenshots/sheet.png)

## Install

Paste this into a terminal on the Cardputer Zero. The store app has the version before it: search for **Beyond Earth**.

```sh
curl -fLo /tmp/beyond-earth.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/c3b7a8be273133330a19f7e19e9cb0cc349f44fa/dist/beyond-earth_0.7.0_arm64.deb && sudo apt install -y /tmp/beyond-earth.deb
```

The same command updates an older version.

## The game

- **World map**: four nations with borders, roads, boats, seasons and wars; night crosses the map and the cities
  light up; the Moon and Mars once you live there.
- **Towns**: day, night and weather; houses, fields, labs, barracks and people who walk between home and work. Meet them, help them,
  follow them, give them a title or send them to space.
- **Great works**: eight buildings that can stand only once in the world, each with a lasting effect. Rivals want
  them too.
- **Your choices**: aim science at a goal, pass laws, order buildings, answer events.
- **Rivals**: 18 things to ask, offer, sign or demand, from a loan to a royal wedding. They come to you too, quarrel
  among themselves, found towns, and a fallen nation can rise again. Battles and burning cities show on the map.
- **Eight endings**, listed under Ways to win on the Goal tab. The world goes on after each, and a list keeps your five
  best runs.
- **Ages** that change the whole world for years: long winter, fever, golden age, great trade, war drums, rising seas.
- **Pictures**: a painting for every question and ending, a face for every ruler.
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

The simulation, eras and stories come from the Passport and Sticky versions (`src/game/be_sim.c`, `be_era.c`,
`be_rival.c`, `be_age.c`), and the save format is the one of the Sticky. New for the Zero:

- Graphics redrawn at the full screen resolution and 25 pictures a second: map (`be_world.c`), towns (`be_town.c`),
  Moon, Mars and the other eras' colonies (`be_colony.c`), faces and charts (`be_scene.c`), title (`be_title.c`),
  with light, glow and dithering from `be_paint.c`. The Sticky's ink pictures, painted in colour (`be_picture.c`).
- Great works, science goals, build orders, laws and family screens, history charts, six events, three achievements.
- The 320x170 layout (`src/ui/be_ui.c`), keyboard navigation (`be_view.c`), ALSA sound, saves in files.

Worlds saved by versions 0.5.0 and 0.6.0 open in 0.7.0. The old file is kept beside the new one as `world-old.sav`,
because older versions of the game cannot read the new format.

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

Version 0.6.0 runs well on a real Cardputer Zero. Version 0.7.0 passed the tests, the simulator and the test machine,
and has not run on a real Zero yet.
