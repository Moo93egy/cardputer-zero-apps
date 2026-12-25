// The picture as a full-screen window on the Zero's desktop. The few Wayland messages the player needs are written to the
// desktop's socket directly, so there is nothing to link and nothing to install. Every message is: object, size << 16 |
// number of the request, arguments; all in 32-bit words. File descriptors travel beside the words.
#include <fcntl.h>
#include <poll.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <map>

#include "tv/window.h"

namespace zerostream::tv {
namespace {

constexpr uint32_t kXrgb = 0x34325258, kShmXrgb = 1;

constexpr int kHeights[] = {720, 540, 360};

double now() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<double>(t.tv_sec) + static_cast<double>(t.tv_nsec) * 1e-9;
}

enum class Kind : uint8_t { None, Display, Registry, Callback, Buffer, Seat, Pointer, Screen, Shell, ShellSurface, Window, DmaBuf, Other };

class Message {
 public:
  Message(uint32_t object, uint32_t request) : words_{object, request} {}
  Message& u(uint32_t v) {
    words_.push_back(v);
    return *this;
  }
  Message& i(int v) { return u(static_cast<uint32_t>(v)); }
  Message& s(const std::string& text) {
    u(static_cast<uint32_t>(text.size() + 1));
    const size_t at = words_.size();
    words_.resize(at + text.size() / 4 + 1);
    std::memcpy(&words_[at], text.data(), text.size());
    return *this;
  }
  bool send(int socket, int fd = -1) {
    words_[1] |= static_cast<uint32_t>(words_.size() * 4) << 16;
    iovec part{words_.data(), words_.size() * 4};
    msghdr m{};
    m.msg_iov = &part, m.msg_iovlen = 1;
    alignas(cmsghdr) char control[CMSG_SPACE(sizeof(int))] = {};
    if (fd >= 0) {
      m.msg_control = control, m.msg_controllen = sizeof control;
      cmsghdr* c = CMSG_FIRSTHDR(&m);
      c->cmsg_level = SOL_SOCKET, c->cmsg_type = SCM_RIGHTS, c->cmsg_len = CMSG_LEN(sizeof(int));
      std::memcpy(CMSG_DATA(c), &fd, sizeof fd);
    }
    ssize_t n;
    while ((n = sendmsg(socket, &m, MSG_NOSIGNAL)) < 0 && errno == EINTR) {}
    return n == static_cast<ssize_t>(part.iov_len);  // a blocking socket takes all of it
  }

 private:
  std::vector<uint32_t> words_;
};

class Wayland : public Output {
 public:
  ~Wayland() override {
    drop_buffers();
    if (socket_ >= 0) close(socket_);  // the desktop removes the window
  }

