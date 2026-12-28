# Zutty

**Version 0.1.1**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

A terminal for switches, routers, controllers and servers on the M5Stack Cardputer Zero, in the manner of PuTTY:
USB serial consoles, SSH, Telnet and raw TCP, with saved sessions. Package `zutty-zero`, share code `ZTTY`.

<p>
<img src="screenshots/01-home.png" width="320" alt="The saved sessions and a plugged-in adapter"> <img src="screenshots/02-serial.png" width="320" alt="A switch on a serial console">
<img src="screenshots/07-ssh.png" width="320" alt="An SSH session"> <img src="screenshots/08-colours.png" width="320" alt="A full-screen menu with colours">
<img src="screenshots/03-menu.png" width="320" alt="The menu of a session"> <img src="screenshots/12-new-serial.png" width="320" alt="A new serial session">
</p>

Unofficial app, not affiliated with or endorsed by the makers of PuTTY. It is also not the
[Zutty terminal for X11](https://packages.debian.org/trixie/zutty) in Debian. That one's package is called `zutty`, this
one's `zutty-zero`, and both can be installed.

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/zutty-zero.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/849861fa95e5a22155193dd1de027e06baa4b027/dist/zutty-zero_0.1.1_arm64.deb && sudo apt install -y /tmp/zutty-zero.deb
```

The same command updates an older version.

## Use

**Serial console:** set the switch on the Zero's left side to **Host** and plug the console cable or USB-serial adapter
into the USB-A or USB-C port on that side. It appears at the top of the list. Press `Enter`. `E` changes its speed and
line settings. If the text is unreadable, open the menu with `fn+Q` and choose "Find the speed".

Devices write to a serial line for 80 columns. Lines that don't fit the letter size are folded at a space or after a row of dots, and the part
below is indented a little. The smallest letters show all 80 columns.

**SSH, Telnet, raw TCP:** press `N`, fill in the host and choose "Save" or "Connect without saving". It doesn't matter
whether the Zero is on Wi-Fi or Ethernet.

In a session every key goes to the other side, `Esc` included, except these:

| Key | Does |
|---|---|
| fn+Q | menu: F keys, break, copy and paste, speed, colours, log, save, close |
| fn+W, fn+E | scroll back and forward |
| fn+S, fn+D | smaller and larger letters |
| Ctrl+1 to Ctrl+0 | F1 to F10 |

"Leave it open" in the menu goes back to the list while the session carries on. In the list, `N` makes a session, `E`
edits, `M` has the rest, `H` is the help.

**Sessions from PuTTY:** on the Windows PC run
`reg export HKCU\Software\SimonTatham\PuTTY\Sessions putty.reg`, copy the file to a USB drive, then `M`, "Import sessions
from PuTTY". Zutty says what it could not take over.

## What it can do

| | |
|---|---|
| Serial | any speed the adapter can do, 5 to 8 data bits, no, odd, even, mark or space parity, 1 or 2 stop bits, XON/XOFF, RTS/CTS, break, DTR and RTS, finds the speed, carries on after the cable was unplugged |
| SSH | password or key, a host in between, local, remote and dynamic tunnels, compression, keepalives, a command instead of a shell |
| Telnet, raw | terminal size and type, line editing, local echo, new line settings, break, keepalives |
| Terminal | xterm and VT100, 256 and true colours, line drawing, UTF-8, ISO 8859-1 and CP437, 2000 lines to scroll back, five letter sizes, 80 x 24 with a moving view, five colour schemes |
| Logs | readable text or everything, to `~/Zutty/logs` or a USB drive |

## Passwords and keys

- Zutty never saves passwords or passphrases. `ssh` asks for them in the terminal each time.
- To log in without a password, make a key pair (`M`, "SSH keys", `N`) and choose "Put my key on this host" in the
  session's menu. Keys are in `~/.ssh`, readable only by your user. Without a passphrase, anyone who has the Zero or its SD
  card can use them.
- The saved sessions are in `~/.config/zutty-zero/sessions.json`, readable only by your user. They hold host and user
  names, no secrets.
- Host keys: `ssh` shows a new host's fingerprint and asks. If the key of a known host has changed, it refuses, and Zutty
  explains what that can mean.
- "Old devices" allows outdated encryption for one session, for switches that know nothing newer. It is weak.
- Telnet and raw connections are not encrypted. A log contains whatever was on the screen.

## Not in this version

X11 forwarding, agent forwarding, proxies, file transfer (SFTP, SCP, Zmodem), Rlogin and SUPDUP, DSR/DTR flow control, and a break
over SSH. PuTTY's `.ppk` keys must first be exported as OpenSSH keys in PuTTYgen. Arabic, Chinese, Japanese and Korean
letters show as boxes in the terminal.

## Tests

- `tests/run.sh` (as root) starts real OpenSSH and Telnet servers, an SSH server that only knows outdated encryption,
  and a simulated serial switch, and runs the app's connections against them. The terminal has its own tests.
- The same tests, and runs with thousands of random keys and random bytes, passed with the address sanitizer.
- `tools/screenshots.sh` runs whole sessions in the simulator and takes the screenshots.
- Not tested yet: a real Cardputer Zero, a real console cable or adapter, real old network equipment, and a `.reg` file
  from a real PuTTY.

## Build

```sh
sudo apt install cmake ninja-build g++ libfreetype-dev nlohmann-json3-dev libsdl2-dev openssh-client
cmake -S . -B build/sim -G Ninja && ninja -C build/sim   # simulator and tests
ZUTTY_PORTS=/dev/ttyUSB0=adapter build/sim/zutty-zero
scripts/build-deb.sh   # arm64 package in dist/
```

MIT licensed. SSH is done by the system's OpenSSH, see [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
