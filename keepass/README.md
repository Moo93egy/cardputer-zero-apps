# KeeZero

**Version 0.2.0**, in the Cardputer Zero store. [Install](#install)

A KeePass password manager for the **M5Stack Cardputer Zero**. Open your `.kdbx` vault, browse,
search and edit it, generate passwords, see live two-factor (TOTP) codes, and reach the same
vault from your phone or PC through a built-in web console or a copy on USB/SD.

| Groups | Entry | Edit | Generator | Web console | Unlock |
| --- | --- | --- | --- | --- | --- |
| ![](screenshots/groups.png) | ![](screenshots/entry.png) | ![](screenshots/editor.png) | ![](screenshots/generator.png) | ![](screenshots/web.png) | ![](screenshots/unlock.png) |

## Install

From the store app on the Cardputer Zero: search for **KeeZero**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/keezero.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/KeeZero_0.2.0_rev1_arm64.deb && sudo apt install -y /tmp/keezero.deb
```

The same command updates an older version.

## Features

- KDBX 3.1 and KDBX 4.0/4.1 (KeePass 2, KeePassXC, KeePassDX, Strongbox, Keepassium)
- AES-256 and ChaCha20 ciphers; Argon2d, Argon2id and AES-KDF key derivation
- Password, key file (XML v1/v2 `.key`/`.keyx`, 32-byte binary, 64-char hex, any file) or both
- TOTP codes: `otp` URIs (KeePassXC/KeePassDX), legacy `TOTP Seed`/`TOTP Settings`, KeePass 2.47+
  `TimeOtp-*` fields, SHA-1/256/512, 6–8 digits, Steam Guard
- Search across titles, user names, URLs, notes, tags and group names
- `{REF:...}` field references, expiry dates, custom fields (protected ones stay hidden)
- Add, edit, move and delete entries (title, user, password, URL, notes, tags, 2FA key, extra
  fields) and groups; recycle bin like KeePass; old versions kept in each entry's history
- Password generator (length 4–64, character classes, avoid look-alikes; strength shown)
- New databases (KDBX 4, AES-256, Argon2id tuned to about 1 s on the device) and changing the
  master password
- Web console for a phone or PC on the same network (see below)
- Copy the vault to a USB stick or SD card from the menu
- Auto-lock after 2 minutes idle (configurable), `L` locks immediately

Not supported: Twofish cipher (rare), YubiKey challenge-response, KeePass 1.x `.kdb` files,
viewing or adding attachments (existing ones are kept when you save).

## Saving

Every change is saved at once:

1. The new file is encrypted with a fresh seed and IV, then decrypted again in memory and
   compared with what was meant to be written. If they differ, nothing is replaced.
2. If the file on disk changed since KeeZero opened it (Syncthing, a PC), it is not overwritten:
   the changes go to `<name>-conflict-<time>.kdbx` next to it and KeeZero switches to that copy.
   Merge the two in KeePassXC (Database → Merge).
3. The first save of a session copies the previous file to `~/.local/share/keezero/backups/`
   (the newest 10 per database are kept; Menu → Backups shows how many).
4. The new file is written to a temporary file, synced, read back, and renamed over the old one.

Files written by KeeZero open in KeePassXC, KeePassDX, Strongbox and pykeepass; the tests check
this for KDBX 3.1 and 4.

## Web console

Menu (`M`) → **Web console** starts a small HTTPS server on port 8443 while the vault is unlocked.
The screen shows a QR code with the address, a one-time **access code** and the certificate
fingerprint. Open the address on your phone or PC (same Wi-Fi), accept the self-signed
certificate (check that the fingerprint matches), and type the code.

In the browser you can browse and search the vault, copy user names, passwords and live 2FA codes,
add and edit entries and groups (with a password generator), move or delete them, and download
the `.kdbx` file to open in KeePassXC/KeePassDX. Changes are saved on the device as above.

Safety: it is off until you turn it on, shows a **WEB** badge on every screen while running, and
stops when the vault locks, when KeeZero exits, after 10 minutes without requests, or after 5
wrong codes. Every start makes a new code. Sessions use HttpOnly/SameSite cookies, every API call
needs a custom header, and pages are served with a strict Content-Security-Policy. Anyone on your
network who sees the code can read and change your passwords, so only use it on networks you trust
and stop it when you are done (`Enter` on the Web console screen).

## Copy to phone or PC

- Menu → **Copy vault to USB / SD card** writes the encrypted `.kdbx` to a USB stick, the SD
  card's boot partition (`/boot/firmware`) or `~/keepass` (never overwriting a different file).
- Web console → **Download .kdbx**.
- Or keep the file in sync with Syncthing; conflicting edits are kept as separate copies.

## Getting your database onto the device

KeeZero scans these folders for `*.kdbx` (newest first): `~/keepass`, `~/KeePass`,
`~/Documents`, `~/Sync`, `~/Nextcloud`, `~/Downloads`, `~` (and the same folders of every user under `/home`), `/boot/firmware` (the SD card's FAT
partition, which you can write from any PC), and USB sticks under `/media`, `/mnt`, `/run/media`.
A key file named like the database (`Personal.kdbx` + `Personal.keyx`) is picked automatically.

To start from scratch, press `N` in the database list to create a new database in `~/keepass`.

## Keys

| Screen | Keys |
| --- | --- |
| Database list | ↑/↓ (or F/X) move, Enter open, N new database, R rescan, Esc twice exits |
| Unlock | type the password, Enter unlock, Tab show/hide, ↓ then Enter choose a key file, Esc database list |
| Groups | ↑/↓ move, Enter or C open, N new entry, G new group, E edit (entry or rename group), D delete, M menu, S search, Esc or Z back (at the top: lock), L lock |
| Search | type to filter, ↑/↓ (Fn arrows) select, Enter open, Esc back |
| Entry | ↑/↓ move, Enter show field large, Space reveal, P password, U user, T TOTP code, E edit, M move, D delete, Esc back |
| Edit entry | ↑/↓ move, Enter edit field, G generator, Tab/Space show password, S save, Esc back (asks before dropping changes) |
| Text field | type, ←/→ move, Enter done (Tab for notes), Tab show/hide secrets, Esc cancel |
| Generator | ←/→ length, 1–5 toggle a-z, A-Z, 0-9, symbols, avoid look-alikes, Space new, Enter use |
| Menu | Save now, Web console, Password generator, Copy vault to USB/SD, Change master password, Empty recycle bin, Backups, Database file, Lock |

Holding Esc returns to the launcher as usual.

## Settings

`~/.config/keezero/keezero.conf` (created after the first unlock; it never contains secrets):

```ini
last_database=/home/pi/keepass/Personal.kdbx
last_key_file=
lock_after_seconds=120     # 0 disables auto-lock
extra_dirs=/srv/vault:/home/pi/other   # more folders to scan
gen_length=20              # password generator defaults
gen_classes=aA1#           # a=a-z A=A-Z 1=0-9 #=symbols, add ! to avoid look-alikes
web_port=8443
```

The web console's certificate is kept in `~/.config/keezero/web-cert.pem` and `web-key.pem`
(delete both to make a new one).

## Security notes

- The decrypted database stays in memory only; saved files are always encrypted. On lock or exit every decrypted string, key and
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
scripts/build-deb.sh                         # -> dist/KeeZero_0.2.0_rev1_arm64.deb
scp dist/KeeZero_*.deb pi@cardputer:~ && ssh pi@cardputer sudo apt install ./KeeZero_*.deb
```

Headless screenshots (used for the store images): set `KEEZERO_SCRIPT`, for example
`KEEZERO_SCRIPT="type:cardputer enter wait:3000 shot:/tmp/a.png quit" ./build/desktop/keezero`.
Tokens: `type:<text>` (`~` = space), `up down left right enter esc tab bs del home end pgup pgdn`,
`char:<c>`, `wait:<ms>`, `shot:<file.png>`, `quit`. `KEEZERO_DB` opens a given file directly.
In the desktop build only, `KEEZERO_TEST_CODE_FILE=<path>` writes the web console's access code to
a file so browser tests can sign in.

Test vaults in `tests/data` use the password `cardputer` (KDBX 3.1 from KeePassXC 2.7, KDBX 4 with
Argon2d, key-file variants). The sample content is fictional.

## Publishing

`app-builder.json` holds the store listing. Publish with
[`czdev`](https://github.com/CardputerZero/AppBuilder): `czdev login`, then
`czdev publish --deb dist/KeeZero_0.2.0_rev1_arm64.deb`. The first release needs a short video
of the app running on a real device in the store PR.

## License

MIT. See `THIRD_PARTY_NOTICES.md` for bundled components.