  bool open(const std::string& path, bool plain, std::string& error) {
    plain_ = plain;
    sockaddr_un to{};
    to.sun_family = AF_UNIX;
    if (path.size() >= sizeof to.sun_path) return false;
    std::memcpy(to.sun_path, path.c_str(), path.size());
    socket_ = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (socket_ < 0 || connect(socket_, reinterpret_cast<sockaddr*>(&to), sizeof to) != 0) {
      error = "the desktop does not answer";
      return false;
    }
    kinds_[1] = Kind::Display;
    const uint32_t registry = make(Kind::Registry);
    ask(Message(1, 1).u(registry));
    if (!round_trip() || !round_trip()) {
      error = problem_.empty() ? "the desktop does not answer" : problem_;
      return false;
    }
    if (!compositor_ || !shell_ || (!shm_ && !dmabuf_)) {
      error = "the desktop cannot show the video";
      return false;
    }
    surface_ = make(Kind::Other);
    ask(Message(compositor_, 0).u(surface_));
    shell_surface_ = make(Kind::ShellSurface);
    ask(Message(shell_, 2).u(shell_surface_).u(surface_));
    window_ = make(Kind::Window);
    ask(Message(shell_surface_, 1).u(window_));
    ask(Message(window_, 2).s("ZeroStream"));
    ask(Message(window_, 3).s("zerostream"));
    ask(Message(window_, 11).u(0));  // full screen
    if (viewporter_) viewport_ = make(Kind::Other), ask(Message(viewporter_, 1).u(viewport_).u(surface_));
    if (idle_) ask(Message(idle_, 1).u(make(Kind::Other)).u(surface_));  // the screen stays on
    ask(Message(surface_, 6));
    for (const double end = now() + 3; !configured_ && alive_ && now() < end;) read(100);
    if (!configured_ || !alive_) {
      error = problem_.empty() ? "the desktop gave the video no window" : problem_;
      return false;
    }
    if (screen_w_ <= 0 || screen_h_ <= 0) screen_w_ = 1280, screen_h_ = 720;
    level_ = 0;
    if (!plain_ && dmabuf_ && fitting(&Wayland::share_buffers)) {
      if (round_trip()) return true;
      error = "the desktop refused the picture: " + problem_;  // it hangs up after an error; the caller tries again without
      refused_ = true;
      return false;
    }
    // Fetching pictures back from the chip is slow, and the chip keeps 16 MB of graphics memory for itself. The processor
    // does better without it.
    if (const char* how = std::getenv("ZEROSTREAM_HDMI_WINDOW"); !plain_ && !(how && std::strcmp(how, "copy") == 0)) {
      error = "the desktop takes no pictures from it";
      if (!dmabuf_) chip_useless = true;
      return false;
    }
    level_ = 1;  // these pictures are copied twice, so start smaller
    if (shm_ && fitting(&Wayland::copy_buffers)) return true;
    error = "no memory for the picture";
    return false;
  }

  bool refused() const { return refused_; }
  void avoid_sharing() { no_sharing_ = true; }

  Frames::Frame* next() override {
    const double end = now() + .05;
    for (;;) {
      if (!read(0)) return nullptr;
      if (resized_ && !resize()) return nullptr;
      if (shown_)  // the last picture was used, and one is free
        for (Frames::Frame& f : frames_.all)
          if (!f.busy) return &f;
      const double left = end - now();
      if (left <= 0) return nullptr;
      if (!read(static_cast<int>(left * 1000) + 1)) return nullptr;
    }
  }

  void show(Frames::Frame& f) override {
    if (frames_.shared) {
      glFlush();
    } else if (!plain_) {
      const size_t stride = static_cast<size_t>(frames_.w) * 4, index = static_cast<size_t>(&f - frames_.all.data());
      frames_.read(f, memory_ + index * stride * static_cast<size_t>(frames_.h), stride);
    }
    shown_ = false;
    f.busy = true;
    callback_ = make(Kind::Callback);
    ask(Message(surface_, 3).u(callback_));
    ask(Message(surface_, 1).u(f.handle).i(0).i(0));
    ask(Message(surface_, 9).i(0).i(0).i(frames_.w).i(frames_.h));
    ask(Message(surface_, 6));
    hide_arrow();
  }

  bool alive() const override { return alive_; }
  int width() const override { return frames_.w; }
  int height() const override { return frames_.h; }
  float refresh() const override { return refresh_; }
  std::string name() const override { return frames_.shared ? "desktop" : plain_ ? "desktop, drawn by the processor" : "desktop, copied"; }
  size_t stride() const override { return static_cast<size_t>(frames_.w) * 4; }

  bool smaller() override {
    if (!viewport_ || level_ + 1 >= static_cast<int>(std::size(kHeights))) return false;
    ++level_;
    spare_ = 0;  // the video has its memory by now
    return resize();
  }

  bool idle() override {
    if (!read(0)) return false;
    return resized_ && resize();
  }

 private:
  uint32_t make(Kind kind) {
    uint32_t id;
    if (free_.empty()) {
      id = ++last_id_;
    } else {
      id = free_.back();
      free_.pop_back();
    }
    kinds_[id] = kind;
    return id;
  }

  void ask(Message& m, int fd = -1) { alive_ = alive_ && m.send(socket_, fd); }
  void ask(Message&& m, int fd = -1) { ask(m, fd); }

