# Retro-Zero TV

**Version 0.1.0**, not in the store.

An unofficial version of [Retro-Zero](https://github.com/geo-tp/Retro-Zero) by **geo-tp**, the launcher for libretro
emulators on the M5Stack Cardputer Zero. The original shows its picture only on the Zero's own screen. This one adds an
HDMI monitor and game controllers. Package `retro-zero-tv`.

<p>
<img src="screenshots/monitor-menu.png" width="400" alt="The menu on the monitor"> <img src="screenshots/monitor-game.png" width="400" alt="The test picture on the monitor">
</p>

The picture on the right is our own test program; no games are included.

## What is new

- **Monitor:** plug in HDMI and the menus and games appear there, sharp and in their original shape. The Zero's own screen
  goes on, with half as many pictures in games. Upright arcade games stand upright on the monitor. Plug and unplug it at
  any time.
- **Sound** follows the picture to the monitor and comes back when it is unplugged.
- **Controllers** by USB or Bluetooth, for two players and in the menus.
- It works for every user of the Zero; the public source of the original expects the user `pi`.

## Beside the original

Both can be installed. They share the games in `~/roms` and the emulators, saves and system files in `~/retrozero`.
Settings are separate (`~/.retro-zero-tv.cfg`); on the first start they are copied from the original. Don't run both at
once.

## Settings for the monitor

| Setting | Choices |
|---|---|
| TV: Picture | Original shape, Fill the screen, Off |
| TV: Sound | On the TV, On the Zero (for a monitor without speakers) |

While one of them is selected, the line above shows the size, the way to the monitor and the speed of the last game, for
example `1280x720, desktop, 60 of 60 pictures/s`.

The systems that use the 3D chip (N64, Dreamcast, PSP) share its 64 MB of graphics memory with the monitor. The monitor's
picture is then calculated in 960x540.

## Controllers

| Button | In a game | In the menus |
|---|---|---|
| Cross or stick | directions, analogue where the game knows it | move; right jumps ahead in the list of games |
| A, or cross on PlayStation; the right button on Nintendo pads | as on the console, by position | choose |
| B, or circle; the lower button on Nintendo pads | as on the console, by position | back |
| Start | Start | choose |
| Select and Start together for a second | back to the menu | |

The first controller and the keyboard are player 1, the second controller is player 2. Buttons can be given another use in
Settings, "Input: Remap buttons". The keyboard works as in the original.

## Build

On Ubuntu 24.04:

```sh
scripts/build-deb.sh
```

The original declares no licence in its source, so its source is not in this repository. The script fetches it from the author's
repository at the commit in `UPSTREAM`, adds `patches/` and `src/`, and writes the package to `dist/`. Credit and licences:
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).

- `tests/run.sh`: where pictures go, and how controllers are read.
- `vm-test.sh`: menus and a test program on a monitor in the test VM, with an imitated controller.
- `tools/sync.sh`: after changing `build/upstream`, brings the changes back into this folder.
- `RETROZERO_FPS=1` prints the speed of the monitor.
