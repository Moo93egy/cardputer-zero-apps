#include "platform/audio.h"

#include <dlfcn.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdint>
#include <cstdlib>
#include <deque>
#include <iterator>
#include <mutex>
#include <thread>
#include <vector>

#include "core/log.h"
#include "game/be_view.h"

namespace beyond::audio {
namespace {

constexpr int kRate = 48000;
constexpr double kPi = 3.14159265358979323846;

struct Tone {
  int hz, ms;
};
// The Passport game's sounds, note for note, in bev_sfx_t order.
const std::vector<Tone> kSounds[] = {
    {},
    {{880, 18}},                                                                                       // move
    {{660, 30}, {990, 40}},                                                                            // ok
    {{520, 30}},                                                                                       // back
    {{220, 90}},                                                                                       // deny
    {{523, 70}, {659, 70}, {784, 110}},                                                                // event
    {{392, 80}, {523, 80}, {784, 80}, {1047, 160}},                                                    // space
    {{196, 120}, {147, 180}},                                                                          // war
    {{523, 90}, {523, 60}, {659, 90}, {784, 120}, {0, 40}, {659, 80}, {1047, 220}},                    // fanfare
    {{110, 90}, {131, 90}, {165, 90}, {220, 90}, {330, 90}, {494, 90}, {740, 90}, {1109, 160}},        // launch
    {{1319, 50}, {1568, 70}},                                                                          // new year
};
static_assert(std::size(kSounds) == BEV_SFX_NEWYEAR + 1, "one entry per sound");

// libasound is loaded at run time, so the game also starts where it is missing.
struct Alsa {
  void* lib = nullptr;
  int (*open)(void**, const char*, int, int) = nullptr;
  int (*set_params)(void*, int, int, unsigned, unsigned, int, unsigned) = nullptr;
  long (*writei)(void*, const void*, unsigned long) = nullptr;
  int (*recover)(void*, int, int) = nullptr;
  int (*prepare)(void*) = nullptr;
  int (*drain)(void*) = nullptr;
  int (*close)(void*) = nullptr;
  int (*set_error_handler)(void (*)(const char*, int, const char*, int, const char*, ...)) = nullptr;

  template <typename F>
  bool sym(F& f, const char* name) {
    f = reinterpret_cast<F>(dlsym(lib, name));
    return f != nullptr;
  }
  bool load() {
    lib = dlopen("libasound.so.2", RTLD_NOW);
    return lib && sym(open, "snd_pcm_open") && sym(set_params, "snd_pcm_set_params") && sym(writei, "snd_pcm_writei") &&
           sym(recover, "snd_pcm_recover") && sym(prepare, "snd_pcm_prepare") && sym(drain, "snd_pcm_drain") &&
           sym(close, "snd_pcm_close") && sym(set_error_handler, "snd_lib_error_set_handler");
  }
};

void quiet(const char*, int, const char*, int, const char*, ...) {}

std::mutex g_mutex;
std::condition_variable g_cv;
std::deque<int> g_queue;
bool g_stop = false;
std::atomic<int> g_volume{50};
std::thread g_thread;

void* open_pcm(Alsa& a) {
  constexpr int kPlayback = 0, kS16LE = 2, kInterleaved = 3;
  const char* env = std::getenv("BEYOND_ALSA");
  for (const char* name : {env && *env ? env : "default", "pipewire", "pulse", "plughw:0,0"}) {
    void* pcm = nullptr;
    if (a.open(&pcm, name, kPlayback, 0) < 0) continue;
    if (a.set_params(pcm, kS16LE, kInterleaved, 1, kRate, 1, 80000) == 0) {
      static bool logged = false;
      if (!logged) log::info("sound: ALSA device %s", name);
      logged = true;
      return pcm;
    }
    a.close(pcm);
  }
  return nullptr;
}

std::vector<int16_t> render(const std::vector<Tone>& tones, double gain) {
  std::vector<int16_t> out;
  double ph = 0;
  for (const Tone& t : tones) {
    const int total = kRate * t.ms / 1000, in = kRate / 200, fall = kRate / 80;
    for (int k = 0; k < total; ++k) {
      const double env = k < in ? double(k) / in : total - k < fall ? double(total - k) / fall : 1.0;
      out.push_back(static_cast<int16_t>(t.hz ? std::sin(ph) * gain * env : 0));
      ph = std::fmod(ph + 2 * kPi * t.hz / kRate, 2 * kPi);
    }
  }
  return out;
}

void run() {
  Alsa a;
  if (!a.load()) {
    log::warn("sound: libasound.so.2 not found, playing without sound");
    return;
  }
  a.set_error_handler(quiet);
  void* pcm = nullptr;
  auto retry_at = std::chrono::steady_clock::now();
  for (;;) {
    int id = 0;
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      const auto ready = [] { return g_stop || !g_queue.empty(); };
      if (!pcm) g_cv.wait(lock, ready);
      else if (!g_cv.wait_for(lock, std::chrono::seconds(3), ready)) {
        a.close(pcm);  // quiet for a while: let other programs have the device
        pcm = nullptr;
        continue;
      }
      if (g_stop) break;
      id = g_queue.front();
      g_queue.pop_front();
    }
    if (!pcm) {
      if (std::chrono::steady_clock::now() < retry_at) continue;
      pcm = open_pcm(a);
      if (!pcm) {
        log::warn("sound: no playback device");
        retry_at = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        continue;
      }
    }
    const auto pcm_data = render(kSounds[id], 14000.0 * g_volume / 100);
    size_t done = 0;
    while (done < pcm_data.size()) {
      long n = a.writei(pcm, pcm_data.data() + done, pcm_data.size() - done);
      if (n < 0) n = a.recover(pcm, static_cast<int>(n), 1);
      if (n < 0) break;
      done += static_cast<size_t>(n);
    }
    a.drain(pcm);
    if (a.prepare(pcm) < 0) {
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
  g_cv.notify_all();
  if (g_thread.joinable()) g_thread.join();
}

void set_volume(int percent) { g_volume = percent; }

void play(int sfx) {
  if (sfx <= BEV_SFX_NONE || sfx > BEV_SFX_NEWYEAR || g_volume <= 0) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_queue.size() >= (sfx == BEV_SFX_MOVE ? 1u : 4u)) return;
  g_queue.push_back(sfx);
  g_cv.notify_all();
}

}  // namespace beyond::audio
