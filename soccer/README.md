# Soccer (working title ZeroKick)

A 3D arcade soccer game for the M5Stack Cardputer Zero: 5 against 5 plus goalkeepers, against the
computer or over Wi-Fi. In design; nothing here is a game yet.

## Graphics test

[`gputest/`](gputest/) draws a match-like scene (pitch, stadium, 12 running players with shadows) on the
VideoCore IV through OpenGL ES 2.0, copies it to the built-in screen and prints the time of every step.
It takes about 30 seconds and puts the previous picture back at the end.

```sh
curl -fLo /tmp/soccer-gputest https://raw.githubusercontent.com/Moo93egy/cardputer-zero-apps/claude/project-thread-5g88uj/dist/soccer-gputest && chmod +x /tmp/soccer-gputest && /tmp/soccer-gputest
```

`gputest/build.sh` cross-builds it into `dist/`. `--seconds N` changes the length of each step,
`--shot file.ppm` saves the last picture.
