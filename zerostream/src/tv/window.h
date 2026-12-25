// A video picture on the desktop that runs on the HDMI monitor: a full-screen window, spoken to directly over the
// Wayland socket. The picture may be smaller than the screen; the display hardware enlarges it while it is sent out, so
// far less memory traffic is needed than for a full-size one. Copied from ZeroKick (soccer/src/tv*), where this runs well
// on the Zero.
#pragma once

#include <array>
#include <atomic>
#include <memory>
#include <string>
#include <vector>

#include "tv/gl.h"

namespace zerostream::tv {

// Three pictures in turn: drawn by the 3D chip straight into shared memory if possible, otherwise read back.
class Frames {
 public:
  struct Frame {
    SharedPicture shared;
    GLuint fbo = 0;
    uint32_t handle = 0;  // the output's name for it
    bool busy = false;
    uint8_t* pixels = nullptr;  // without the 3D chip: where to draw, 32 bits, blue first, the top row first
  };
  ~Frames() { drop(); }
  // `spare`: refuse unless that many pieces of 6 MB of graphics memory stay free for the video itself.
  bool make(int w, int h, bool share, bool plain, int spare);
  // Only the size: the processor draws into the memory that the output gives to each frame.
  void make_plain(int w, int h);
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
  // Between pictures (paused): answers the desktop. True when the window changed and wants a new picture.
  virtual bool idle() = 0;
  // Bytes from one row of Frame::pixels to the next.
  virtual size_t stride() const = 0;
  // Fewer pixels, to save graphics memory. False: it is as small as it gets.
  virtual bool smaller() = 0;
  virtual bool alive() const = 0;
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual float refresh() const = 0;
  virtual std::string name() const = 0;
};

// The desktop was asked and does not show pictures straight from the chip's memory (the Zero's does not).
extern std::atomic<bool> chip_useless;
// `plain`: the processor draws the pictures. Smaller, but takes no graphics memory from the chip's small pool.
std::unique_ptr<Output> open_wayland(const std::string& socket, bool plain, std::string& error);

}  // namespace zerostream::tv
