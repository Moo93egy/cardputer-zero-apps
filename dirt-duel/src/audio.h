// Sound effects, made at the start and mixed on their own thread. Silent when there is no sound device.
#pragma once

#include "game.h"

namespace dirtduel::audio {

void start();
void stop();
void play(Sound sound);

}  // namespace dirtduel::audio
