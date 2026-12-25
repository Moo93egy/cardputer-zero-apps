#include "ui/equalizer.h"

#include <algorithm>

namespace zlc::ui {

const std::vector<Preset>& presets() {
  static const std::vector<Preset> all = {
      {"Off", {}},
      {"Custom", {}},
      {"Small speaker", {-12, -4, 3, 4, 3, 3, 4, 3, 2, 0}},  // the Zero's own cannot do bass: keep it from rattling
      {"Voices", {-6, -3, 0, 3, 5, 5, 3, 0, -2, -3}},
      {"Bass", {8, 7, 5, 2, 0, 0, 0, 0, 0, 0}},
      {"Treble", {0, 0, 0, 0, 0, 2, 5, 7, 8, 8}},
      {"Bass and treble", {6, 5, 2, -1, -2, 0, 3, 5, 6, 6}},
      {"Rock", {5, 4, -2, -4, -1, 2, 5, 6, 6, 6}},
      {"Pop", {-1, 3, 4, 5, 3, 0, -1, -1, -1, -1}},
      {"Dance", {7, 5, 1, 0, 0, -3, -4, -4, 0, 0}},
      {"Classical", {0, 0, 0, 0, 0, 0, -4, -4, -4, -6}},
      {"Live", {-3, 0, 2, 3, 3, 3, 2, 1, 1, 1}},
      {"Headphones", {3, 6, 3, -2, -1, 1, 3, 5, 7, 8}},
  };
  return all;
}

std::string audio_filters(const store::Config& c) {
  std::string f;
  if (c.night) f = "dynaudnorm=f=250:g=11:m=12";
  if (c.eq_preset > 0 && c.eq_preset < static_cast<int>(presets().size())) {
    const auto& db = c.eq_preset == 1 ? c.eq : presets()[static_cast<size_t>(c.eq_preset)].db;
    // Room for the raised bands, so loud passages do not distort; a limiter takes the rest.
    const int top = std::max(0, *std::max_element(db.begin(), db.end()));
    if (!f.empty()) f += ",";
    f += "aresample=48000,volume=-" + std::to_string(top / 2) + "dB";  // the highest band needs that rate
    for (size_t i = 0; i < db.size(); ++i) {
      if (db[i]) f += ",equalizer=f=" + std::to_string(kBands[i]) + ":t=o:w=1:g=" + std::to_string(db[i]);
    }
    f += ",alimiter=limit=0.95:level=0";
  }
  return f.empty() ? f : "lavfi=[" + f + "]";
}

}  // namespace zlc::ui
