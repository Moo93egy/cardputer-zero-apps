// The picture straight on the HDMI output, for a Zero without a running desktop.
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

#include "tv.h"

namespace ze {
namespace {

uint64_t address(const void* p) { return reinterpret_cast<uintptr_t>(p); }

class Kms : public Output {
 public:
  ~Kms() override {
    if (set_) {  // what was there before, e.g. the console
      wait(200);
      old_.set_connectors_ptr = address(&connector_);
      old_.count_connectors = old_.mode_valid ? 1 : 0;
      ioctl(fd_, DRM_IOCTL_MODE_SETCRTC, &old_);
    }
    for (Plain& p : plain_)
      if (p.map) munmap(p.map, p.size);
    if (fd_ >= 0) close(fd_);  // frees the rest
  }

  bool open(const std::string& card, const std::string& connector, std::string& error) {
    fd_ = ::open(card.c_str(), O_RDWR | O_CLOEXEC | O_NONBLOCK);
    if (fd_ < 0) {
      error = card + ": " + std::strerror(errno);
      return false;
    }
    if (!find(connector)) {
      error = "no usable picture size";
      return false;
    }
    old_.crtc_id = crtc_;
    ioctl(fd_, DRM_IOCTL_MODE_GETCRTC, &old_);
    const int w = mode_.hdisplay, h = mode_.vdisplay;
    // Drawn by the 3D chip in place; else copied into plain memory.
    bool ready = false;
    for (int way = 0; way < 2 && !ready; ++way) {
      ready = frames_.make(w, h, true, way == 1);
      for (Frames::Frame& f : frames_.all) ready = ready && share(f);
    }
    if (!ready) {
      ready = frames_.make(w, h, false);
      for (size_t i = 0; ready && i < plain_.size(); ++i) ready = allocate(plain_[i], frames_.all[i]);
    }
    if (!ready) {
      error = room_left() ? "the screen refused the picture" : "not enough graphics memory";
      return false;
    }
    drm_mode_crtc set{};
    set.crtc_id = crtc_;
    set.fb_id = frames_.all[0].handle;
    set.set_connectors_ptr = address(&connector_);
    set.count_connectors = 1;
    set.mode = mode_;
    set.mode_valid = 1;
    if (ioctl(fd_, DRM_IOCTL_MODE_SETCRTC, &set) != 0) {
      error = errno == EACCES || errno == EPERM ? "another program holds the screen" : std::string("the screen: ") + std::strerror(errno);
      return false;
    }
    set_ = true;
    front_ = &frames_.all[0];
    front_->busy = true;
    return true;
  }

  Frames::Frame* next() override {
    if (flipping_) wait(50);
    if (flipping_) return nullptr;
    for (Frames::Frame& f : frames_.all)
      if (!f.busy) return &f;
    return nullptr;
  }

  void show(Frames::Frame& f) override {
    if (frames_.shared) {
      glFlush();
    } else {
      const Plain& p = plain_[static_cast<size_t>(&f - frames_.all.data())];
      frames_.read(f, p.map, p.stride);
    }
    drm_mode_crtc_page_flip flip{};
    flip.crtc_id = crtc_;
    flip.fb_id = f.handle;
    flip.flags = DRM_MODE_PAGE_FLIP_EVENT;
    if (ioctl(fd_, DRM_IOCTL_MODE_PAGE_FLIP, &flip) != 0) {
      if (errno != EBUSY) alive_ = false;
      return;
    }
    f.busy = true;
    flipping_ = &f;
  }

  bool alive() const override { return alive_; }
  int width() const override { return frames_.w; }
  int height() const override { return frames_.h; }
  float refresh() const override { return static_cast<float>(mode_.vrefresh ? mode_.vrefresh : 60); }
  std::string name() const override { return frames_.shared ? "direct" : "direct, copied"; }

 private:
  struct Plain {
    uint8_t* map = nullptr;
    size_t size = 0;
    uint32_t stride = 0;
  };

  bool find(const std::string& wanted) {
    uint32_t crtcs[16] = {}, connectors[16] = {};
    drm_mode_card_res res{};
    res.crtc_id_ptr = address(crtcs), res.count_crtcs = 16;
    res.connector_id_ptr = address(connectors), res.count_connectors = 16;
    if (ioctl(fd_, DRM_IOCTL_MODE_GETRESOURCES, &res) != 0) return false;
    const bool hdmi = wanted.rfind("HDMI-A-", 0) == 0;
    for (uint32_t i = 0; i < std::min(res.count_connectors, 16u); ++i) {
      std::vector<drm_mode_modeinfo> modes(64);
      uint32_t encoders[8] = {};
      drm_mode_get_connector c{};
      c.connector_id = connectors[i];
      c.modes_ptr = address(modes.data()), c.count_modes = 64;
      c.encoders_ptr = address(encoders), c.count_encoders = 8;
      if (ioctl(fd_, DRM_IOCTL_MODE_GETCONNECTOR, &c) != 0 || c.connection != 1 || !c.count_modes) continue;
      if (hdmi && c.connector_type != DRM_MODE_CONNECTOR_HDMIA) continue;
      modes.resize(std::min(c.count_modes, 64u));
      connector_ = connectors[i];
      if (!choose(modes)) continue;
      for (uint32_t k = 0; k < std::min(c.count_encoders, 8u); ++k) {
        drm_mode_get_encoder e{};
        e.encoder_id = encoders[k];
        if (ioctl(fd_, DRM_IOCTL_MODE_GETENCODER, &e) != 0) continue;
        if (e.crtc_id) crtc_ = e.crtc_id;
        for (uint32_t n = 0; !crtc_ && n < std::min(res.count_crtcs, 16u); ++n)
          if (e.possible_crtcs >> n & 1) crtc_ = crtcs[n];
        if (crtc_) return true;
      }
    }
    return false;
  }