  // Handles what has arrived; waits up to `ms` for something. False once the connection is lost.
  bool read(int ms) {
    pollfd p{socket_, POLLIN, 0};
    if (!alive_) return false;
    if (::poll(&p, 1, ms) <= 0) return true;
    const size_t at = in_.size();
    in_.resize(at + 4096);
    const ssize_t n = recv(socket_, in_.data() + at, 4096, MSG_DONTWAIT);
    in_.resize(at + static_cast<size_t>(std::max<ssize_t>(n, 0)));
    if (n == 0 || (n < 0 && errno != EAGAIN && errno != EINTR)) return alive_ = false;
    size_t from = 0;
    while (in_.size() - from >= 8) {
      uint32_t head[2];
      std::memcpy(head, &in_[from], 8);
      const size_t size = head[1] >> 16;
      if (size < 8 || size % 4) return alive_ = false;
      if (in_.size() - from < size) break;
      std::vector<uint32_t> words(size / 4 - 2);
      if (!words.empty()) std::memcpy(words.data(), &in_[from + 8], size - 8);
      from += size;
      words.resize(words.size() + 8);  // short messages read as zeros
      event(head[0], head[1] & 0xffff, words);
    }
    in_.erase(in_.begin(), in_.begin() + static_cast<long>(from));
    return alive_;
  }

  bool round_trip() {
    const uint32_t id = make(Kind::Callback);
    ask(Message(1, 0).u(id));
    for (const double end = now() + 3; answered_ != id && now() < end;)
      if (!read(100)) return false;
    const bool done = answered_ == id;
    answered_ = 0;
    return done;
  }

  static std::string text(const std::vector<uint32_t>& w, size_t at) {
    const size_t size = w[at], room = (w.size() - at - 1) * 4;
    if (!size || size > room) return "";
    return std::string(reinterpret_cast<const char*>(&w[at + 1]), size - 1);
  }

  void bind(uint32_t registry, uint32_t name, const std::string& type, uint32_t version, uint32_t& object, Kind kind) {
    if (object) return;
    object = make(kind);
    ask(Message(registry, 0).u(name).s(type).u(version).u(object));
  }

  void event(uint32_t object, uint32_t number, const std::vector<uint32_t>& w) {
    const auto found = kinds_.find(object);
    switch (found == kinds_.end() ? Kind::None : found->second) {
      case Kind::Display:
        if (number == 0) {
          problem_ = text(w, 2);
          alive_ = false;
        } else if (number == 1) {
          kinds_.erase(w[0]);
          free_.push_back(w[0]);
        }
        break;
      case Kind::Registry: {
        if (number != 0) break;
        const std::string type = text(w, 1);
        const uint32_t name = w[0], version = w[1 + 1 + (w[1] + 3) / 4];
        if (type == "wl_compositor" && version >= 4) bind(object, name, type, 4, compositor_, Kind::Other);
        else if (type == "wl_shm") bind(object, name, type, 1, shm_, Kind::Other);
        else if (type == "xdg_wm_base") bind(object, name, type, 1, shell_, Kind::Shell);
        else if (type == "wp_viewporter") bind(object, name, type, 1, viewporter_, Kind::Other);
        else if (type == "zwp_linux_dmabuf_v1" && version >= 3 && !no_sharing_) bind(object, name, type, 3, dmabuf_, Kind::DmaBuf);
        else if (type == "wl_seat") bind(object, name, type, 1, seat_, Kind::Seat);
        else if (type == "zwlr_virtual_pointer_manager_v1") bind(object, name, type, 1, mice_, Kind::Other);
        else if (type == "wl_output") bind(object, name, type, 1, screen_, Kind::Screen);
        else if (type == "zwp_idle_inhibit_manager_v1") bind(object, name, type, 1, idle_, Kind::Other);
        break;
      }
      case Kind::Callback:
        if (object == callback_) shown_ = true;
        answered_ = object;
        break;
      case Kind::Buffer:
        for (Frames::Frame& f : frames_.all)
          if (f.handle == object) f.busy = false;
        break;
      case Kind::Seat:
        if (number == 0 && (w[0] & 1) && !pointer_) pointer_ = make(Kind::Pointer), ask(Message(object, 0).u(pointer_));
        break;
      case Kind::Pointer:
        if (number == 0) ask(Message(object, 0).u(w[0]).u(0).i(0).i(0));  // no mouse arrow over the video
        break;
      case Kind::Screen:
        if (number == 1 && (w[0] & 1) && w[3]) refresh_ = static_cast<float>(w[3]) / 1000;
        break;
      case Kind::Shell:
        if (number == 0) ask(Message(object, 3).u(w[0]));
        break;
      case Kind::ShellSurface:
        ask(Message(object, 4).u(w[0]));
        configured_ = true;
        break;
      case Kind::Window: {
        if (number == 1) alive_ = false;  // closed
        const int width = static_cast<int>(w[0]), height = static_cast<int>(w[1]);
        if (number != 0 || width <= 0 || height <= 0 || (width == screen_w_ && height == screen_h_)) break;
        screen_w_ = width, screen_h_ = height;
        resized_ = frames_.w > 0;
        break;
      }
      case Kind::DmaBuf:
        if (number == 1 && w[0] == kXrgb) modifiers_.push_back(static_cast<uint64_t>(w[1]) << 32 | w[2]);
        break;
      case Kind::None:
      case Kind::Other: break;
    }
  }

