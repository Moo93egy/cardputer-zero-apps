#include "audio.h"

#include <dlfcn.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <mutex>
#include <thread>

namespace zk::audio {
namespace {

constexpr float kPi = 3.14159265f;
constexpr int kBlock = 512;  // 16 ms

struct Noise {
  uint32_t s;
  float next() {
    s ^= s << 13, s ^= s >> 17, s ^= s << 5;
    return static_cast<float>(s) / 2147483648.f - 1;
  }
};

// A resonator: lets a band around `hz` through.
struct Band {
  float low = 0, band = 0, f, q;
  Band(float hz, float width) : f(2 * std::sin(kPi * hz / kRate)), q(width) {}
  float next(float in) {
    low += f * band;
    band += f * (in - low - q * band);
    return band;
  }
};

int samples(float seconds) { return static_cast<int>(seconds * kRate); }
float at(int i) { return static_cast<float>(i) / kRate; }

template <typename F>
std::vector<float> render(float seconds, F f) {
  std::vector<float> out(static_cast<size_t>(samples(seconds)));
  const int fade = kRate / 200;
  for (int i = 0, n = static_cast<int>(out.size()); i < n; ++i)
    out[static_cast<size_t>(i)] = f(at(i)) * std::min(1.f, static_cast<float>(n - i) / static_cast<float>(fade));
  return out;
}

// A thump whose pitch falls, with a short click on top.
std::vector<float> thump(float from, float to, float seconds, float click, uint32_t seed) {
  Noise noise{seed};
  float phase = 0;
  return render(seconds, [=](float t) mutable {
    phase += 2 * kPi * (to + (from - to) * std::exp(-t * 40)) / kRate;
    return .9f * std::sin(phase) * std::exp(-t * 6 / seconds) + click * noise.next() * std::exp(-t * 260);
  });
}

// A referee's whistle: two close tones and the rattle of the ball inside.
std::vector<float> whistle(std::initializer_list<std::pair<float, float>> blows) {  // sound, pause
  std::vector<float> out;
  Noise noise{77};
  for (const auto& [on, off] : blows) {
    float a = 0, b = 0;
    const std::vector<float> one = render(on, [&, seconds = on](float t) {
      const float rattle = std::sin(2 * kPi * 38 * t), hz = 2350 + 55 * rattle;
      a += 2 * kPi * hz / kRate, b += 2 * kPi * hz * 1.13f / kRate;
      const float env = std::min(1.f, t * 90) * std::min(1.f, (seconds - t) * 40);
      return env * (.75f + .25f * rattle) * (.34f * std::sin(a) + .24f * std::sin(b) + .05f * noise.next());
    });
    out.insert(out.end(), one.begin(), one.end());
    out.resize(out.size() + static_cast<size_t>(samples(off)));
  }
  return out;
}

// Many voices on one vowel: noise through the resonances of a throat.
std::vector<float> voices(float seconds, float rise, float fall, float bend, uint32_t seed) {
  Noise noise{seed};
  std::array<Band, 4> bands{Band(430, .35f), Band(700, .3f), Band(1080, .35f), Band(2300, .6f)};
  constexpr float kMix[4] = {.5f, .6f, .42f, .12f};
  return render(seconds, [=](float t) mutable {
    const float env = std::min(1.f, t / rise) * std::min(1.f, (seconds - t) / fall), pitch = 1 + bend * t / seconds;
    float s = 0;
    const float in = noise.next();
    for (size_t k = 0; k < 4; ++k) {
      Band& b = bands[k];
      const float f = b.f;
      b.f = f * pitch;
      s += b.next(in) * kMix[k];
      b.f = f;
    }
    return env * s * (.85f + .15f * std::sin(2 * kPi * 5.3f * t));
  });
}

struct Voice {
  int sound = -1;
  size_t pos = 0;
  float gain = 1;
};

// libasound is loaded at run time, so the game also starts where it is missing.
struct Alsa {
  void* lib = nullptr;
  int (*open)(void**, const char*, int, int) = nullptr;
  int (*set_params)(void*, int, int, unsigned, unsigned, int, unsigned) = nullptr;
  long (*writei)(void*, const void*, unsigned long) = nullptr;
  int (*recover)(void*, int, int) = nullptr;
  int (*drop)(void*) = nullptr;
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
           sym(recover, "snd_pcm_recover") && sym(drop, "snd_pcm_drop") && sym(close, "snd_pcm_close") &&
           sym(set_error_handler, "snd_lib_error_set_handler");
  }
};

void quiet(const char*, int, const char*, int, const char*, ...) {}

std::mutex g_mutex;
std::condition_variable g_wake;
std::vector<Voice> g_new;
std::atomic<bool> g_stop{false}, g_on{true};
std::atomic<float> g_crowd{0};
std::thread g_thread;

void* open_pcm(const Alsa& a) {
  constexpr int kPlayback = 0, kS16LE = 2, kInterleaved = 3;
  const char* env = std::getenv("ZEROKICK_ALSA");
  for (const char* name : {env && *env ? env : "default", "pipewire", "pulse", "plughw:0,0"}) {
    void* pcm = nullptr;
    if (a.open(&pcm, name, kPlayback, 0) < 0) continue;
    if (a.set_params(pcm, kS16LE, kInterleaved, 1, kRate, 1, 60000) == 0) return pcm;
    a.close(pcm);
  }
  return nullptr;
}

void run() {
  Alsa a;
  if (!a.load()) {
    std::fprintf(stderr, "zerokick: libasound.so.2 not found, playing without sound\n");
    return;
  }
  a.set_error_handler(quiet);
  std::array<std::vector<float>, static_cast<size_t>(Sfx::kCount)> sounds;
  for (size_t i = 0; i < sounds.size(); ++i) sounds[i] = make(static_cast<Sfx>(i));
  const std::vector<float> loop = make_crowd();

  void* pcm = nullptr;
  std::array<Voice, 10> voices{};
  size_t loop_pos = 0;
  float level = 0;
  while (!g_stop) {
    if (!pcm || !g_on) {
      if (pcm) a.drop(pcm), a.close(pcm), pcm = nullptr;
      std::unique_lock<std::mutex> lock(g_mutex);
      if (g_on) {
        lock.unlock();
        pcm = open_pcm(a);
        if (pcm) continue;
        lock.lock();
        g_wake.wait_for(lock, std::chrono::seconds(10), [] { return g_stop.load(); });
      } else {
        g_wake.wait(lock, [] { return g_stop || g_on; });
      }
      g_new.clear();
      continue;
    }
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      for (const Voice& v : g_new) {
        Voice* slot = &voices[0];
        for (Voice& old : voices) {
          if (old.sound < 0) {
            slot = &old;
            break;
          }
          if (old.pos > slot->pos) slot = &old;
        }
        *slot = v;
      }
      g_new.clear();
    }
    std::array<int16_t, kBlock> block;
    const float target = g_crowd;
    for (int16_t& out : block) {
      level += (target - level) * (target > level ? .00012f : .00003f);
      float s = loop[loop_pos] * level;
      if (++loop_pos == loop.size()) loop_pos = 0;
      for (Voice& v : voices) {
        if (v.sound < 0) continue;
        const std::vector<float>& from = sounds[static_cast<size_t>(v.sound)];
        s += from[v.pos] * v.gain;
        if (++v.pos >= from.size()) v.sound = -1;
      }
      out = static_cast<int16_t>(std::tanh(s) * 30000);
    }
    for (size_t done = 0; done < block.size();) {
      long n = a.writei(pcm, block.data() + done, block.size() - done);
      if (n < 0) n = a.recover(pcm, static_cast<int>(n), 1);
      if (n < 0) {
        a.close(pcm), pcm = nullptr;
        break;
      }
      done += static_cast<size_t>(n);
    }
  }
  if (pcm) a.drop(pcm), a.close(pcm);
}

}  // namespace

