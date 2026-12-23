# ZeroKick

Six-a-side football in 3D for the M5Stack Cardputer Zero, drawn on its 3D chip at 60 frames per second.
Package `zerokick`, share code `KICK`.

![A match, a goal, its replay](screenshots/01-play.png) ![](screenshots/02-goal.png) ![](screenshots/03-replay.png)

- 30 countries, five from each continent, and 5 big clubs. All clubs and players are invented.
- Two halves of two minutes against the computer (easy, normal, hard), with throw-ins, corners, free kicks,
  penalties, extra time ("the next goal wins") and a penalty shootout.
- Zero against Zero over Wi-Fi, see below.
- A replay of every goal, day, night or rain, and sound that is computed, not recorded.
- Planned: a cup, HDMI, gamepads, two against two.

| Key | With the ball | Without |
|---|---|---|
| F Z X C or the arrows | run | run |
| J | pass | change player |
| K | shoot, hold for power | slide |
| L | sprint | sprint |
| Esc | pause | pause |

## Two players

1. Both Zeros must be in the same network; the hotspot of a phone works too. Guest networks that keep their
   clients apart do not work. Both need the same version of ZeroKick.
2. On both, choose **Wi-Fi match**. One opens a match, the other joins it.
3. Both choose a team and press Enter. The host changes the stadium with L.

Both devices run the whole match and send each other only the pressed keys, 60 times per second over UDP port
41010. Keys that have not arrived yet are guessed; after a wrong guess the match goes back a few steps and
forward again (rollback). So one's own keys act at once, and a lost datagram does not matter because the next
one repeats what is missing. This needs the same result on both sides to the last bit: the rules use no maths
from the system besides `sqrt` (`src/angles.h`), and both sides compare a fingerprint twice per second.

## Install

```sh
curl -fLo /tmp/zerokick.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/dist/zerokick_0.2.0_arm64.deb && sudo apt install -y /tmp/zerokick.deb
```

## How it is built

| File | What it holds |
|---|---|
| `src/sim.*`, `src/ai.cpp` | Rules, ball and computer players in fixed steps of 1/60 s. The whole match is one plain struct, so replays just keep copies, and the same inputs always give the same match |
| `src/teams.*` | The 35 teams and their players |
| `src/gl.*`, `src/render.*` | OpenGL ES 2.0 on the render node without a window; draws at 640x340, averages down to 320x170 and copies to `/dev/fb_lcd` |
| `src/net.*`, `src/link.*`, `src/rollback.*` | UDP, finding an opponent, and one match on two devices |
| `src/game.*` | Menus, camera, score display, replays |
| `src/audio.*` | Sounds and the crowd, mixed in a thread, through ALSA |
| `src/font_data.cpp` | Inter as a texture, from `tools/make_fonts.py` |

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
`ZEROKICK_FPS=1` (prints pictures per second), `ZEROKICK_ALSA` (sound device).

## Graphics test

[`gputest/`](gputest/) draws a match-like scene (pitch, stadium, 12 running players with shadows) on the
VideoCore IV through OpenGL ES 2.0, copies it to the built-in screen and prints the time of every step.
It takes about 30 seconds and puts the previous picture back at the end.

```sh
curl -fLo /tmp/soccer-gputest https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/main/dist/soccer-gputest && chmod +x /tmp/soccer-gputest && /tmp/soccer-gputest
```

`gputest/build.sh` cross-builds it into `dist/`. `--seconds N` changes the length of each step,
`--shot file.ppm` saves the last picture.
