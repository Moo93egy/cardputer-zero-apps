#pragma once

#include <array>
#include <string>
#include <vector>

#include "store/config.h"

namespace zlc::ui {

struct Preset {
  const char* name;
  std::array<int, 10> db;
};
// 0 is "Off", 1 is "Custom" (the bands in the settings), then ours.
const std::vector<Preset>& presets();
constexpr int kBands[10] = {60, 170, 310, 600, 1000, 3000, 6000, 12000, 14000, 16000};
// mpv's filter chain for the settings; empty when nothing is on.
std::string audio_filters(const store::Config& c);

}  // namespace zlc::ui