std::vector<float> make(Sfx sfx) {
  switch (sfx) {
    case Sfx::Move: return render(.03f, [](float t) { return .22f * std::sin(2 * kPi * 880 * t); });
    case Sfx::Ok: return render(.09f, [](float t) { return .25f * std::sin(2 * kPi * (t < .035f ? 660 : 990) * t); });
    case Sfx::Kick: return thump(210, 85, .09f, .3f, 3);
    case Sfx::Shot: return thump(260, 62, .17f, .55f, 5);
    case Sfx::Bounce: return thump(150, 90, .06f, .05f, 9);
    case Sfx::Post:
      return render(.6f, [](float t) {
        return std::exp(-t * 9) * (.4f * std::sin(2 * kPi * 412 * t) + .3f * std::sin(2 * kPi * 1130 * t) + .2f * std::sin(2 * kPi * 2216 * t));
      });
    case Sfx::Net: {
      Noise noise{21};
      Band band(3200, 1.1f);
      return render(.35f, [=](float t) mutable { return .5f * band.next(noise.next()) * std::min(1.f, t * 60) * std::exp(-t * 11); });
    }
    case Sfx::Tackle: {
      Noise noise{33};
      Band band(520, .9f);
      return render(.16f, [=](float t) mutable { return .9f * band.next(noise.next()) * std::exp(-t * 26); });
    }
    case Sfx::Save: return thump(170, 110, .12f, .4f, 13);
    case Sfx::Whistle: return whistle({{.28f, 0}});
    case Sfx::LongWhistle: return whistle({{.18f, .08f}, {.6f, 0}});
    case Sfx::FinalWhistle: return whistle({{.3f, .12f}, {.3f, .12f}, {.95f, 0}});
    case Sfx::Goal: return voices(3.6f, .12f, 2.6f, .1f, 41);
    case Sfx::Ooh: return voices(1.1f, .12f, .8f, -.3f, 43);
    case Sfx::kCount: break;
  }
  return {0};
}

