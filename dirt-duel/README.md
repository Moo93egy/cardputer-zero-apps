# Dirt Duel

**Version 0.2.0**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

Turn-based tank battles for two on the M5Stack Cardputer Zero, in the tradition of the classic artillery games:
pick weapons in turn, set angle and power, fire. The ground blasts away, tanks never break, and the most points
after ten shots each win.

<p>
<img src="screenshots/01-battle.png" width="320" alt="A battle"> <img src="screenshots/03-blast.png" width="320" alt="A hit">
<img src="screenshots/02-pick.png" width="320" alt="Picking weapons"> <img src="screenshots/05-result.png" width="320" alt="The result">
</p>

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/dirt-duel.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/dirt-duel_0.2.0_arm64.deb && sudo apt install -y /tmp/dirt-duel.deb
```

The same command updates an older version.

## Play

- **Against the computer:** easy, normal or hard. There is no clock.
- **Two players, one Zero:** hand the device over after every shot.
- **Two Zeros over Wi-Fi:** put both on the same network. One player chooses *Host over Wi-Fi*, the other *Join
  over Wi-Fi*; they find each other. The host starts. Guest networks that isolate their devices do not work.

With two players, a turn lasts 30 seconds. Then the tank fires as it is aimed.

Before a match, the players pick ten weapons each. For a quick start, set *Weapons* in the menu to *automatic*, or
press A while picking to have the rest picked for you. The picks are random. Over Wi-Fi, each player decides this for
themselves.

| Key | |
|---|---|
| Left / Right (Z / C) | turn the barrel; hold for faster |
| Up / Down (F / X) | power |
| A | while picking weapons: the game picks the rest |
| Tab, or Q / E | next weapon, or previous / next |
| M, then Left / Right | drive, four times per match |
| Enter or Space | fire |
| Esc | pause |

Who picks first shoots second. A hit on yourself gives the points to the other player. A tank can be buried under
dirt: drive out, or fire and take the damage.

## How it works

- `src/world.*` holds the rules in whole-number arithmetic. A match follows from its seed and the list of actions.
- `src/game.*` holds menus, turns, clock and the link to the other player. Over Wi-Fi only the list of actions
  travels (UDP port 41001, [`src/protocol.h`](src/protocol.h)); every packet holds the whole list, so lost packets
  need no repair and a short break in the network does not end the match. Both sides compare a hash of the battlefield
  after every shot.
- `src/ai.*` is the computer player: it tries shots on a copy of the battlefield, then spoils its aim by an amount that
  depends on the level.
- `src/view.*` draws, `src/audio.*` makes the sounds, `src/device.*` is the screen and the keyboard.

**Changing a rule or a weapon number?** Raise `kRulesVersion` in `src/world.h`, or two versions of the game will
disagree in the middle of a match. The test `same` fails when the results change.

## Build

```sh
cmake -S . -B build && cmake --build build && build/dirtduel_tests   # tests, any Linux
build/dirtduel_balance 50 1                                          # what every weapon is worth (0 easy .. 2 hard)
build/dirtduel_shots /tmp                                            # pictures of a scripted match
scripts/build-deb.sh                                                 # arm64 .deb in dist/ (needs g++-aarch64-linux-gnu)
```

`DIRTDUEL_FB=<file>` draws raw RGB565 frames into an existing plain file instead of the screen, `DIRTDUEL_INPUT=<fifo>`
reads `input_event` structs from a FIFO, and `DIRTDUEL_FPS=1` prints the frame rate.
