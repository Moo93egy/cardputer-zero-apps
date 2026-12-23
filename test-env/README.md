# Cardputer Zero test environment

Test every app in this repo on an emulated Cardputer Zero before publishing to the Store:
install the real arm64 `.deb`, launch it the way APPLaunch does, press keys, take
320×170 screenshots, and check the package against the Store's rules.

![Template app running in the VM: launch, key 6 (theme), key 7 (info)](docs/template-smoke.png)

## What it emulates

| Device | Test VM (QEMU `virt`, arm64) |
|---|---|
| Raspberry Pi CM0, 4× Cortex-A53 | `-cpu cortex-a53 -smp 4` (catches binaries built for newer CPUs) |
| CardputerZero OS (Debian 13 arm64) | the **official image's root filesystem**, or a Debian 13 stand-in |
| 320×170 LCD at `/dev/fb_lcd` (`/dev/fb0` may be HDMI) | virtio-gpu fixed at 320×170: `/dev/fb0` (32 bpp), with `/dev/fb_lcd` linked to it |
| 46-key keyboard (tca8418) on `/dev/input/event*` | virtio keyboard sending standard PC key codes; the device's Fn/sym-layer codes are not reproduced, so test those combos on hardware |
| APPLaunch runs `Exec=` from `/usr/share/APPLaunch/applications/*.desktop` | `cz.py launch` reads the same entry and runs it from `/usr/share/APPLaunch` |
| Audio | virtio sound, recorded to `.cache/run/audio.wav` |

The image's Raspberry Pi kernel can't run on QEMU, so the VM boots a stock Debian
arm64 kernel with a tiny initramfs (`vm/`) and then hands over to the image's own
systemd. The base image is never modified; each boot writes to a throwaway overlay.

**Not emulated:** camera, IMU, Cap modules (LoRa, CC1101), HDMI out, battery, Wi‑Fi
(the VM has wired NAT networking instead). Test those on the real device.

## Quick start (Linux, or WSL2 on Windows)

```bash
sudo apt-get install -y qemu-system-arm qemu-utils dpkg kmod cpio zstd xz-utils \
  openssh-client python3 mmdebstrap qemu-user-static e2fsprogs dosfstools fdisk

test-env/setup.sh                    # official M5Stack image (~1.8 GB download, ~16 GB sparse)
# or: test-env/setup.sh --image standin   # Debian 13 arm64, no M5Stack packages, needs sudo

test-env/test-app.sh podshelf        # lint + install + launch + screenshots
```

Results land in `test-env/results/<app>/`: `01-launch.png`, one PNG per key step,
`app.log` (the app's stdout/stderr), `lint.txt`, `report.json`. The PNGs are exactly
320×170, so they can go straight into `store.screenshots` in `app-builder.json`.

On Windows, use WSL2 with Ubuntu 24.04. Add `--display gtk` to `cz.py boot` to watch
the screen live in a WSLg window.

## Driving the VM by hand

```bash
python3 test-env/cz.py boot                 # ~35 s to SSH under emulation
python3 test-env/cz.py install podshelf/dist/podshelf_0.1.0_arm64.deb
python3 test-env/cz.py launch podshelf      # package name or a .desktop path
python3 test-env/cz.py key down down enter  # also: esc, tab, ctrl+c, 6, ...
python3 test-env/cz.py type "hello world"
python3 test-env/cz.py screenshot shot.png
python3 test-env/cz.py alive                # is the app still running?
python3 test-env/cz.py ssh                  # shell; or: cz.py ssh journalctl -b
python3 test-env/cz.py stop
```

On the official image APPLaunch itself draws on the VM screen after boot, so
`cz.py screenshot` right after `boot` shows the real launcher. `launch` pauses
APPLaunch first, as the launcher does when it starts an app.

## Per-app conventions

- `<app>/scripts/build-deb.sh` builds the arm64 package into `<app>/dist/` (used by CI).
- `<app>/smoke.json` (optional) scripts the smoke test:

  ```json
  {"wait": 15, "keys": ["down", "enter", "sleep:2", "type:hello", "esc"], "user": "root"}
  ```

  Each key step takes a screenshot. `sleep:N` waits without one.
- `<app>/vm-test.sh` (optional) runs on the host after the smoke test, while the VM still runs. It gets the results
  folder and drives the VM with `cz.py ssh`, `key` and `screenshot`. It must exit with 0.

## Checks

`lint.py <app> [deb]` fails on what the Store or the device would reject:

- not `arm64`, invalid package name, placeholder `Maintainer`
- no `/usr/share/APPLaunch/applications/*.desktop`, `Exec=` missing from the package,
  not executable, not an aarch64 ELF, or containing shell characters APPLaunch refuses
- a systemd system service that runs as root (`czdev publish` rejects these; the
  Template ships one by default)
- `app-builder.json` version not matching the `.deb`, and every rule in the Store's
  own `store_meta_policy.py` (fetched from CardputerZero/packages, the same script
  `czdev publish` runs): categories, 320×170 screenshots, 128–512 px square icon,
  share code, licence, TODO placeholders

`cz.py smoke` passes when the package installs with its dependencies, has a launcher
entry, the app is still running after launch and after the key steps, and the
screen is 320×170 and not blank.

## CI

`.github/workflows/app-tests.yml` runs for every folder with an `app-builder.json`:
build → lint → smoke test → upload screenshots and logs as an artifact. Pull
requests use the cached Debian 13 stand-in; the weekly run and manual runs
(`workflow_dispatch`, choose `official`) use the official image.

## Files

| Path | What it does |
|---|---|
| `setup.sh` | one-time setup: kernel, initramfs, SSH key, base image |
| `cz.py` | boot/stop the VM, install, launch, keys, screenshots, smoke test |
| `lint.py` | package + store metadata checks |
| `test-app.sh` | lint + smoke for one app folder |
| `vm/fetch_image.py` | downloads the image M5 Imager uses, verifies SHA-256, converts to qcow2 |
| `vm/fetch_kernel.py` | downloads a Debian (or Ubuntu) arm64 kernel + busybox |
| `vm/build_initramfs.sh`, `vm/init` | initramfs that loads virtio drivers and boots the image's root partition |
| `vm/inject/` | files added to the VM's root disk at boot: networking for QEMU, sshd, hides the text console |
| `vm/make_standin_image.sh` | builds the Debian 13 stand-in disk with the official partition layout |
