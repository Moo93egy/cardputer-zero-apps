# PortalPass: sign in to Wi-Fi with a login page

**Version 0.1.0**, not in the store. [Install](#install)

Some Wi-Fi networks, at work, in hotels or on campus, open only after you sign in on a web page. On the
Cardputer Zero that page may not appear, or its login button does nothing. PortalPass finds the page, signs in
with your own account and says what is wrong when it fails.

<p>
<img src="screenshots/01-status.png" width="320"> <img src="screenshots/03-sign-in.png" width="320">
<img src="screenshots/02-cause.png" width="320"> <img src="screenshots/05-online.png" width="320">
<img src="screenshots/04-refused.png" width="320"> <img src="screenshots/06-report.png" width="320">
</p>

(Screenshots from the built-in demo portal; names and numbers are made up.)

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/portalpass.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/392b6e8cad95f8eaee831333f6251ef44506a289/dist/portalpass_0.1.0_arm64.deb && sudo apt install -y /tmp/portalpass.deb
```

Install it before you go: the Wi-Fi with the login page has no internet yet.

## Use

1. Join the Wi-Fi in the Zero's settings, then open PortalPass.
2. If a login page is found, its fields appear. Fill them in and press Enter on the button.
3. "You are online" appears when the internet answers.

| Key | On the first screen |
|---|---|
| Enter | open the selected row; a row with a coloured dot explains a problem |
| R | check again |
| B | open the page in Chromium |
| O | type the portal's address, as your phone shows it |
| W | restart the Wi-Fi connection |
| P | the report |
| S | settings, saved sign-ins, demo portal |

Pages made by scripts need a real browser. PortalPass then starts the Chromium installed on the device, without a
window, and draws it on the small screen: Tab moves to the next field, Enter presses, Up and Down scroll, Esc opens
a menu with "Fill in my sign-in", a pointer and the text size. The red line at the bottom shows what failed.
Chromium needs much memory, so close other apps first. If the package `chromium-headless-shell` is installed, it
is used instead: it needed less than half the memory in our test.

## What it finds

- **A VPN answers the name lookups.** Tailscale puts its own name server into `/etc/resolv.conf`. Before the
  sign-in it can't answer, and it doesn't know a company's internal names, so the login button seems dead.
  PortalPass asks the Wi-Fi's own name server, over the Wi-Fi interface. It does not change the system or Tailscale.
- A Wi-Fi that uses the addresses Tailscale keeps for itself (100.64.0.0/10).
- A step of the portal that does not answer, a certificate that is not trusted, outdated encryption, a wrong clock,
  a login without encryption, and the portal's own error message.

It knows ordinary forms, redirects and hand-over pages, Cisco controllers, MikroTik's hashed login, WISPr hotspots and
portals announced by the network (RFC 8910). If a user name is asked for when *joining* the Wi-Fi, that is WPA-Enterprise:
set it in the Zero's Wi-Fi settings, there is no page.

## Report and privacy

- Every step is written to `~/PortalPass/report-<date>.txt`: addresses, answers, field names, errors. Passwords, typed
  names, cookies, tokens and link values are left out. It does hold the Wi-Fi's name and the portal's addresses and text,
  so look through it before you share it. The source of the login page is at its end, without what the fields hold.
- "Remember" keeps the sign-in in `~/.config/portalpass/config.json`, **not encrypted**, readable by your user account
  only. It is only offered on the same Wi-Fi name for the same server.
- "Automatic" signs in by itself, only over an encrypted connection with a trusted certificate.
- An untrusted certificate is never accepted without asking. Your choice is kept for that exact key.
- PortalPass signs in with your account. It does not get around a portal.

## Limits

- Tested against simulated portals and in the test VM. On one real network 0.1.0 found the login page but could not
  sign in; 0.1.1 handles that kind of page (Cisco, for visitors), and has not been back there yet.
- Sign-in with a Google or Microsoft account works at best in Chromium.
- IPv4 only.

## Build and test

`scripts/build-deb.sh` cross-builds the `.deb` on Ubuntu 24.04. For the desktop simulator:

```sh
cmake -S . -B build/sim -G Ninja && cmake --build build/sim && build/sim/portalpass_tests
PORTALPASS_DEMO=1 build/sim/portalpass
sudo tools/portal-lab.sh   # signs in to pretend portals over a virtual cable, with a dead system name server
```

MIT licensed, see [LICENSE](LICENSE) and [third-party notices](THIRD_PARTY_NOTICES.md).
