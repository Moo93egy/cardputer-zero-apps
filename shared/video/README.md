# shared/video

Playback on the Cardputer Zero's screen and on an HDMI monitor, for the apps that play video. An app adds these files to
its build, defines `APP_NAMESPACE`, `APP_NAME`, `APP_ENV` and `APP_WITH_MPV`, brings `core/log.h`, and calls
`player_main()` first thing in `main()` for the arguments `--player <n> <n>` (see [zlc](../../zlc/CMakeLists.txt)).

| File | What it does |
|---|---|
| `player.h` | what the app uses: `make_player()` |
| `remote.cpp` | the app's side: starts a process for every video, ends it, by force if it hangs |
| `engine.cpp` | that process: libmpv, and the choice of how a video is decoded and shown |
| `curtain.cpp` | the black window that covers the desktop between videos |
| `wayland.cpp` | a window drawn by the processor |
| `player.cpp`, `alsa_monitor.cpp` | finding the monitor, its desktop and its sound card |
