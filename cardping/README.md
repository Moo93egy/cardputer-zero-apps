# CardPing

**Version 0.4.0**, in the Cardputer Zero store. [Install](#install)

Two-player ping pong over Wi-Fi for the M5Stack Cardputer Zero: a port of
[CardPing_Multi](https://github.com/Moo93egy/CardPing_Multi) for the Cardputer and Cardputer ADV.
It plays Zero against Zero, and Zero against a Cardputer or ADV running the original firmware.

<p>
<img src="screenshots/01-play.png" width="320" alt="A match"> <img src="screenshots/03-goal.png" width="320" alt="A point">
<img src="screenshots/02-menu.png" width="320" alt="The menu"> <img src="screenshots/06-solo.png" width="320" alt="Solo play">
<img src="screenshots/05-result.png" width="320" alt="The result"> <img src="screenshots/07-settings.png" width="320" alt="Settings">
</p>

## Install

From the store app on the Cardputer Zero: search for **CardPing**. Or paste this into a terminal on the device:

```sh
curl -fLo /tmp/cardping.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/cardping_0.4.0_arm64.deb && sudo apt install -y /tmp/cardping.deb
```

The same command updates an older version.

## Play

**Solo:** press **S** in the menu and pick easy, normal or hard. No network needed.

**Two players:**

1. Put both devices on the same network (the Zero uses the connection of the system; set it up in the
   device settings). Guest networks that isolate their clients do not work.
2. One player presses **H** (host), the other **J** (join). They find each other within a second.
3. The host presses **Space** to serve. First to 7 wins.

| Key | |
|---|---|
| F / X, arrows, or ; / . | paddle up / down |
| Space or Enter | serve, rematch (host) |
| Esc | pause and resume (host); back in menus |
| Q | leave the match, back |
| N | change your name (menu) |
| T | settings: ball speed (menu) |

## Ball speed

Press **T** in the menu to set the ball speed from 50% to 200% of the original's; Z and C change it, R resets it.
It applies to solo matches and to matches you host. The host moves the ball and sends its velocity along, so every
opponent follows, a Cardputer or ADV with the original firmware and older CardPing versions included. When
you join, the host's speed counts; an ADV always hosts at 100%.

## How it works

The host simulates the match on the original 240x135 field and sends the state about 30 times per second;
the client sends its paddle. The field is only scaled to 320x170 when drawn. Packets go over UDP port 41000
and are byte for byte those of the original ([`src/protocol.h`](src/protocol.h)), plus one new packet, "leave",
which the original ignores.

Different from the original:

- Solo mode against the computer. It is limited to a player's speed and misjudges the ball by an amount that
  depends on the level (`kSkills` in `src/game.cpp`).
- New graphics: coloured table, glowing ball with a trail, sparks, goal effects, redesigned menus. `Game` holds
  the rules and `View` only draws them.
- No Wi-Fi setup screens: the system does that. The name is remembered.
- Between packets the client plays on by the same rules, bounces included, and spreads corrections over a few
  frames, so the ball moves smoothly. Its own paddle reacts at once.
- The host sends serves, bounces and goals right away instead of at the next 32 ms interval.
- The host repeats its join answer if it got lost, notices when the client disappears, and keeps the client
  connected on the result screen (the original loses it after 4 seconds).
- Esc pauses. On the Cardputer the original checks for the ASCII code 27, but its keyboard library reports
  that key as `` ` ``.

## Build

```sh
cmake -S . -B build && cmake --build build && build/cardping_tests   # tests, any Linux
scripts/build-deb.sh                                                 # arm64 .deb in dist/ (needs g++-aarch64-linux-gnu)
```

`CARDPING_FB=<file>` draws raw RGB565 frames into a plain file instead of the screen, and
`CARDPING_INPUT=<fifo>` reads `input_event` structs from a FIFO: enough to run it without a device.
