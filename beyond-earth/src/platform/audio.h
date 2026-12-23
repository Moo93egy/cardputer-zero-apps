// Short tone sequences through ALSA, played on their own thread. Silent when there is no sound device.
#pragma once

namespace beyond::audio {

void start();
void stop();
void set_volume(int percent);  // 0..100
void play(int sfx);            // a bev_sfx_t

}  // namespace beyond::audio
