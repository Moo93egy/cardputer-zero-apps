// Sound: everything is computed, there are no sound files. A thread mixes the crowd and the effects.
#pragma once

#include <cstdint>
#include <vector>

namespace zk {

enum class Sfx : uint8_t { Move, Ok, Kick, Shot, Bounce, Post, Net, Tackle, Save, Whistle, LongWhistle, FinalWhistle, Goal, Ooh, kCount };

namespace audio {

constexpr int kRate = 32000;

void start();
void stop();
void enable(bool on);
void monitor(bool on);  // on the speakers of the HDMI monitor, if it has any
void play(Sfx sfx, float gain = 1);
void crowd(float level);  // 0 silent, .3 a quiet match, 1 a goal

// For the tests: the plain samples of one sound, and the crowd's loop.
std::vector<float> make(Sfx sfx);
std::vector<float> make_crowd();

}  // namespace audio
}  // namespace zk
