#include "audio.h"

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <mutex>
#include <thread>
#include <vector>

namespace dirtduel::audio {
namespace {

constexpr int kRate = 48000;
constexpr int kBlock = 480;  // 10 ms
constexpr float kTau = 6.2831853f;
constexpr size_t kSounds = static_cast<size_t>(Sound::Lose) + 1;

using Wave = std::vector<float>;

// A tone that slides from one pitch to another and fades out.
Wave tone(float from, float to, float seconds, float level, float square = 0) {
  Wave w(static_cast<size_t>(seconds * kRate));
  float phase = 0;
  for (size_t i = 0; i < w.size(); ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(w.size());
    phase += (from + (to - from) * t) / kRate;
    const float s = std::sin(kTau * phase);
    const float attack = std::min(static_cast<float>(i) / 120.0f, 1.0f);
    w[i] = (s * (1 - square) + (s > 0 ? square : -square)) * (1 - t) * (1 - t) * attack * level;
  }
  return w;
}

// Filtered noise: the filter closes while the sound fades.
Wave noise(float seconds, float open, float closed, float level, float curve = 2) {
  Wave w(static_cast<size_t>(seconds * kRate));
  uint32_t r = 2463534242u;
  float low = 0, low2 = 0;
  for (size_t i = 0; i < w.size(); ++i) {
    const float t = static_cast<float>(i) / static_cast<float>(w.size());
    r ^= r << 13, r ^= r >> 17, r ^= r << 5;
    const float n = static_cast<float>(r >> 16) / 32768.0f - 1.0f, k = open + (closed - open) * std::sqrt(t);
    low += (n - low) * k;
    low2 += (low - low2) * k;
    w[i] = low2 * std::pow(1 - t, curve) * std::min(static_cast<float>(i) / 60.0f, 1.0f) * level;
  }
  return w;
}

void add(Wave& to, const Wave& from, float at = 0) {
  const size_t start = static_cast<size_t>(at * kRate);
  to.resize(std::max(to.size(), start + from.size()));
  for (size_t i = 0; i < from.size(); ++i) to[start + i] += from[i];
}

Wave melody(std::initializer_list<float> notes, float step, float level) {
  Wave w;
  float at = 0;
  for (float hz : notes) add(w, tone(hz, hz, step * 2.2f, level, 0.15f), at), at += step;
  return w;
}

std::array<Wave, kSounds> make_sounds() {
  std::array<Wave, kSounds> all;
  const auto put = [&all](Sound s, Wave w) { all[static_cast<size_t>(s)] = std::move(w); };
  put(Sound::Move, tone(660, 700, 0.035f, 0.25f, 0.2f));
  put(Sound::Ok, melody({660, 990}, 0.05f, 0.3f));
  put(Sound::Back, tone(520, 390, 0.07f, 0.3f));
  put(Sound::Deny, tone(190, 150, 0.14f, 0.35f, 0.4f));
  put(Sound::Tick, tone(1200, 1100, 0.012f, 0.16f));
  Wave fire = noise(0.22f, 0.5f, 0.05f, 1.5f);
  add(fire, tone(260, 60, 0.2f, 0.6f));
  put(Sound::Fire, fire);
  Wave boom = noise(0.55f, 0.32f, 0.02f, 3.0f);
  add(boom, tone(120, 38, 0.4f, 0.75f));
  put(Sound::Boom, boom);
  Wave big = noise(1.1f, 0.26f, 0.012f, 4.2f);
  add(big, tone(90, 28, 0.8f, 0.9f));
  put(Sound::BigBoom, big);
  put(Sound::Bounce, tone(300, 520, 0.09f, 0.45f));
  put(Sound::Dirt, noise(0.5f, 0.08f, 0.02f, 3.5f, 1.4f));
  Wave beam = tone(1900, 300, 0.32f, 0.35f, 0.3f);
  add(beam, tone(1430, 240, 0.32f, 0.25f, 0.3f));
  put(Sound::Beam, beam);
  put(Sound::Split, melody({1320, 1760, 2200}, 0.03f, 0.22f));
  put(Sound::Burn, noise(0.16f, 0.7f, 0.3f, 0.35f));
  put(Sound::Swap, melody({440, 880, 440, 880}, 0.05f, 0.3f));
  Wave drive;
  for (int i = 0; i < 6; ++i) add(drive, tone(80, 70, 0.07f, 0.4f, 0.5f), static_cast<float>(i) * 0.06f);
  put(Sound::Drive, drive);
  put(Sound::Points, tone(990, 1320, 0.09f, 0.25f));
  put(Sound::Win, melody({523, 659, 784, 1047, 784, 1047}, 0.11f, 0.32f));
  put(Sound::Lose, melody({440, 392, 349, 294}, 0.16f, 0.3f));
  return all;
}

// libasound is loaded at run time, so the game also starts where it is missing.
struct Alsa {
  int (*open)(void**, const char*, int, int) = nullptr;
  int (*set_params)(void*, int, int, unsigned, unsigned, int, unsigned) = nullptr;
  long (*writei)(void*, const void*, unsigned long) = nullptr;
  int (*recover)(void*, int, int) = nullptr;
  int (*close)(void*) = nullptr;
  int (*set_error_handler)(void (*)(const char*, int, const char*, int, const char*, ...)) = nullptr;

