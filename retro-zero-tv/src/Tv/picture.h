// The HDMI monitor for the menus and the games. Everything about it happens on a thread of its own with its own OpenGL
// context: the emulator only hands over finished pictures and never waits for the monitor.
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>

#include "place.h"

namespace tv {

enum class Pixels { Rgb565, Rgb555, Xrgb8888, Rgba8888 };

struct Source {
  const void* data = nullptr;
  int w = 0, h = 0;
  size_t stride = 0;  // bytes
  Pixels pixels = Pixels::Rgb565;
  bool bottom_up = false;
  float aspect = 0;    // 0: square pixels
  unsigned turns = 0;  // quarter turns against the clock
};

void start();
void stop();  // gives the screen back; also to be called before leaving with _exit
void set_mode(Mode mode);
void set_sound(bool on_monitor);

bool on();  // a monitor shows our pictures now
void offer(const Source& source);
// The core draws with the 3D chip, which shares the little graphics memory there is: use less of it.
void save_memory();

// Where the sound belongs now: "" is the default output, "alsa:<device>", or else the name of a sound server's output.
std::string sound_output();
std::string status();  // for the settings, e.g. "1280x720, desktop, 60 of 60 pictures/s"

}  // namespace tv