std::vector<float> make_crowd() {
  // The end is blended into the start, so the loop has no seam.
  constexpr float kSeconds = 6, kBlend = 1;
  Noise noise{99};
  Band a(480, .8f), b(900, .7f), c(1700, .9f);
  const int n = samples(kSeconds), blend = samples(kBlend);
  std::vector<float> raw(static_cast<size_t>(n + blend));
  for (int i = 0; i < n + blend; ++i) {
    const float t = at(i), in = noise.next();
    const float swell = .8f + .12f * std::sin(2 * kPi * t / 2.9f) + .08f * std::sin(2 * kPi * t / 1.3f + 1);
    raw[static_cast<size_t>(i)] = swell * (.3f * a.next(in) + .22f * b.next(in) + .08f * c.next(in));
  }
  for (int i = 0; i < blend; ++i) {
    const float k = static_cast<float>(i) / static_cast<float>(blend);
    raw[static_cast<size_t>(i)] = raw[static_cast<size_t>(i)] * std::sqrt(k) + raw[static_cast<size_t>(n + i)] * std::sqrt(1 - k);
  }
  raw.resize(static_cast<size_t>(n));
  return raw;
}

void start() { g_thread = std::thread(run); }

void stop() {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_stop = true;
  }
  g_wake.notify_all();
  if (g_thread.joinable()) g_thread.join();
}

void enable(bool on) {
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_on = on;
  }
  g_wake.notify_all();
}

void play(Sfx sfx, float gain) {
  if (!g_on) return;
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_new.size() < 8) g_new.push_back({static_cast<int>(sfx), 0, gain});
}

void crowd(float level) { g_crowd = level; }

}  // namespace zk::audio
