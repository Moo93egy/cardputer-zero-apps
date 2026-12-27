// The picture on an HDMI monitor. When the Zero's desktop runs there, the picture is a full-screen window on it (Wayland,
// spoken directly over its socket); without a desktop the program sets the picture itself (kernel mode setting).
#pragma once

#include <array>
#include <memory>
#include <string>
#include <vector>

#include "gl.h"

namespace tv {

// Three pictures in turn: drawn by the 3D chip straight into shared memory if possible, otherwise read back.
class Frames {
 public:
  struct Frame {
    SharedPicture shared;
    GLuint fbo = 0;
    uint32_t handle = 0;  // the output's name for it
    bool busy = false;
  };
  ~Frames() { drop(); }
  bool make(int w, int h, bool share, bool plain = false);
  void drop();
  // Reads a finished frame, for outputs that need the pixels: 32 bits, blue first, the top row first.
  void read(const Frame& f, uint8_t* to, size_t stride);

  std::array<Frame, 3> all;
  int w = 0, h = 0;
  bool shared = false;

 private:
  std::vector<uint8_t> rows_;
  bool blue_first_ = false;
};

class Output {
 public:
  virtual ~Output() = default;
  // The next frame to draw into; waits for the screen a little. Null: nothing to draw now.
  virtual Frames::Frame* next() = 0;
  virtual void show(Frames::Frame& f) = 0;
  virtual bool alive() const = 0;
  virtual bool smaller() { return false; }  // use fewer pixels: too slow, or graphics memory is needed elsewhere
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual float refresh() const = 0;
  virtual std::string name() const = 0;
  int seen = 0;  // pictures that reached the screen, counted up
};

std::unique_ptr<Output> open_wayland(const std::string& socket, std::string& error);
std::unique_ptr<Output> open_kms(const std::string& card, const std::string& connector, std::string& error);

class Tv {
 public:
  // Looks for a monitor now and then; call it for every picture.
  void poll(double now, bool wanted);
  static bool plugged();
  void close();
  bool on() const { return out_ != nullptr; }
  bool connected() const { return connected_; }
  // Between next() and show(), draw into frame()->fbo. False: there is no need for a picture now.
  bool next();
  const Frames::Frame& frame() const { return *frame_; }
  int width() const { return out_->width(); }
  int height() const { return out_->height(); }
  void show();
  // New pictures since the last call; a menu that stands still is not a slow screen.
  void offered(int count) { offered_ += count; }
  bool smaller() { return out_ && out_->smaller(); }
  // For the settings, e.g. "1280x720, desktop, 60 of 60 pictures/s".
  const std::string& status() const { return status_; }

 private:
  void look(double now);
  void measure(double now);
  void describe();

  std::unique_ptr<Output> out_;
  Frames::Frame* frame_ = nullptr;
  bool connected_ = false;
  double looked_ = -9, since_ = 0, retry_ = 0, measured_ = 0;
  float before_ = 0;
  int shown_ = 0, offered_ = 0, slow_ = 0;
  std::string status_, error_, speed_;
};

}  // namespace tv
