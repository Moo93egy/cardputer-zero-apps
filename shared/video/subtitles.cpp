#include "video/subtitles.h"

#include <dlfcn.h>
#include <fcntl.h>
#include <linux/dma-buf.h>
#include <linux/videodev2.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cerrno>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstring>
#include <type_traits>
#include <utility>

namespace APP_NAMESPACE::player {
namespace {

std::shared_ptr<const Overlay> g_overlay;  // through std::atomic_load and _store: the decoder's thread reads it

// The part of libass that is used. mpv brings the library along; loading it here needs no build dependency.
struct Image {
  int w, h, stride;
  unsigned char* bitmap;
  uint32_t color;  // red, green, blue, transparency
  int x, y;
  Image* next;
};
struct Ass {
  void* (*library_init)();
  void (*set_message_cb)(void*, void (*)(int, const char*, va_list, void*), void*);
  void (*set_fonts_dir)(void*, const char*);
  void* (*renderer_init)(void*);
  void (*set_frame_size)(void*, int, int);
  void (*set_pixel_aspect)(void*, double);
  void (*set_fonts)(void*, const char*, const char*, int, const char*, int);
  void* (*read_memory)(void*, char*, size_t, const char*);
  void (*free_track)(void*);
  Image* (*render_frame)(void*, void*, long long, int*);
  bool ok = false;

