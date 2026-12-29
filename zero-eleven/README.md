# Zero Eleven

**Version 0.5.4**, in the Cardputer Zero store. Package `zeroeleven`, share code `ELVN`. [Install](#install)

11-a-side football in 3D for the M5Stack Cardputer Zero, in the spirit of the football simulations of the late nineties:
players who need time to turn, patient build-up, through balls, formations, strategies on buttons and players who differ. The players' names
are real with Z- in front; no player, club or association has endorsed the game. The engine comes from ZeroKick; name, look, teams and rules are its own.

![A match](screenshots/01-play.png) ![A goal](screenshots/02-goal.png) ![The replay](screenshots/03-replay.png)
![Line-up](screenshots/04-lineup.png) ![The cup](screenshots/05-cup.png) ![Title](screenshots/06-title.png)

- 36 national teams of 18 players each, in two pages for Europe and one for every other continent. Every player has a
  position, a rating and maybe a gift (pace, shot, passing, tackling, dribbling), which change how he plays.
- A full team setup before the match and in the pause: line-up, 16 formations, moved positions, attacking and defending
  players, marking, strategies, kick takers. It is remembered for every team.
- Offside, yellow and red cards, throw-ins, corners, free kicks, penalties. A level match ends as a draw, with penalties,
  a golden goal or extra time.
- Against the computer on three levels, in a cup, in training, only penalties, two people with two controllers on one Zero, or Zero against Zero
  over Wi-Fi.
- Six cameras with zoom and height, five stadiums, day or night, dry or rain, a replay of every goal, and sound that is
  computed, not recorded.
- Controllers by USB or Bluetooth, and picture and sound on an HDMI monitor.

## Install

Search for **Zero Eleven** in the store app, or paste this into a terminal on the Cardputer Zero:

```sh
curl -fLo /tmp/zeroeleven.deb https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/38403b792927ab260181f47072145cca789ca059/dist/zeroeleven_0.5.4_arm64.deb && sudo apt install -y /tmp/zeroeleven.deb
```

The same command updates an older version.

## Keys

| Key | With the ball | Without |
|---|---|---|
| F Z X C or the arrows | run | run |
| J | pass: tap for the next team-mate, hold for one further away | tap: change player, hold: the closest one goes for the ball |
| K | shoot, hold for power | slide |
| I | long high ball, cross | call a team-mate to help |
| L | sprint: hold, or tap to keep running | the same |
| Q W E R, or 1 2 3 4 | strategies 1 to 4, on or off | the same |
| T Y, or 5 6 | the whole team further back, further forward | the same |
| Esc | pause | pause |

After a pass the receiver comes for the ball by himself, whatever direction is still held; that direction counts as soon
as he has it. To leave the ball to somebody else, change the player. A pass or shot asked for shortly before the ball
arrives is played first time. On Easy the computer reads passes late, tackles rarely and stays behind the receiver of a
high ball; Normal does some of that, Hard hardly any.

## Before the match

After the teams and the match settings comes the pre-match screen with both line-ups. The arrows show the form of the
day. **Team setup** (and **Rival's setup** for the computer's team) has:

| Page | What it does |
|---|---|
| Line-up | change two players, or bring one from the bench; left and right show a player's skills |
| Formation | 16 of them, with three, four or five at the back |
| Positions | move each player away from his place in the formation |
| Attack or defend | who joins every attack and who stays behind |
| Marking | zone, sweeper, or one opponent to follow everywhere |
| Strategies | what the four keys do, and the second formation |
| Team stands | five steps from all-out defence to all-out attack |
| Kick takers | captain, penalties, free kicks near and far, corners from the left and right |

The strategies are: centre attack, left or right side attack, switch the play, swap the wings, centre back joins in,
press the ball, counter attack, offside trap, second formation. The first key is always yours; the computer uses the other
three for you until you set *Numbers 2 to 4* to *By hand*. The numbers at the bottom left light up while a strategy is on.

**Match settings**: full match or only penalties, level, minutes, what happens when it is level, time, weather,
stadium, shirts, cards, offside, form of the day, substitutions. **Settings**, also in the pause: camera, zoom, height,
size of the players, map, names, score, strategies, game speed, changing the player by hand, sound, effects, goal cheers, HDMI.

**Training**: free play, free kicks, corners or penalties, against a goalkeeper alone or a whole team.

## The cup

**Cup** in the menu: choose a team and how good the computer plays. 16 teams play in four groups. Every team plays three group matches, which may end level. The first
two of each group go on to the quarter-finals, then come the semi-finals and the final. Level on points, the goal
difference counts, then the goals scored, then the draw. The other matches are drawn by lot, better teams win more often.

Two yellow cards in different matches, or a red one, cost the next match. The cup is saved after every match. Leaving a match does not count, it is played again from the start.

## Controllers

The keyboard stays simple; a controller can do more. The buttons are named as on the connected one, here Xbox:

| Button | With the ball | Without |
|---|---|---|
| Stick | run in every direction, slowly when pushed half | the same |
| A | pass | tap: change player, hold: the closest one goes for the ball |
| B | shoot, hold for power | slide |
| X | long high ball, cross | call a team-mate to help |
| Y | through ball into the space in front of a team-mate | |
| RB, RT | sprint | sprint |
| LB | | change player |
| LT | close control: slower, harder to rob | face the opponent, wins the ball more often |
| LB or LT, with B | chip over a goalkeeper who has come out | |
| Select (View, Minus), held | the four buttons are the strategies, LB and RB move the team back and forward | the same |
| Right stick | pass that way | change to the player that way |

**Settings > Controller buttons** has the presets *Standard*, *Shoot on the left* (X shoots, B crosses) and *Simple* (the four
moves of the keyboard, every shoulder button sprints). There every move can also get another button, and rumble can be
turned off. Xbox, PlayStation, Nintendo and NES/SNES style controllers each remember their own choice.

Plug a controller into the USB port, or pair it by Bluetooth once: put it into pairing mode and run

```sh
bluetoothctl --timeout 20 scan on           # shows its address
bluetoothctl pair AA:BB:CC:DD:EE:FF && bluetoothctl trust AA:BB:CC:DD:EE:FF && bluetoothctl connect AA:BB:CC:DD:EE:FF
```

A PlayStation 3 controller works by cable; press its PS button. By Bluetooth it depends on the system.
On USB copies of the NES and SNES controllers, Select plays the high ball (strategies stay on the keyboard) and a direction tapped twice sprints,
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

The window on the desktop is drawn at 960x540 and made larger by the desktop, *direct* at up to 1280x720. The 3D chip has
only 64 MB for the monitor, the desktop and the game together; when that is too little, the window gets smaller by itself,
and if nothing fits, the game stays on the built-in screen and says so in the settings.

## Two players on one Zero

Choose **Two players**. Whoever presses a button first is player 1, the next one player 2; two controllers of the same type
are fine. Connect them through a USB hub or by Bluetooth. One controller and the keyboard work too (the keyboard joins with Enter).
Each player chooses a team with his own controller; both setups are open before the kick-off and in the pause. Player 1 has
the green-yellow arrow, player 2 the light blue one. If a controller drops out, the match
pauses. Back on the same port it keeps its player and the match goes on after a second; another one takes the place with a button.

Two controllers that charge and shake need a lot of power. If one drops out while it shakes, the game stops the rumble until
it is started again; a hub with its own power supply helps. The game writes to standard error which controllers come and go.

## Two players over Wi-Fi

1. Both Zeros must be in the same network; the hotspot of a phone works too. Guest networks that keep their
   clients apart do not work. Both need the same version of Zero Eleven.
2. On both, choose **Wi-Fi match**. One opens a match, the other joins it.
3. Both choose a team and press Enter. The host changes the weather with L. Each side
   plays with the setup it has saved for its team; strategies work during the match.

Both devices run the whole match and send each other only the pressed keys, 60 times per second over UDP port
41011. Keys that have not arrived yet are guessed; after a wrong guess the match goes back a few steps and
forward again (rollback). So one's own keys act at once, and a lost datagram does not matter because the next
one repeats what is missing. This needs the same result on both sides to the last bit: the rules use no maths
from the system besides `sqrt` (`src/angles.h`), and both sides compare a fingerprint twice per second.

## Changing the squads

`data/squads.txt` has one line per player: number, position, rating with an optional letter for the gift, name with `Z-` in front. Run
`python3 tools/make_squads.py` afterwards and build. Both Zeros of a Wi-Fi match need the same squads.

## How it is built

| File | What it holds |
|---|---|
| `src/sim.*`, `src/ai.cpp` | Rules, ball and computer players in fixed steps of 1/60 s. The whole match is one plain struct, so replays just keep copies, and the same inputs always give the same match |
| `src/teams.*`, `src/squads.cpp` | Ratings, line-ups, kits; the squads are written by `tools/make_squads.py` from `data/squads.txt` |
| `src/gl.*`, `src/render.*` | OpenGL ES 2.0 on the render node without a window; draws at 640x340, averages down to 320x170 and copies to `/dev/fb_lcd`; on a monitor it draws in its size |
| `src/tv*.*` | The monitor: finding it, a full-screen Wayland window, or direct output through DRM |
| `src/pad.*`, `src/buttons.*`, `src/device.*` | Controllers, what their buttons do, keyboard and built-in screen |
| `src/net.*`, `src/link.*`, `src/rollback.*` | UDP, finding an opponent, and one match on two devices |
| `src/smooth.h` | Pictures between two steps of the match, so that movement is even at any number of pictures per second |
| `src/game.*`, `src/setup.cpp` | Menus, camera, score display, replays; the team setup |
| `src/settings.*` | Every setting: its words, its limits, saving |
| `src/body.*` | The players: one mesh around 13 bones, and how the bones stand in every action |
| `src/cup.*` | The cup: draw, tables, knockout rounds, saving |
| `src/audio.*` | Sounds and the crowd, mixed in a thread, through ALSA or, for the monitor, PulseAudio |
| `src/font_data.cpp`, `src/font_sharp.cpp` | Inter as a texture, for the built-in screen and for monitors, from `tools/make_fonts.py` |

Needs CMake, a C++20 compiler (`g++-aarch64-linux-gnu` for the package) and the headers from
`libegl-dev` and `libgles-dev`; the libraries themselves are loaded at run time.

```sh
cmake -S . -B build -G Ninja && cmake --build build && build/zeroeleven_tests && build/zeroeleven_net_tests
scripts/build-deb.sh                       # arm64 .deb into dist/
build/zeroeleven_pictures /tmp/pictures      # plays a match and saves pictures of every screen
build/zeroeleven_balance 100                 # how often each level wins
```

`sudo python3 tools/measure.py` on the Zero measures a running Zero Eleven or ZeroKick from another terminal: pictures
per second, how busy the graphics chip is, graphics memory and processor.

Environment for tests: `ZEROELEVEN_FB` (a file instead of the screen), `ZEROELEVEN_INPUT` (FIFOs with
`input_event`s, separated by commas; `pad:` before the path makes one a controller), `ZEROELEVEN_SMOOTH=0|1` (edge smoothing; off by itself when the processor has to draw),
`ZEROELEVEN_FPS=1` (prints pictures per second), `ZEROELEVEN_ALSA` (sound device),
`ZEROELEVEN_CONNECTOR` (another monitor connector than `HDMI-`), `ZEROELEVEN_DRM_DIR` (instead of `/sys/class/drm`).
`vm-test.sh` tries direct output and a controller in the test VM.
