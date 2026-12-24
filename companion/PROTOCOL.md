# ZeroLink protocol, version 1

The contract between the phone app (`android/`) and the device service (`device/`).
Change both sides and this file together.

## Pairing link

The device shows a QR code with this link. It is valid while the pairing screen is open, for at most
10 minutes, and for one phone:

    zerolink://pair?v=1&i=<device id>&n=<name>&s=<secret>&h=<IPv4>&p=<TCP port>

- `i`: 16 hex digits. The Bluetooth name is `ZeroLink-` and the last 4 digits in upper case. Advertisements also carry
  manufacturer data for company 0xFFFF with the last 4 bytes of `i`; the phone finds the device by these.
- `s`: 16 random bytes, base64url without padding. It never travels over the air.
- `h`: empty when the device has no network. The phone then uses Bluetooth LE.

The second code of the pairing page is for a browser, on a phone without the Android app. It holds the same secret:

    http://<IPv4>:8638/#<secret>

A browser does not send what is behind the `#`. The page removes it from the address and pairs like the app does.

## Transports

All carry the same messages.

**TCP**, port 8637: each message is a 4-byte big-endian length and then the bytes, at most 1 MiB.

**WebSocket**, `ws://<IPv4>:8638/ws`, for the page in `device/web`: each message is one binary frame, at most 1 MiB.
Only the page itself may open it (the `Origin` must match).

**Bluetooth LE**: service `7a65726f-6c69-4e6b-8001-00805f9b34fb`.

| Characteristic | UUID | Use |
|---|---|---|
| RX | `7a65726f-6c69-4e6b-8002-00805f9b34fb` | phone writes, with response |
| TX | `7a65726f-6c69-4e6b-8003-00805f9b34fb` | device notifies |

A message is cut into fragments of at most (MTU - 3) bytes. The first byte of a fragment is 1 on the
last fragment of a message and 0 otherwise. A message over LE is at most 64 KiB. The device serves one
LE phone at a time.

## Handshake

1. Phone sends, in clear: `{"v":1,"k":"<key id>","e":"<P-256 public key>","n":"<16 random bytes>"}`
2. Device answers, in clear: `{"v":1,"e":"...","n":"..."}` or `{"v":1,"err":"unknown_key"}`

`k` is `pair` for a new phone (the pre-shared key is the QR secret) or the phone id given at pairing
(the key is the 32 bytes given then). `e` is an uncompressed point (65 bytes). Binary values are
base64url without padding.

    salt = SHA-256(phone hello bytes || device hello bytes)
    keys = HKDF-SHA256(ikm = ECDH secret || pre-shared key, salt, info = "zerolink v1", 64 bytes)

The first 32 bytes encrypt phone to device, the last 32 device to phone. Every later message is
AES-256-GCM with a 12-byte nonce: 4 zero bytes and a 64-bit big-endian counter that starts at 0 for
each direction. A message that does not decrypt closes the connection. The phone knows the device is
genuine when the first answer decrypts, and the other way round.

## Messages

The first decrypted byte is the type: 0 is JSON, 1 is an upload chunk (4-byte big-endian upload id,
then data; no answer).

    request   {"id": 7, "m": "status", "p": {}}
    answer    {"id": 7, "r": {...}}   or   {"id": 7, "e": {"code": "...", "msg": "..."}}
    event     {"ev": "job", "p": {...}}

| Method | Parameters | Result |
|---|---|---|
| `pair` | `name` | `phone`, `key` (base64url), `device`, `name`. The only method allowed on a `pair` session |
| `status` | | `id`, `name`, `version`, `model`, `os`, `uptime`, `battery` (-1 if unknown), `charging`, `temp`, `cpu` (percent of all cores, -1 if unknown), `memTotal`, `memFree`, `swapTotal`, `swapFree`, `diskTotal`, `diskFree`, `ssid`, `signal`, `ip`, `port` |
| `details` | | `kernel`, `cores`, `freq`, `freqMax` (MHz), `load` (3 numbers), `processes`, `packages`, `apps`, `volts`, `received`, `sent`, `disks` (`path`, `total`, `free`), `top` (`name`, `memory` of the largest processes) |
| `wifi.scan` | `sudo`, `cached` | `networks`: list of `ssid`, `signal`, `security` (`open`, `wpa`, `sae`, `enterprise`), `saved`, `active`. Needs `sudo` when the last scan is old and the user may not start one; `cached` accepts the old one |
| `wifi.connect` | `ssid`, `psk`, `hidden`, `sudo` | `ssid`, `ip` |
| `apps.list` | | `apps`: list of `pkg`, `version`, `title`, `removable` |
| `store` | | `apps`: the store catalogue as `pkg`, `title`, `version`, `summary`, `icon`. For the page when the phone has no internet; otherwise the page and the Android app read the catalogue themselves |
| `apps.install` | `pkg`, `sudo` | `job` |
| `apps.fetch` | `url` (https), `name`, `pkg`, `size`, `sha256`, `token` (all but `url` may be empty), `sudo` | `job`. Installs a `.deb` from any address, which is never logged because it may hold a key. With a `token`, `url` is the address of a release file or a file in a branch at `https://api.github.com/`; the token goes only there and is not kept. The page needs this, because a browser hides where GitHub redirects to |
| `apps.remove` | `pkg`, `sudo` | `job` |
| `jobs` | | `jobs`: the running job and the last finished ones |
| `upload.begin` | `name`, `size`, `kind` | `upload`. Not over Bluetooth |
| `upload.end` | `upload`, `sha256`, `sudo` | `path` for `kind` `file`, `job` for `deb` |
| `upload.cancel` | `upload` | |
| `power` | `action` (`reboot`, `poweroff`), `sudo` | |
| `phones` | | `phones`: list of `id`, `name`, `added`, `self` |
| `phones.remove` | `phone` | |

`job`: `id`, `kind` (`install`, `remove`), `pkg`, `title`, `state` (`queued`, `downloading`, `installing`, `removing`,
`done`, `failed`), `percent`, `error`. Every change is also sent as a `job` event.

`kind`: `file` (saved in `~/Downloads`) and `deb` (installed).

### Error codes

| Code | Meaning |
|---|---|
| `need_password` | the step needs root and no `sudo` password was given |
| `wrong_password` | sudo refused the password |
| `needs_wifi` | not possible over Bluetooth, or the device is offline |
| `wrong_wifi_password`, `wifi_failed` | the network could not be joined |
| `not_found`, `bad_request`, `unsupported`, `busy`, `failed` | as named; `msg` says more |

`sudo` is the password of the device's own user. The service keeps it in memory for 10 minutes, or
until the waiting jobs are done, and never writes it down.
