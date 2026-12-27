// Where a picture goes on the monitor. No graphics here, so the tests can use it.
#pragma once

#include <algorithm>
#include <cmath>

namespace tv {

enum class Mode { Off, Original, Fill };

struct Place {
  int x = 0, y = 0, w = 0, h = 0;
};

// `aspect`: width by height as the core reports it, 0 if it does not say. `turns`: quarter turns against the clock.
// Upright arcade games report either the shape of the turned picture or that of the tube before turning it.
inline float shape(float aspect, int w, int h, unsigned turns) {
  if (!(aspect > .1f && aspect < 10)) {
    aspect = static_cast<float>(w) / static_cast<float>(std::max(h, 1));
    return turns & 1 ? 1 / aspect : aspect;
  }
  return turns & 1 && aspect > 1 ? 1 / aspect : aspect;
}

inline Place place(int screen_w, int screen_h, float shape, Mode mode) {
  if (mode == Mode::Fill) return {0, 0, screen_w, screen_h};
  int w = screen_w, h = screen_h;
  if (shape * static_cast<float>(screen_h) < static_cast<float>(screen_w)) w = std::max(1, static_cast<int>(std::lround(shape * static_cast<float>(screen_h))));
  else h = std::max(1, static_cast<int>(std::lround(static_cast<float>(screen_w) / shape)));
  return {(screen_w - w) / 2, (screen_h - h) / 2, w, h};
}

}  // namespace tv
