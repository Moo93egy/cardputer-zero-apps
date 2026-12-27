// A small libretro core for the tests, so that no game is needed: a border one pixel wide, colour bars, a square that
// the first player moves (the second player's is blue), and a tone while A is held. Files ending in .rot give an upright
// screen, as many arcade games have.
#include <cmath>
#include <cstdint>
#include <cstring>

#include "libretro.h"

namespace {

constexpr int kW = 256, kH = 224;
constexpr double kFps = 60.0988, kRate = 32040;

retro_environment_t environment;
retro_video_refresh_t video;
retro_audio_sample_batch_t audio;
retro_input_poll_t poll_input;
retro_input_state_t input;

uint16_t picture[kH][kW];
int x[2], y[2];
unsigned frame;
double phase;

constexpr uint16_t rgb(int r, int g, int b) { return static_cast<uint16_t>(r >> 3 << 11 | g >> 2 << 5 | b >> 3); }

}  // namespace

extern "C" {

RETRO_API unsigned retro_api_version() { return RETRO_API_VERSION; }
RETRO_API void retro_set_environment(retro_environment_t f) { environment = f; }
RETRO_API void retro_set_video_refresh(retro_video_refresh_t f) { video = f; }
RETRO_API void retro_set_audio_sample(retro_audio_sample_t) {}
RETRO_API void retro_set_audio_sample_batch(retro_audio_sample_batch_t f) { audio = f; }
RETRO_API void retro_set_input_poll(retro_input_poll_t f) { poll_input = f; }
RETRO_API void retro_set_input_state(retro_input_state_t f) { input = f; }
RETRO_API void retro_set_controller_port_device(unsigned, unsigned) {}
RETRO_API void retro_init() {}
RETRO_API void retro_deinit() {}
RETRO_API void retro_reset() { frame = 0; }

RETRO_API void retro_get_system_info(retro_system_info* info) {
  *info = {};
  info->library_name = "Retro-Zero TV test";
  info->library_version = "1";
  info->valid_extensions = "nes|rot";
}

RETRO_API void retro_get_system_av_info(retro_system_av_info* info) {
  info->geometry = {kW, kH, kW, kH, 4.0f / 3.0f};
  info->timing = {kFps, kRate};
}

RETRO_API bool retro_load_game(const retro_game_info* game) {
  retro_pixel_format format = RETRO_PIXEL_FORMAT_RGB565;
  if (!environment(RETRO_ENVIRONMENT_SET_PIXEL_FORMAT, &format)) return false;
  const size_t n = game && game->path ? std::strlen(game->path) : 0;
  if (n > 8 && !std::strcmp(game->path + n - 8, ".rot.nes")) {
    unsigned quarter_turns = 1;
    environment(RETRO_ENVIRONMENT_SET_ROTATION, &quarter_turns);
  }
  x[0] = 60, x[1] = 180, y[0] = y[1] = 150;
  return true;
}

RETRO_API void retro_run() {
  poll_input();
  for (unsigned p = 0; p < 2; ++p) {
    auto down = [p](unsigned id) { return input(p, RETRO_DEVICE_JOYPAD, 0, id) != 0; };
    x[p] += 2 * (down(RETRO_DEVICE_ID_JOYPAD_RIGHT) - down(RETRO_DEVICE_ID_JOYPAD_LEFT));
    y[p] += 2 * (down(RETRO_DEVICE_ID_JOYPAD_DOWN) - down(RETRO_DEVICE_ID_JOYPAD_UP));
    x[p] = x[p] < 2 ? 2 : x[p] > kW - 18 ? kW - 18 : x[p];
    y[p] = y[p] < 2 ? 2 : y[p] > kH - 18 ? kH - 18 : y[p];
  }
  static const uint16_t bars[] = {rgb(255, 255, 255), rgb(255, 255, 0), rgb(0, 255, 255), rgb(0, 255, 0),
                                  rgb(255, 0, 255),   rgb(255, 0, 0),   rgb(0, 0, 255),   rgb(40, 40, 40)};
  for (int j = 0; j < kH; ++j)
    for (int i = 0; i < kW; ++i) {
      uint16_t c = j < 80 ? bars[i / 32] : (i / 8 + j / 8) % 2 ? rgb(60, 60, 70) : rgb(30, 30, 40);
      if (j >= 90 && j < 98 && i / 2 == static_cast<int>(frame % (kW / 2))) c = rgb(255, 255, 255);
      if (!i || !j || i == kW - 1 || j == kH - 1) c = rgb(255, 160, 0);
      for (int p = 0; p < 2; ++p)
        if (i >= x[p] && i < x[p] + 16 && j >= y[p] && j < y[p] + 16) c = p ? rgb(80, 120, 255) : rgb(255, 80, 80);
      picture[j][i] = c;
    }
  ++frame;
  video(picture, kW, kH, sizeof picture[0]);

  const bool tone = input(0, RETRO_DEVICE_JOYPAD, 0, RETRO_DEVICE_ID_JOYPAD_A) != 0;
  int16_t samples[2 * 534];
  const int n = 533 + (frame % 8 == 0);
  for (int i = 0; i < n; ++i) {
    phase += 2 * 3.14159265358979 * 440 / kRate;
    samples[2 * i] = samples[2 * i + 1] = tone ? static_cast<int16_t>(9000 * std::sin(phase)) : 0;
  }
  audio(samples, static_cast<size_t>(n));
}

RETRO_API size_t retro_serialize_size() { return sizeof x + sizeof y; }
RETRO_API bool retro_serialize(void* data, size_t size) {
  if (size < retro_serialize_size()) return false;
  std::memcpy(data, x, sizeof x);
  std::memcpy(static_cast<char*>(data) + sizeof x, y, sizeof y);
  return true;
}
RETRO_API bool retro_unserialize(const void* data, size_t size) {
  if (size < retro_serialize_size()) return false;
  std::memcpy(x, data, sizeof x);
  std::memcpy(y, static_cast<const char*>(data) + sizeof x, sizeof y);
  return true;
}
RETRO_API void retro_cheat_reset() {}
RETRO_API void retro_cheat_set(unsigned, bool, const char*) {}
RETRO_API bool retro_load_game_special(unsigned, const retro_game_info*, size_t) { return false; }
RETRO_API void retro_unload_game() {}
RETRO_API unsigned retro_get_region() { return RETRO_REGION_NTSC; }
RETRO_API void* retro_get_memory_data(unsigned) { return nullptr; }
RETRO_API size_t retro_get_memory_size(unsigned) { return 0; }

}  // extern "C"