  bool load() {
    void* lib = dlopen("libasound.so.2", RTLD_NOW);
    const auto sym = [lib](auto& f, const char* name) {
      f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(dlsym(lib, name));
      return f != nullptr;
    };
    return lib && sym(open, "snd_pcm_open") && sym(set_params, "snd_pcm_set_params") && sym(writei, "snd_pcm_writei") &&
           sym(recover, "snd_pcm_recover") && sym(close, "snd_pcm_close") &&
           sym(set_error_handler, "snd_lib_error_set_handler");
  }
};

void quiet(const char*, int, const char*, int, const char*, ...) {}

struct Voice {
  size_t sound = 0, at = 0;
};

std::mutex g_mutex;
std::condition_variable g_wake;
std::vector<Voice> g_voices;
bool g_stop = false;
std::thread g_thread;

void* open_pcm(Alsa& a) {
  constexpr int kPlayback = 0, kS16LE = 2, kInterleaved = 3;
  for (const char* name : {"default", "pipewire", "pulse", "plughw:0,0"}) {
    void* pcm = nullptr;
    if (a.open(&pcm, name, kPlayback, 0) < 0) continue;
    if (a.set_params(pcm, kS16LE, kInterleaved, 1, kRate, 1, 60000) == 0) return pcm;
    a.close(pcm);
  }
  return nullptr;
}

void run() {
  Alsa a;
  if (!a.load()) return;
  a.set_error_handler(quiet);
  const std::array<Wave, kSounds> sounds = make_sounds();
  void* pcm = nullptr;
  int idle = 0;
  for (;;) {
    float mix[kBlock] = {};
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      if (!pcm) g_wake.wait(lock, [] { return g_stop || !g_voices.empty(); });
      if (g_stop) break;
      idle = g_voices.empty() ? idle + 1 : 0;
      for (Voice& v : g_voices) {
        const Wave& w = sounds[v.sound];
        const size_t n = std::min(w.size() - v.at, static_cast<size_t>(kBlock));
        for (size_t i = 0; i < n; ++i) mix[i] += w[v.at + i];
        v.at += n;
      }
      g_voices.erase(std::remove_if(g_voices.begin(), g_voices.end(),
                                    [&](const Voice& v) { return v.at >= sounds[v.sound].size(); }),
                     g_voices.end());
    }
    if (idle > 300) {  // quiet for 3 seconds: let other programs have the device
      if (pcm) a.close(pcm);
      pcm = nullptr;
      idle = 0;
      continue;
    }
    if (!pcm && !(pcm = open_pcm(a))) {
      std::unique_lock<std::mutex> lock(g_mutex);  // no device: try again later
      g_wake.wait_for(lock, std::chrono::seconds(20), [] { return g_stop; });
      g_voices.clear();
      continue;
    }
    int16_t out[kBlock];
    for (int i = 0; i < kBlock; ++i) out[i] = static_cast<int16_t>(std::tanh(mix[i] * 0.8f) * 24000.0f);
    long n = a.writei(pcm, out, kBlock);
    if (n < 0) n = a.recover(pcm, static_cast<int>(n), 1);
    if (n < 0) {
      a.close(pcm);
      pcm = nullptr;
    }
  }
  if (pcm) a.close(pcm);
}

}  // namespace

void start() { g_thread = std::thread(run); }

void stop() {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_stop = true;
  }
  g_wake.notify_all();
  if (g_thread.joinable()) g_thread.join();
}

void play(Sound sound) {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_voices.size() >= 12) g_voices.erase(g_voices.begin());
  g_voices.push_back({static_cast<size_t>(sound), 0});
  g_wake.notify_all();
}

}  // namespace dirtduel::audio