  Ass() {
    void* lib = dlopen("libass.so.9", RTLD_NOW);
    if (!lib) return;
    ok = true;
    const auto get = [&](auto& f, const char* name) {
      f = reinterpret_cast<std::decay_t<decltype(f)>>(dlsym(lib, name));
      ok = ok && f;
    };
    get(library_init, "ass_library_init");
    get(set_message_cb, "ass_set_message_cb");
    get(set_fonts_dir, "ass_set_fonts_dir");
    get(renderer_init, "ass_renderer_init");
    get(set_frame_size, "ass_set_frame_size");
    get(set_pixel_aspect, "ass_set_pixel_aspect");
    get(set_fonts, "ass_set_fonts");
    get(read_memory, "ass_read_memory");
    get(free_track, "ass_free_track");
    get(render_frame, "ass_render_frame");
  }
};

std::string escaped(const std::string& text) {
  std::string out;
  for (char c : text) {
    if (c == '\n') out += "\\N";
    else if (c == '{') out += "\\{";
    else if (c == '\\') out += "\\\xE2\x81\xA0";  // an invisible character after it: no command
    else if (c != '\r') out += c;
  }
  return out;
}

}  // namespace

void draw(const Overlay& o, uint8_t* to, size_t stride) {
  for (int y = 0; y < o.h; ++y, to += stride) {
    const uint8_t* from = o.pixels.data() + static_cast<size_t>(y) * static_cast<size_t>(o.w) * 4;
    for (int x = 0; x < o.w; ++x) {
      uint32_t p;
      std::memcpy(&p, from + x * 4, 4);
      const uint32_t rest = 255 - from[x * 4 + 3];
      if (rest == 255) continue;
      if (rest) {
        uint32_t under;
        std::memcpy(&under, to + x * 4, 4);
        uint8_t mix[4];
        for (int c = 0; c < 3; ++c) mix[c] = static_cast<uint8_t>(std::min<uint32_t>(255, from[x * 4 + c] + ((under >> (8 * c)) & 255) * rest / 255));
        mix[3] = 255;
        std::memcpy(&p, mix, 4);
      }
      std::memcpy(to + x * 4, &p, 4);
    }
  }
}

std::shared_ptr<const Overlay> render(const Subtitles::Look& look) {
  static const Ass ass;
  static void* library = nullptr;
  static void* renderer = nullptr;
  const int w = look.w - 2 * look.left, h = look.h - 2 * look.top;
  if (look.text.empty() || w <= 0 || h <= 0) return nullptr;
  if (!ass.ok) {
    static bool said = false;
    if (!std::exchange(said, true)) log::warn("player: no libass, no subtitles");
    return nullptr;
  }
  if (!renderer) {
    library = ass.library_init();
    if (!library) return nullptr;
    ass.set_message_cb(library, [](int, const char*, va_list, void*) {}, nullptr);
    if (!look.fonts_dir.empty()) ass.set_fonts_dir(library, look.fonts_dir.c_str());
    renderer = ass.renderer_init(library);
    if (!renderer) return nullptr;
    ass.set_fonts(renderer, nullptr, look.font.c_str(), 1 /* find others with fontconfig */, nullptr, 1);
  }
  ass.set_frame_size(renderer, w, h);
  ass.set_pixel_aspect(renderer, look.pixel_aspect > 0 ? look.pixel_aspect : 1);
  char head[512];
  // As mpv writes plain text: white with a black edge, a little bigger.
  std::snprintf(head, sizeof head,
                "[Script Info]\nScriptType: v4.00+\nPlayResY: 720\nPlayResX: 1280\nWrapStyle: 0\nScaledBorderAndShadow: yes\n[V4+ Styles]\n"
                "Format: Name, Fontname, Fontsize, PrimaryColour, OutlineColour, BackColour, BorderStyle, Outline, Shadow, Alignment, MarginL, MarginR, MarginV\n"
                "Style: Default,%s,%d,&H00FFFFFF,&H00000000,&H00000000,1,2.5,0,2,40,40,34\n[Events]\nFormat: Layer, Start, End, Style, Text\n",
                look.font.c_str(), std::clamp(static_cast<int>(std::lround(46 * look.scale)), 10, 200));
  std::string script = head + std::string("Dialogue: 0,0:00:00.00,9:00:00.00,Default,") + escaped(look.text) + "\n";
  void* track = ass.read_memory(library, script.data(), script.size(), nullptr);
  if (!track) return nullptr;
  Image* const images = ass.render_frame(renderer, track, 1000, nullptr);
  int x0 = w, y0 = h, x1 = 0, y1 = 0;
  for (const Image* i = images; i; i = i->next) {
    if (i->w <= 0 || i->h <= 0) continue;
    x0 = std::min(x0, i->x), y0 = std::min(y0, i->y), x1 = std::max(x1, i->x + i->w), y1 = std::max(y1, i->y + i->h);
  }
  x0 = std::max(x0, 0), y0 = std::max(y0, 0), x1 = std::min(x1, w), y1 = std::min(y1, h);
  std::shared_ptr<Overlay> o;
  if (x1 > x0 && y1 > y0) {
    o = std::make_shared<Overlay>();
    o->x = x0 + look.left, o->y = y0 + look.top, o->w = x1 - x0, o->h = y1 - y0;
    o->pixels.assign(static_cast<size_t>(o->w) * static_cast<size_t>(o->h) * 4, 0);
    for (const Image* i = images; i; i = i->next) {
      const uint32_t opaque = 255 - (i->color & 255), bgr[] = {(i->color >> 8) & 255, (i->color >> 16) & 255, i->color >> 24};
      for (int y = std::max(i->y, y0); y < std::min(i->y + i->h, y1); ++y) {
        for (int x = std::max(i->x, x0); x < std::min(i->x + i->w, x1); ++x) {
          const uint32_t a = i->bitmap[(y - i->y) * i->stride + x - i->x] * opaque / 255;
          if (!a) continue;
          uint8_t* p = &o->pixels[(static_cast<size_t>(y - y0) * static_cast<size_t>(o->w) + static_cast<size_t>(x - x0)) * 4];
          for (int c = 0; c < 3; ++c) p[c] = static_cast<uint8_t>((bgr[c] * a + p[c] * (255 - a)) / 255);
          p[3] = static_cast<uint8_t>(a + p[3] * (255 - a) / 255);
        }
      }
    }
  }
  ass.free_track(track);
  return o;
}

Subtitles::Subtitles() : thread_([this] { run(); }) {}

Subtitles::~Subtitles() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    quit_ = true;
  }
  changed_.notify_all();
  thread_.join();
  std::atomic_store(&g_overlay, std::shared_ptr<const Overlay>());
}

void Subtitles::show(const Look& look) {
  std::lock_guard<std::mutex> lock(mutex_);
  if (wanted_ == look) return;
  wanted_ = look;
  changed_.notify_all();
}

void Subtitles::run() {
  for (;;) {
    Look look;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      changed_.wait(lock, [this] { return quit_ || !(wanted_ == shown_); });
      if (quit_) return;
      look = shown_ = wanted_;
    }
    std::atomic_store(&g_overlay, render(look));
  }
}

