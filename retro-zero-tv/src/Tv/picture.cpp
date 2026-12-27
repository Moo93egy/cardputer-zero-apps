#include "picture.h"

#include <time.h>

#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstring>
#include <mutex>
#include <thread>
#include <vector>

#include "sound.h"
#include "tv.h"

namespace tv {
namespace {

struct Picture {
  std::vector<uint8_t> data;  // rows without gaps
  int w = 0, h = 0;
  Pixels pixels = Pixels::Rgb565;
  bool bottom_up = false;
  float aspect = 0;
  unsigned turns = 0;
};

std::thread g_thread;
std::atomic<bool> g_stop{false}, g_on{false}, g_want_sound{true}, g_save{false};
std::atomic<Mode> g_mode{Mode::Original};
std::mutex g_mutex;  // for all below
std::condition_variable g_news;
Picture g_ready;
int g_count = 0;  // pictures offered and not shown yet
std::string g_sound, g_status;

double seconds() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) * 1e-9;
}

// Draws one picture into a frame of the monitor. Enlarged pixels keep sharp edges, but are blended where one ends between
// two of the screen's, so that all of them look the same size.
class Painter {
 public:
  void draw(const Frames::Frame& f, int w, int h) {
    if (!program_) start();
    glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    glDisable(GL_SCISSOR_TEST);
    glViewport(0, 0, w, h);
    glClearColor(0, 0, 0, 1);
    glClear(GL_COLOR_BUFFER_BIT);
    if (!w_) return;
    const Mode mode = g_mode;
    const Place p = place(w, h, shape(aspect_, w_, h_, turns_), mode == Mode::Fill ? Mode::Fill : Mode::Original);
    // The frames' first row is the top one.
    glViewport(p.x, p.y, p.w, p.h);
    glUseProgram(program_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    const bool lying = turns_ & 1;
    glUniform2f(size_, static_cast<float>(w_), static_cast<float>(h_));
    glUniform2f(scale_, std::max(1.f, static_cast<float>(lying ? p.h : p.w) / static_cast<float>(w_)),
                std::max(1.f, static_cast<float>(lying ? p.w : p.h) / static_cast<float>(h_)));
    glUniform1f(swap_, pixels_ == Pixels::Xrgb8888 ? 1.f : 0.f);
    // The corner of the picture at each corner of the screen: top left, top right, bottom left, bottom right.
    static const float kCorners[4][2] = {{0, 0}, {1, 0}, {0, 1}, {1, 1}};
    float v[4][4];
    for (int i = 0; i < 4; ++i) {
      float x = kCorners[i][0], y = kCorners[i][1];
      v[i][0] = 2 * x - 1, v[i][1] = 2 * y - 1;
      for (unsigned t = 0; t < turns_; ++t) {
        const float old = x;
        x = 1 - y, y = old;
      }
      v[i][2] = x, v[i][3] = bottom_up_ ? 1 - y : y;
    }
    glBindBuffer(GL_ARRAY_BUFFER, buffer_);
    glBufferData(GL_ARRAY_BUFFER, sizeof v, v, GL_DYNAMIC_DRAW);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 0, nullptr);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
  }

  void load(const Picture& p) {
    if (!program_) start();
    const bool wide = p.pixels == Pixels::Xrgb8888 || p.pixels == Pixels::Rgba8888;
    const GLenum format = wide ? GL_RGBA : GL_RGB, type = wide ? GL_UNSIGNED_BYTE : GL_UNSIGNED_SHORT_5_6_5;
    glBindTexture(GL_TEXTURE_2D, texture_);
    glPixelStorei(GL_UNPACK_ALIGNMENT, wide ? 4 : 2);
    if (p.w != w_ || p.h != h_ || wide != wide_)
      glTexImage2D(GL_TEXTURE_2D, 0, static_cast<GLint>(format), p.w, p.h, 0, format, type, p.data.data());
    else
      glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, p.w, p.h, format, type, p.data.data());
    w_ = p.w, h_ = p.h, wide_ = wide, pixels_ = p.pixels, bottom_up_ = p.bottom_up, aspect_ = p.aspect, turns_ = p.turns;
  }

 private:
  void start() {
    program_ = make_program(
        "attribute vec4 a; varying vec2 at; void main() { gl_Position = vec4(a.xy, 0., 1.); at = a.zw; }",
        "#ifdef GL_FRAGMENT_PRECISION_HIGH\nprecision highp float;\n#else\nprecision mediump float;\n#endif\n"
        "varying vec2 at; uniform sampler2D picture; uniform vec2 size, scale; uniform float swap;\n"
        "void main() {\n"
        "  vec2 p = at * size, cell = floor(p), c = p - cell - .5, flat_part = .5 - .5 / scale;\n"
        "  vec2 f = (c - clamp(c, -flat_part, flat_part)) * scale + .5;\n"
        "  vec3 color = texture2D(picture, (cell + f) / size).rgb;\n"
        "  gl_FragColor = vec4(swap > .5 ? color.bgr : color, 1.);\n"
        "}");
    size_ = glGetUniformLocation(program_, "size");
    scale_ = glGetUniformLocation(program_, "scale");
    swap_ = glGetUniformLocation(program_, "swap");
    glGenBuffers(1, &buffer_);
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    for (const GLenum side : {GL_TEXTURE_WRAP_S, GL_TEXTURE_WRAP_T}) glTexParameteri(GL_TEXTURE_2D, side, GL_CLAMP_TO_EDGE);
    for (const GLenum way : {GL_TEXTURE_MIN_FILTER, GL_TEXTURE_MAG_FILTER}) glTexParameteri(GL_TEXTURE_2D, way, GL_LINEAR);
  }

  GLuint program_ = 0, buffer_ = 0, texture_ = 0;
  GLint size_ = -1, scale_ = -1, swap_ = -1;
  int w_ = 0, h_ = 0;
  bool wide_ = false, bottom_up_ = false;
  Pixels pixels_ = Pixels::Rgb565;
  float aspect_ = 0;
  unsigned turns_ = 0;
};

