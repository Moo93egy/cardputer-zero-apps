# shared/video

Playback on the Cardputer Zero's screen and on an HDMI monitor, for the apps that play video. An app adds these files to
its build (`engine.cpp`, `subtitles.cpp`, `decoder_memory.cpp` and `alsa_monitor.cpp` with libmpv go into a second program, `<app>-player`, with CMake's `ENABLE_EXPORTS`), defines `APP_NAMESPACE`, `APP_NAME`, `APP_ENV` and `APP_WITH_MPV`, brings `core/log.h` and `net/http.h`, and calls
`player_main()` in that program for the arguments `--player <n> <n>` (see [zlc](../../zlc/CMakeLists.txt)).

| File | What it does |
|---|---|
| `player.h` | what the app uses: `make_player()` |
| `remote.cpp` | the app's side: keeps the player process, ends it by force if it hangs |
| `engine.cpp` | that process: libmpv, and the choice of how a video is decoded and shown |
| `subtitles.cpp` | writes subtitles into the pictures of the hardware decoder: anything in front of the video would make the desktop draw it all itself, which is too slow |
| `decoder_memory.cpp` | keeps graphics memory for the decoder's next video, and asks again when it is busy |
| `hls.cpp` | leaves one variant in a channel's playlist, because FFmpeg opens them all |
| `curtain.cpp` | the black window that covers the desktop between videos |
| `wayland.cpp` | a window drawn by the processor |
| `player.cpp`, `alsa_monitor.cpp` | finding the monitor, its desktop and its sound card |