  // Without a mouse the desktop still shows its arrow, but does not let programs hide it. So the player brings a mouse
  // of its own, which only makes the desktop tell the window that the arrow is over it.
  void hide_arrow() {
    if (pointer_ || tried_mouse_ || !mice_ || !seat_) return;
    tried_mouse_ = true;
    const uint32_t mouse = make(Kind::Other);
    ask(Message(mice_, 0).u(seat_).u(mouse));
    ask(Message(mouse, 0).u(0).i(256).i(0));
    ask(Message(mouse, 4));
  }

  // Pixels to draw: as high as the level says, in the shape of the screen.
  void picture_size(int& w, int& h) const {
    w = screen_w_, h = screen_h_;
    if (!viewport_ || h <= kHeights[level_]) return;
    h = kHeights[level_];
    w = std::min(1920, static_cast<int>(std::lround(static_cast<double>(h) * screen_w_ / screen_h_ / 2)) * 2);
  }

  // With too little graphics memory a smaller picture is better than none.
  bool fitting(bool (Wayland::*make_buffers)()) {
    const int first = level_;
    for (;; ++level_) {
      if ((this->*make_buffers)()) return true;
      if (!viewport_ || level_ + 1 >= static_cast<int>(std::size(kHeights))) break;
    }
    level_ = first;
    return false;
  }

  bool share_buffers() {
    int w = 0, h = 0;
    picture_size(w, h);
    for (const bool plain : {false, true}) {
      if (!frames_.make(w, h, true, plain, spare_)) continue;
      const uint64_t modifier = frames_.all[0].shared.modifier;
      if (std::find(modifiers_.begin(), modifiers_.end(), modifier) == modifiers_.end()) continue;
      for (Frames::Frame& f : frames_.all) {
        const uint32_t params = make(Kind::Other);
        ask(Message(dmabuf_, 1).u(params));
        ask(Message(params, 1).u(0).u(0).u(f.shared.stride).u(static_cast<uint32_t>(modifier >> 32)).u(static_cast<uint32_t>(modifier)), f.shared.fd);
        f.handle = make(Kind::Buffer);
        ask(Message(params, 3).u(f.handle).i(w).i(h).u(kXrgb).u(0));
        ask(Message(params, 0));
      }
      fit();
      return true;
    }
    frames_.drop();
    return false;
  }