  // 1280x720 with 60 pictures per second is the most the 3D chip fills in time.
  bool choose(const std::vector<drm_mode_modeinfo>& modes) {
    float best = -1;
    for (const drm_mode_modeinfo& m : modes) {
      if (m.flags & DRM_MODE_FLAG_INTERLACE || m.hdisplay < 640 || m.hdisplay > 1920 || m.vdisplay > 1200) continue;
      float score = 100 - std::abs(m.hdisplay - 1280) / 20.f - std::abs(m.vdisplay - 720) / 10.f - std::abs(static_cast<float>(m.vrefresh) - 60) / 4;
      if (m.type & DRM_MODE_TYPE_PREFERRED) score += 5;
      if (score > best) best = score, mode_ = m;
    }
    return best > -1;
  }

  bool share(Frames::Frame& f) {
    drm_prime_handle prime{};
    prime.fd = f.shared.fd;
    if (ioctl(fd_, DRM_IOCTL_PRIME_FD_TO_HANDLE, &prime) != 0) return false;
    return add(f, prime.handle, f.shared.stride, f.shared.modifier);
  }

  bool allocate(Plain& p, Frames::Frame& f) {
    drm_mode_create_dumb make{};
    make.width = static_cast<uint32_t>(frames_.w), make.height = static_cast<uint32_t>(frames_.h), make.bpp = 32;
    if (ioctl(fd_, DRM_IOCTL_MODE_CREATE_DUMB, &make) != 0) return false;
    drm_mode_map_dumb map{};
    map.handle = make.handle;
    if (ioctl(fd_, DRM_IOCTL_MODE_MAP_DUMB, &map) != 0) return false;
    void* at = mmap(nullptr, make.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, static_cast<off_t>(map.offset));
    if (at == MAP_FAILED) return false;
    p = {static_cast<uint8_t*>(at), make.size, make.pitch};
    std::memset(p.map, 0, p.size);
    return add(f, make.handle, make.pitch, DRM_FORMAT_MOD_INVALID);
  }

  bool add(Frames::Frame& f, uint32_t handle, uint32_t stride, uint64_t modifier) {
    drm_mode_fb_cmd2 fb{};
    fb.width = static_cast<uint32_t>(frames_.w), fb.height = static_cast<uint32_t>(frames_.h);
    fb.pixel_format = DRM_FORMAT_XRGB8888;
    fb.handles[0] = handle, fb.pitches[0] = stride;
    if (modifier != DRM_FORMAT_MOD_INVALID) fb.flags = DRM_MODE_FB_MODIFIERS, fb.modifier[0] = modifier;
    if (ioctl(fd_, DRM_IOCTL_MODE_ADDFB2, &fb) != 0) return false;
    f.handle = fb.fb_id;
    return true;
  }

  // Waits until the last picture is on the screen; the one before is free then.
  void wait(int ms) {
    pollfd p{fd_, POLLIN, 0};
    if (!flipping_ || ::poll(&p, 1, ms) <= 0) return;
    alignas(8) char buffer[512];
    const ssize_t n = read(fd_, buffer, sizeof buffer);
    for (ssize_t at = 0; at + static_cast<ssize_t>(sizeof(drm_event)) <= n;) {
      const auto* e = reinterpret_cast<const drm_event*>(buffer + at);
      if (e->type == DRM_EVENT_FLIP_COMPLETE && flipping_) {
        if (front_) front_->busy = false;
        front_ = flipping_;
        flipping_ = nullptr;
      }
      if (!e->length) break;
      at += e->length;
    }
  }

  int fd_ = -1;
  uint32_t connector_ = 0, crtc_ = 0;
  drm_mode_modeinfo mode_{};
  drm_mode_crtc old_{};
  bool set_ = false, alive_ = true;
  Frames frames_;
  std::array<Plain, 3> plain_;
  Frames::Frame *front_ = nullptr, *flipping_ = nullptr;
};

}  // namespace

std::unique_ptr<Output> open_kms(const std::string& card, const std::string& connector, std::string& error) {
  auto out = std::make_unique<Kms>();
  if (!out->open(card, connector, error)) return nullptr;
  return out;
}

}  // namespace ze