void run() {
  Tv screen;
  Painter painter;
  Picture mine;
  std::string gl_error;
  bool gl = false, had = false;
  double drawn = 0, sound_at = 0;
  int sound_tries = 0;
  while (!g_stop) {
    const double t = seconds();
    // No OpenGL, and no memory for it, until there is a monitor.
    if (!gl && gl_error.empty() && g_mode != Mode::Off && Tv::plugged()) {
      gl = start_gl(gl_error);
      if (!gl) std::fprintf(stderr, "tv: no OpenGL for the monitor: %s\n", gl_error.c_str());
    }
    if (gl) screen.poll(t, g_mode != Mode::Off);
    g_on = screen.on();
    {
      std::lock_guard<std::mutex> lock(g_mutex);
      g_status = gl ? screen.status() : gl_error;
      if (!screen.on() || !g_want_sound) g_sound.clear();
    }
    if (!screen.on()) {
      had = false, sound_tries = 0, sound_at = t + 1;
      std::unique_lock<std::mutex> lock(g_mutex);
      g_news.wait_for(lock, std::chrono::milliseconds(gl ? 200 : 1500), [] { return g_stop.load(); });
      continue;
    }
    if (g_save.exchange(false) && screen.height() > 540) screen.smaller();
    // The monitor's sound output can appear some seconds after its picture.
    if (g_want_sound && t > sound_at && sound_tries < 8) {
      ++sound_tries, sound_at = t + 4;
      const std::string found = find_sound();
      if (!found.empty()) sound_tries = 8;
      std::lock_guard<std::mutex> lock(g_mutex);
      g_sound = found;
    } else if (!g_want_sound) {
      sound_tries = 0;
    }
    bool fresh = false;
    {
      std::unique_lock<std::mutex> lock(g_mutex);
      g_news.wait_for(lock, std::chrono::milliseconds(100), [] { return g_count || g_stop; });
      if (g_count) {
        screen.offered(g_count);
        g_count = 0;
        std::swap(mine, g_ready);
        fresh = true;
      }
    }
    if (fresh) painter.load(mine), had = false;
    if (had && seconds() - drawn < .5) continue;  // standing still: only answer the desktop now and then
    if (!screen.next()) continue;
    painter.draw(screen.frame(), screen.width(), screen.height());
    screen.show();
    had = true, drawn = seconds();
  }
  g_on = false;
  screen.close();
  if (gl) stop_gl();
}

}  // namespace

void start() {
  if (g_thread.joinable()) return;
  g_stop = false;
  g_thread = std::thread(run);
}

void stop() {
  if (!g_thread.joinable()) return;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    g_stop = true;
  }
  g_news.notify_all();
  g_thread.join();
}

void set_mode(Mode mode) { g_mode = mode; }
void set_sound(bool on_monitor) { g_want_sound = on_monitor; }
bool on() { return g_on; }
void save_memory() { g_save = true; }

std::string sound_output() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_sound;
}

std::string status() {
  std::lock_guard<std::mutex> lock(g_mutex);
  return g_status;
}

void offer(const Source& s) {
  if (!s.data || s.w <= 0 || s.h <= 0 || g_mode == Mode::Off) return;
  static Picture next;  // only the emulator's thread comes here
  const size_t row = static_cast<size_t>(s.w) * (s.pixels == Pixels::Xrgb8888 || s.pixels == Pixels::Rgba8888 ? 4 : 2);
  next.w = s.w, next.h = s.h, next.bottom_up = s.bottom_up, next.aspect = s.aspect, next.turns = s.turns & 3;
  next.pixels = s.pixels;
  next.data.resize(row * static_cast<size_t>(s.h));
  for (int y = 0; y < s.h; ++y) {
    const uint8_t* from = static_cast<const uint8_t*>(s.data) + static_cast<size_t>(y) * s.stride;
    uint8_t* to = &next.data[static_cast<size_t>(y) * row];
    std::memcpy(to, from, row);
    if (s.pixels != Pixels::Rgb555) continue;
    auto* p = reinterpret_cast<uint16_t*>(to);
    for (int x = 0; x < s.w; ++x) p[x] = static_cast<uint16_t>((p[x] & 0x7fe0) << 1 | (p[x] & 0x0200) >> 4 | (p[x] & 0x1f));
  }
  if (s.pixels == Pixels::Rgb555) next.pixels = Pixels::Rgb565;
  {
    std::lock_guard<std::mutex> lock(g_mutex);
    std::swap(next, g_ready);
    ++g_count;
  }
  g_news.notify_all();
}

}  // namespace tv
