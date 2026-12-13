# KeeZero

A read-only KeePass password viewer for the **M5Stack Cardputer Zero**. Open your `.kdbx`
vault, browse or search it, read user names and passwords in a large colour-coded font, and
see live two-factor (TOTP) codes.

| Unlock | Groups | Entry | TOTP | Search |
| --- | --- | --- | --- | --- |
| ![](screenshots/unlock.png) | ![](screenshots/groups.png) | ![](screenshots/entry.png) | ![](screenshots/totp.png) | ![](screenshots/search.png) |

## Features

- KDBX 3.1 and KDBX 4.0/4.1 (KeePass 2, KeePassXC, KeePassDX, Strongbox, Keepassium)
- AES-256 and ChaCha20 ciphers; Argon2d, Argon2id and AES-KDF key derivation
- Password, key file (XML v1/v2 `.key`/`.keyx`, 32-byte binary, 64-char hex, any file) or both
- TOTP codes: `otp` URIs (KeePassXC/KeePassDX), legacy `TOTP Seed`/`TOTP Settings`, KeePass 2.47+
  `TimeOtp-*` fields, SHA-1/256/512, 6–8 digits, Steam Guard
- Search across titles, user names, URLs, notes, tags and group names
- `{REF:...}` field references, expiry dates, custom fields (protected ones stay hidden)
- Auto-lock after 2 minutes idle (configurable), `L` locks immediately
- **Read-only**: the file is never written. No network access at all.

Not supported: Twofish cipher (rare), YubiKey challenge-response, KeePass 1.x `.kdb` files,
editing, attachments' contents.

## Getting your database onto the device

KeeZero scans these folders for `*.kdbx` (newest first): `~/keepass`, `~/KeePass`,
`~/Documents`, `~/Sync`, `~/Nextcloud`, `~/Downloads`, `~` (and the same folders of every user under `/home`), `/boot/firmware` (the SD card's FAT
partition, which you can write from any PC), and USB sticks under `/media`, `/mnt`, `/run/media`.
A key file named like the database (`Personal.kdbx` + `Personal.keyx`) is picked automatically.

Keeping the vault in sync with Syncthing is a good fit: KeeZero only reads the file.

## Keys

| Screen | Keys |
| --- | --- |
| Database list | ↑/↓ (or F/X) move, Enter open, R rescan, Esc twice exits |
| Unlock | type the password, Enter unlock, Tab show/hide, ↓ then Enter choose a key file, Esc database list |
| Groups | ↑/↓ move, Enter or C open, Esc or Z back (at the top: lock), S search, L lock |
| Search | type to filter, ↑/↓ (Fn arrows) select, Enter open, Esc back |
| Entry | ↑/↓ move, Enter show field large, Space reveal, P password, U user, T TOTP code, Esc back |

Holding Esc returns to the launcher as usual.

## Settings

`~/.config/keezero/keezero.conf` (created after the first unlock; it never contains secrets):

```ini
last_database=/home/pi/keepass/Personal.kdbx
last_key_file=
lock_after_seconds=120     # 0 disables auto-lock
extra_dirs=/srv/vault:/home/pi/other   # more folders to scan
```

## Security notes

- The database is decrypted in memory only. On lock or exit every decrypted string, key and
  buffer is overwritten before it is freed (`OPENSSL_cleanse`), including the XML parser's heap.
- Integrity is checked before anything is shown: header SHA-256 and HMAC-SHA-256 for every
  block (KDBX 4), stream start bytes, block hashes and header hash (KDBX 3.1).
- The password is kept in a fixed buffer; only bullets reach the UI unless you press Tab.
- Core dumps are disabled and the process is marked non-dumpable.
- Crypto comes from OpenSSL (system `libcrypto`) and the reference Argon2 implementation, the
  same Argon2 code KeePassXC uses.
- Argon2 settings are limited by the device's RAM (512 MB). KeePassXC's default (64 MiB) unlocks
  in a few seconds; the unlock screen warns if a database asks for more memory than is free.

## Building

Desktop simulator (Linux; needs `cmake ninja-build libsdl2-dev libfreetype-dev libpng-dev
zlib1g-dev libssl-dev`):

```sh
cmake --preset desktop && cmake --build --preset desktop
ctest --preset desktop                       # database reader tests
./build/desktop/keezero                      # SDL window, PC keyboard
```

Device package (cross-compiles with the Cardputer Zero BSP sysroot, downloaded on first run;
needs `gcc-aarch64-linux-gnu g++-aarch64-linux-gnu`):

```sh
cmake --workflow --preset cp0-package        # -> dist/KeeZero_0.1.0_rev1_arm64.deb
scp dist/KeeZero_*.deb pi@cardputer:~ && ssh pi@cardputer sudo apt install ./KeeZero_*.deb
```

Headless screenshots (used for the store images): set `KEEZERO_SCRIPT`, for example
`KEEZERO_SCRIPT="type:cardputer enter wait:3000 shot:/tmp/a.png quit" ./build/desktop/keezero`.
Tokens: `type:<text>` (`~` = space), `up down left right enter esc tab bs del home end pgup pgdn`,
`char:<c>`, `wait:<ms>`, `shot:<file.png>`, `quit`. `KEEZERO_DB` opens a given file directly.

Test vaults in `tests/data` use the password `cardputer` (KDBX 3.1 from KeePassXC 2.7, KDBX 4 with
Argon2d, key-file variants). The sample content is fictional.

## Publishing

`app-builder.json` holds the store listing. Publish with
[`czdev`](https://github.com/CardputerZero/AppBuilder): `czdev login`, then
`czdev publish --deb dist/KeeZero_0.1.0_rev1_arm64.deb`. The first release needs a short video
of the app running on a real device in the store PR.

## License

MIT. See `THIRD_PARTY_NOTICES.md` for bundled components.
