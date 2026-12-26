# ZeroFlasher

![icon](assets/images/zeroflasher.png)

**Version 0.1.1.** Writes firmware to ESP32 boards from the M5Stack Cardputer Zero, over USB. No computer and no
internet needed. It also backs boards up, shows and edits their partitions, and has a serial monitor.

| Choose what to do | Check before writing | Write |
|---|---|---|
| ![board page](screenshots/02-board.png) | ![check page](screenshots/06-plan.png) | ![writing](screenshots/08-writing.png) |
| ![partitions](screenshots/10-partitions.png) | ![file for another chip](screenshots/04-wrong-chip.png) | ![serial monitor](screenshots/13-monitor.png) |

[All screens](screenshots/sheet.png)

Unofficial app, not affiliated with or endorsed by Espressif Systems. ESP32 is a trademark of Espressif Systems.

## Install

On the Zero, in a terminal or by SSH:

```sh
curl -fLo /tmp/zeroflasher.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/dist/zeroflasher_0.1.1_arm64.deb && sudo apt install -y /tmp/zeroflasher.deb
```

## Use

1. Set the switch on the Zero's left side to **Host** and plug the board into the USB-A or USB-C port on that side,
   with a cable that carries data.
2. Copy your `.bin` files to `~/ZeroFlasher` on the Zero, or put them on a USB drive.
3. Choose the board, then "Write firmware", then the file. Check the list and press `Enter` on "Write to the board".

If the board doesn't answer: hold BOOT (IO0), press RESET, let go of BOOT, and try again. A write that was interrupted
does not break the board. Connect and write again.

The bar on the board, check and partition pages shows what is where in the flash: orange for programs, violet for
settings, blue for the parts that start the board, green for files. In the file list, files for another chip are grey.

## Files

| File | What happens |
|---|---|
| Complete image (`*.factory.bin`, `*-merged.bin`, a backup) | goes to address 0, or to the bootloader's address when it starts there |
| Single program (`firmware.bin`) | goes to the board's program slot, and is set to start next |
| Arduino or PlatformIO build folder | finds `bootloader.bin`, `partitions.bin` and `boot_app0.bin` next to the program and offers the complete set |
| ESP-IDF build folder | uses the addresses from `flasher_args.json` |
| Anything else (SPIFFS, LittleFS, ...) | goes to the partition or address you choose |

ZeroFlasher refuses a file for another chip, a damaged or cut-off file, a program that doesn't fit its slot, and files
that overlap. It says which saved data would be lost and asks before it changes anything. After writing, the board
calculates a checksum of its flash and ZeroFlasher compares it with the file.

## Boards

ESP32, S2, S3, C2, C3, C5, C6, C61, H2, P4 and ESP8266, through a CP210x, CH340 or FTDI chip or the chip's built-in USB.

Limits: boards with flash encryption can only be read, and eFuses are never written. A board that needs a lot of power
may need a powered USB hub.

## Keys

| Where | Key | Does |
|---|---|---|
| Anywhere | arrows or F X Z C, Enter, Esc | move, open, back |
| Start | M, S, H | serial monitor, settings, help |
| Write firmware | W | write |
| Files | Backspace | folder above |
| Serial monitor | Enter, R, P, B, S | send text, restart the board, pause, speed, save the log |

## Tests

- `build/zeroflasher_tests`: file checks, partition tables, plans and addresses, with generated firmware files.
- `zeroflasher_run` does the app's jobs on the command line. It was used on ESP32, S3 and C3 chips emulated by
  [Espressif's QEMU](https://github.com/espressif/qemu), with real Tasmota firmware: the flash was the same as the
  file afterwards, and backups were the same as the flash. The classic ESP32 was only tested without the helper
  program, which the emulator can't start on that chip.
- `tools/screenshots.sh` runs whole sessions on emulated boards and takes the screenshots.
- The arm64 package was also run in the [test VM](../test-env/), as a normal user, and wrote to an emulated ESP32-S3
  through Linux's FTDI driver.
- Not tested with a real board on a real Cardputer Zero yet.

## Build

```sh
sudo apt install cmake ninja-build g++ libfreetype-dev zlib1g-dev nlohmann-json3-dev libsdl2-dev
cmake -S . -B build -G Ninja && ninja -C build && build/zeroflasher_tests   # simulator and tests
ZEROFLASHER_PORTS=/dev/ttyUSB0=board build/zeroflasher
scripts/build-deb.sh   # arm64 package in dist/
```

MIT licensed. The part that talks to the chips is Espressif's
[esp-serial-flasher](https://github.com/espressif/esp-serial-flasher) (Apache-2.0), see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