  bool copy_buffers() {
    int w = 0, h = 0;
    picture_size(w, h);
    if (plain_) frames_.make_plain(w = std::max(16, w / 16 * 16), h);  // rows that start where mpv likes them
    else if (!frames_.make(w, h, false, false, spare_ ? 1 : 0)) return false;
    const size_t one = static_cast<size_t>(w) * 4 * static_cast<size_t>(h);
    memory_size_ = one * frames_.all.size();
    const int fd = memfd_create("zerostream", MFD_CLOEXEC);
    void* at = MAP_FAILED;
    if (fd >= 0 && ftruncate(fd, static_cast<off_t>(memory_size_)) == 0)
      at = mmap(nullptr, memory_size_, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
    if (at == MAP_FAILED) {
      if (fd >= 0) close(fd);
      return false;
    }
    memory_ = static_cast<uint8_t*>(at);
    const uint32_t pool = make(Kind::Other);
    ask(Message(shm_, 0).u(pool).i(static_cast<int>(memory_size_)), fd);
    close(fd);
    for (size_t i = 0; i < frames_.all.size(); ++i) {
      frames_.all[i].handle = make(Kind::Buffer);
      frames_.all[i].pixels = memory_ + one * i;
      ask(Message(pool, 0).u(frames_.all[i].handle).i(static_cast<int>(one * i)).i(w).i(h).i(w * 4).u(kShmXrgb));
    }
    ask(Message(pool, 1));
    fit();
    return true;
  }

  // The window covers the screen whatever the size of the picture, and nothing shines through.
  void fit() {
    if (viewport_) ask(Message(viewport_, 2).i(screen_w_).i(screen_h_));
    const uint32_t region = make(Kind::Other);
    ask(Message(compositor_, 1).u(region));
    ask(Message(region, 1).i(0).i(0).i(screen_w_).i(screen_h_));
    ask(Message(surface_, 4).u(region));
    ask(Message(region, 0));
  }

  void drop_buffers() {
    for (Frames::Frame& f : frames_.all)
      if (f.handle && alive_) ask(Message(f.handle, 0)), kinds_[f.handle] = Kind::Other;
    frames_.drop();
    if (memory_) munmap(memory_, memory_size_);
    memory_ = nullptr;
  }

  bool resize() {
    resized_ = false;
    const bool shared = frames_.shared;
    drop_buffers();
    if ((shared && fitting(&Wayland::share_buffers)) || (shm_ && fitting(&Wayland::copy_buffers))) return true;
    alive_ = false;
    return false;
  }

  int socket_ = -1;
  bool alive_ = true, configured_ = false, resized_ = false, shown_ = true, refused_ = false, no_sharing_ = false, tried_mouse_ = false, plain_ = false;
  std::vector<uint8_t> in_;
  std::map<uint32_t, Kind> kinds_;
  std::vector<uint32_t> free_;
  uint32_t last_id_ = 1, answered_ = 0, callback_ = 0;
  uint32_t compositor_ = 0, shm_ = 0, shell_ = 0, viewporter_ = 0, dmabuf_ = 0, seat_ = 0, mice_ = 0, pointer_ = 0, screen_ = 0, idle_ = 0;
  uint32_t surface_ = 0, shell_surface_ = 0, window_ = 0, viewport_ = 0;
  std::vector<uint64_t> modifiers_;
  std::string problem_;
  int screen_w_ = 0, screen_h_ = 0, level_ = 0;
  // A 1080p picture is 3 MB, and the chip can hold a few at once.
  int spare_ = 2;
  float refresh_ = 60;
  Frames frames_;
  uint8_t* memory_ = nullptr;
  size_t memory_size_ = 0;
};

}  // namespace

std::atomic<bool> chip_useless{false};

std::unique_ptr<Output> open_wayland(const std::string& socket, bool plain, std::string& error) {
  auto out = std::make_unique<Wayland>();
  if (out->open(socket, plain, error)) return out;
  if (!out->refused()) return nullptr;
  out = std::make_unique<Wayland>();
  out->avoid_sharing();
  if (!out->open(socket, plain, error)) return nullptr;
  return out;
}

}  // namespace zerostream::tv
