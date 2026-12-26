# ZeroKick

**Version 0.8.4**, waiting for review in the Cardputer Zero store, available here now. [Install](#install)

Six-a-side football in 3D for the M5Stack Cardputer Zero, drawn on its 3D chip at 60 frames per second.
Package `zerokick`, share code `KICK`.

<p>
<img src="screenshots/01-play.png" width="320" alt="A match"> <img src="screenshots/02-goal.png" width="320" alt="A goal">
<img src="screenshots/03-replay.png" width="320" alt="The replay"> <img src="screenshots/04-teams.png" width="320" alt="Choosing teams">
<img src="screenshots/05-night.png" width="320" alt="A night match"> <img src="screenshots/06-title.png" width="320" alt="The title screen">
</p>

- 30 countries, five from each continent, and 5 big clubs. All clubs and players are invented.
- Two halves of two minutes against the computer (easy, normal, hard), with throw-ins, corners, free kicks,
  penalties, extra time ("the next goal wins") and a penalty shootout.
- Two players on one Zero with two controllers, or Zero against Zero over Wi-Fi, see below.
- A replay of every goal, day, night or rain, and sound that is computed, not recorded.
- Game controllers by USB or Bluetooth, and picture and sound on an HDMI monitor, see below.
- Planned: two against two.

## Install

Paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/zerokick.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/zerokick_0.8.4_arm64.deb && sudo apt install -y /tmp/zerokick.deb
```

The same command updates an older version.

## Keys

| Key | With the ball | Without |
|---|---|---|
| F Z X C or the arrows | run | run |
| J | pass: a tap to the closest, held longer to one further away | tap: change player, hold: the closest one goes for the ball |
| K | shoot, hold for power | slide |
| I | long high ball, cross; held longer it goes further | call a team-mate to help |
| L | sprint: hold, or tap to keep running | the same |
| Esc | pause | pause |

A pass goes when the key comes up, after half a second at the latest; a green bar shows how far. Team-mates help: one of
them runs behind the defence now and then, and after a short pass the passer runs on and can have the ball back.

After a pass the receiver comes for the ball by himself, whatever direction is still held; that direction counts as soon
as he has it. To leave the ball to somebody else, change the player. A pass or shot asked for shortly before the ball
arrives is played first time. On Easy the computer reads passes late, tackles rarely and stays behind the receiver of a
high ball; Normal does some of that, Hard hardly any.

## The cup

**Cup** in the menu: choose a team and how good the computer plays. 16 teams play in four groups; countries meet
countries, and a club also meets the other clubs. Every team plays three group matches, which may end level. The first
two of each group go on to the quarter-finals, then come the semi-finals and the final. Level on points, the goal
difference counts, then the goals scored, then the draw. The other matches are drawn by lot, better teams win more often.

The cup is saved after every match. Leaving a match does not count, it is played again from the start.

## Controllers

The keyboard stays simple; a controller can do more. The buttons are named as on the connected one, here Xbox:

| Button | With the ball | Without |
|---|---|---|
| Stick | run in every direction, slowly when pushed half | the same |
| A | pass: a tap to the closest, held longer to one further away | tap: change player, hold: the closest one goes for the ball |
| B | shoot, hold for power | slide |
| X | long high ball, cross | call a team-mate to help |
| Y | through ball into the space in front of a team-mate, held longer: further | |
| RB, RT | sprint | sprint |
| LB | | change player |
| LT | close control: slower, harder to rob | face the opponent, wins the ball more often |
| LB or LT, with B | chip over a goalkeeper who has come out | |
| Right stick | pass that way | change to the player that way |

**Settings > Controller** has the presets *Standard*, *Shoot on the left* (X shoots, B crosses) and *Simple* (the four
moves of the keyboard, every shoulder button sprints). There every move can also get another button, and rumble can be
turned off. Xbox, PlayStation, Nintendo and NES/SNES style controllers each remember their own choice.

Plug a controller into the USB port, or pair it by Bluetooth once: put it into pairing mode and run

```sh
bluetoothctl --timeout 20 scan on           # shows its address
bluetoothctl pair AA:BB:CC:DD:EE:FF && bluetoothctl trust AA:BB:CC:DD:EE:FF && bluetoothctl connect AA:BB:CC:DD:EE:FF
```

A PlayStation 3 controller works by cable; press its PS button. By Bluetooth it depends on the system.
On USB copies of the NES and SNES controllers, Select plays the high ball and a direction tapped twice sprints,
because the NES one has only two other buttons. In the menus, A means yes on them.

The switch between the USB-A and the left USB-C port must be on "host".
A controller can come and go while the game runs. The game reads the kernel's input devices itself, so anything Linux
knows as a gamepad or joystick works. In the menus, the lower button means yes and the right one goes back.

## HDMI

Plug in a monitor before or during the game: picture and sound move there, and the built-in screen shows the
score. When the cable goes, both come back. **Settings** can turn off either one, and shows the size, the
pictures per second and the way the picture takes:

- *desktop*: the Zero starts its desktop when a monitor is connected, and the game is a full-screen window there.
  *shared* means that the desktop uses the picture where the 3D chip left it, *copied* that the processor
  copies it.
- *direct*: no desktop holds the monitor, so the game drives it itself.

It draws at up to 1280x720. The window on the desktop takes a smaller size by itself when that is too slow.

## Two players, one Zero

**Two players** in the menu. Whoever presses a button on a controller takes the next free place: first player 1
(gold), then player 2 (blue). Left and right change places. Then each chooses a team on their own controller, and both play in
the same picture, best on a monitor.

- Two controllers: through a USB hub, by Bluetooth, or one of each. They may be of the same kind or of different ones;
  each uses the buttons chosen for its kind in the settings, and feels only its own rumble.
- Two controllers with rumble can need more power than the Zero gives a hub. If they hang or disconnect, use a hub with
  its own power supply, or turn off the rumble in the settings.
- One controller is enough when the other player takes the keyboard: press Enter there to join.
- When a controller is unplugged or its battery is empty, the match stops. A button on any free controller, or Enter on
  the keyboard, takes the place, and it goes on.

## Two Zeros over Wi-Fi

1. Both Zeros must be in the same network; the hotspot of a phone works too. Guest networks that keep their
   clients apart do not work. Both need the same version of ZeroKick.
2. On both, choose **Wi-Fi match**. One opens a match, the other joins it.
3. Both choose a team and press Enter. The host changes the stadium with L.

Both devices run the whole match and send each other only the pressed keys, 60 times per second over UDP port
41010. Keys that have not arrived yet are guessed; after a wrong guess the match goes back a few steps and
forward again (rollback). So one's own keys act at once, and a lost datagram does not matter because the next
one repeats what is missing. This needs the same result on both sides to the last bit: the rules use no maths
from the system besides `sqrt` (`src/angles.h`), and both sides compare a fingerprint twice per second.

## How it is built

| File | What it holds |
|---|---|
| `src/sim.*`, `src/ai.cpp` | Rules, ball and computer players in fixed steps of 1/60 s. The whole match is one plain struct, so replays just keep copies, and the same inputs always give the same match |
| `src/teams.*` | The 35 teams and their players |
| `src/gl.*`, `src/render.*` | OpenGL ES 2.0 on the render node without a window; draws at 640x340, averages down to 320x170 and copies to `/dev/fb_lcd`; on a monitor it draws in its size |
| `src/tv*.*` | The monitor: finding it, a full-screen Wayland window, or direct output through DRM |
| `src/pad.*`, `src/buttons.*`, `src/device.*` | Controllers, what their buttons do, keyboard and built-in screen |
| `src/net.*`, `src/link.*`, `src/rollback.*` | UDP, finding an opponent, and one match on two devices |
| `src/game.*` | Menus, camera, score display, replays |
| `src/body.*` | The players: one mesh around 13 bones, and how the bones stand in every action |
| `src/cup.*` | The cup: draw, tables, knockout rounds, saving |
| `src/audio.*` | Sounds and the crowd, mixed in a thread, through ALSA or, for the monitor, PulseAudio |
| `src/font_data.cpp`, `src/font_sharp.cpp` | Inter as a texture, for the built-in screen and for monitors, from `tools/make_fonts.py` |

Needs CMake, a C++20 compiler (`g++-aarch64-linux-gnu` for the package) and the headers from
`libegl-dev` and `libgles-dev`; the libraries themselves are loaded at run time.

```sh
cmake -S . -B build -G Ninja && cmake --build build && build/zerokick_tests && build/zerokick_net_tests
scripts/build-deb.sh                       # arm64 .deb into dist/
build/zerokick_pictures /tmp/pictures      # plays a match and saves pictures of every screen
build/zerokick_balance 100                 # how often each level wins
```

Environment for tests: `ZEROKICK_FB` (a file instead of the screen), `ZEROKICK_INPUT` (a FIFO with
`input_event`s), `ZEROKICK_SMOOTH=0|1` (edge smoothing; off by itself when the processor has to draw),
`ZEROKICK_FPS=1` (prints pictures per second), `ZEROKICK_ALSA` (sound device),
`ZEROKICK_CONNECTOR` (another monitor connector than `HDMI-`), `ZEROKICK_DRM_DIR` (instead of `/sys/class/drm`).
`vm-test.sh` tries direct output, a controller, and two of them in the test VM.

## Graphics test

[`gputest/`](gputest/) draws a match-like scene (pitch, stadium, 12 running players with shadows) on the
VideoCore IV through OpenGL ES 2.0, copies it to the built-in screen and prints the time of every step.
It takes about 30 seconds and puts the previous picture back at the end.

```sh
curl -fLo /tmp/soccer-gputest https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/67381070af057fa59791547c7affcafe6e2b24aa/dist/soccer-gputest && chmod +x /tmp/soccer-gputest && /tmp/soccer-gputest
```

`gputest/build.sh` cross-builds it into `dist/`. `--seconds N` changes the length of each step,
`--shot file.ppm` saves the last picture.