namespace {

// The start of FFmpeg's AVFrame and its description of a picture in graphics memory (libavutil/hwcontext_drm.h). Both have
// been the same in all versions since 2017.
struct Frame {
  uint8_t* data[8];
  int linesize[8];
  uint8_t** extended_data;
  int width, height, nb_samples, format;
};
struct Description {
  int objects;
  struct {
    int fd;
    size_t size;
    uint64_t modifier;
  } object[4];
  int layers;
  struct {
    uint32_t format;
    int planes;
    struct {
      int object;
      ptrdiff_t offset, pitch;
    } plane[4];
  } layer[4];
};

}  // namespace

void write_into(const void* frame, const Overlay& o) {
  const Frame& f = *static_cast<const Frame*>(frame);
  const auto* d = reinterpret_cast<const Description*>(f.data[0]);
  if (!d || d->objects < 1 || d->layers < 1 || d->object[0].modifier != 0) return;
  constexpr uint32_t kXr24 = 'X' | 'R' << 8 | '2' << 16 | '4' << 24, kAr24 = 'A' | 'R' << 8 | '2' << 16 | '4' << 24;
  if (d->layer[0].format != kXr24 && d->layer[0].format != kAr24) return;
  const size_t pitch = static_cast<size_t>(d->layer[0].plane[0].pitch);
  if (o.x < 0 || o.y < 0 || o.y + o.h > f.height || o.x + o.w > f.width || pitch < static_cast<size_t>(f.width) * 4) return;
  const size_t page = static_cast<size_t>(sysconf(_SC_PAGESIZE));
  const size_t first = static_cast<size_t>(d->layer[0].plane[0].offset) + pitch * static_cast<size_t>(o.y);
  const size_t from = first / page * page, size = first + pitch * static_cast<size_t>(o.h) - from;
  const int fd = d->object[0].fd;
  void* at = mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, static_cast<off_t>(from));
  if (at == MAP_FAILED) {
    static bool said = false;
    if (!std::exchange(said, true)) log::warn("player: cannot write subtitles into the picture: %s", std::strerror(errno));
    return;
  }
  dma_buf_sync sync{DMA_BUF_SYNC_START | DMA_BUF_SYNC_RW};
  ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
  draw(o, static_cast<uint8_t*>(at) + (first - from) + static_cast<size_t>(o.x) * 4, pitch);
  sync.flags = DMA_BUF_SYNC_END | DMA_BUF_SYNC_RW;
  ioctl(fd, DMA_BUF_IOCTL_SYNC, &sync);
  munmap(at, size);
  static bool told = false;
  if (!std::exchange(told, true)) log::info("player: subtitles are written into the pictures");
}

// FFmpeg asks the decoder's driver for read-only access to the pictures. Ours is to write, too.
extern "C" __attribute__((visibility("default"))) int ioctl(int fd, unsigned long request, ...) noexcept {
  va_list list;
  va_start(list, request);
  void* arg = va_arg(list, void*);
  va_end(list);
  if (request == VIDIOC_EXPBUF) static_cast<v4l2_exportbuffer*>(arg)->flags |= O_RDWR;
  return static_cast<int>(syscall(SYS_ioctl, fd, request, arg));
}

// libmpv takes every decoded picture from FFmpeg through this function. This program's comes first in the search order of
// the dynamic linker, so the subtitles get in between.
extern "C" __attribute__((visibility("default"))) int avcodec_receive_frame(void* codec, void* frame) {
  static const auto real = reinterpret_cast<int (*)(void*, void*)>(dlsym(RTLD_NEXT, "avcodec_receive_frame"));
  static const int drm = [] {
    const auto named = reinterpret_cast<int (*)(const char*)>(dlsym(RTLD_DEFAULT, "av_get_pix_fmt"));
    return named ? named("drm_prime") : -1;
  }();
  if (!real) return -ENOSYS;
  const int rc = real(codec, frame);
  if (rc < 0) return rc;
  const auto& f = *static_cast<const Frame*>(frame);
  if (drm >= 0 && f.format == drm && f.width > 0) {
    if (const auto o = std::atomic_load(&g_overlay)) write_into(frame, *o);
  }
  return rc;
}

}  // namespace APP_NAMESPACE::player
