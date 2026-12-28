# ESP32Flasher

**Version 0.1.4**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

Writes firmware to ESP32 boards from the M5Stack Cardputer Zero, over USB. No computer and no internet needed.
It also backs boards up and restores them, shows and edits their partitions, and has a serial monitor.
Package `esp32flasher`, share code `ESPF`.

<p>
<img src="screenshots/02-board.png" width="320" alt="The board page"> <img src="screenshots/06-plan.png" width="320" alt="The check before writing">
<img src="screenshots/08-writing.png" width="320" alt="Writing"> <img src="screenshots/14-restore.png" width="320" alt="The backups to restore">
<img src="screenshots/10-partitions.png" width="320" alt="The partitions">
<img src="screenshots/04-wrong-chip.png" width="320" alt="A file for another chip">
<img src="screenshots/13-monitor.png" width="320" alt="The serial monitor">
</p>

Unofficial app, not affiliated with or endorsed by Espressif Systems. ESP32 is a trademark of Espressif Systems.

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/esp32flasher.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/68f01afbaf9a9fafb3354061da7de61e44e0a31f/dist/esp32flasher_0.1.4_arm64.deb && sudo apt install -y /tmp/esp32flasher.deb
```

The same command updates an older version.

Up to 0.1.3 the app was called ZeroFlasher. After installing ESP32Flasher, remove the old one with
`sudo apt remove zeroflasher`. The first start takes over its settings, and moves `~/ZeroFlasher` with your files and
backups to `~/ESP32Flasher`.

## Use

1. Set the switch on the Zero's left side to **Host** and plug the board into the USB-A or USB-C port on that side,
   with a cable that carries data.
2. Copy your `.bin` files to `~/ESP32Flasher` on the Zero, or put them on a USB drive.
3. Choose the board, then "Write", then the file. Check the list and press `Enter`.

If the board doesn't answer: hold BOOT (IO0), press RESET, let go of BOOT, and try again. A write that was interrupted
does not break the board. Connect and write again.

"Back up" saves the whole flash to `~/ESP32Flasher/backups` or to a USB drive. "Restore" lists the backups on the Zero and
on USB drives, those of this board first, and puts one back byte for byte. "Choose another file" takes a backup from any
other folder. A backup can hold passwords, such as the one of your Wi-Fi.

After "Erase all" the serial monitor shows `invalid header: 0xffffffff`. That only means that the flash is empty: write
firmware or restore a backup.

If the monitor shows `waiting for download` after writing, the board is still in its flashing mode. Unplug it and plug it
in again without holding BOOT. Chips on their built-in USB port can stay in that mode when it was entered with the button.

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

ESP32Flasher refuses a file for another chip, a damaged or cut-off file, a program that doesn't fit its slot, and files
that overlap. It says which saved data would be lost and asks before it changes anything. After writing, the board
calculates a checksum of its flash and ESP32Flasher compares it with the file.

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

- `build/esp32flasher_tests`: file checks, partition tables, plans and addresses, with generated firmware files.
- `esp32flasher_run` does the app's jobs on the command line. It was used on ESP32, S3 and C3 chips emulated by
  [Espressif's QEMU](https://github.com/espressif/qemu), with real Tasmota firmware: the flash was the same as the
  file afterwards, and backups were the same as the flash. The classic ESP32 was only tested without the helper
  program, which the emulator can't start on that chip.
- `tools/screenshots.sh` runs whole sessions on emulated boards and takes the screenshots.
- The arm64 package was also run in the [test VM](../test-env/), as a normal user, and wrote to an emulated ESP32-S3
  through Linux's FTDI driver.
- A restore was tested on an emulated C3 after a backup and an erase, also with a bootloader whose SHA-256 is out of date.
- On a real Cardputer Zero, a real ESP32-C3 was connected, backed up, erased and flashed. Restoring to a real board is not
  tested yet.

## Build

```sh
sudo apt install cmake ninja-build g++ libfreetype-dev zlib1g-dev nlohmann-json3-dev libsdl2-dev
cmake -S . -B build -G Ninja && ninja -C build && build/esp32flasher_tests   # simulator and tests
ESP32FLASHER_PORTS=/dev/ttyUSB0=board build/esp32flasher
scripts/build-deb.sh   # arm64 package in dist/
```

MIT licensed. The part that talks to the chips is Espressif's
[esp-serial-flasher](https://github.com/espressif/esp-serial-flasher) (Apache-2.0), see
[THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
