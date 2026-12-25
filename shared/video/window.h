// A full-screen window on the desktop that runs on the HDMI monitor, spoken to directly over the Wayland socket. The
// processor draws into it. The picture may be smaller than the screen: the desktop enlarges it. On the Zero the desktop
// does that with the processor too (WLR_RENDERER=pixman, as its graphics chip has no MMU), about 38 ms a picture at
// 1920x1200, so this is for what the hardware decoder cannot take, and for black.
#pragma once

#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>

#include "video/app.h"

namespace APP_NAMESPACE::tv {

struct Frame {
  uint32_t handle = 0;  // the desktop's name for it
  bool busy = false;
  uint8_t* pixels = nullptr;  // where to draw, 32 bits, blue first, the top row first
};

class Output {
 public:
  virtual ~Output() = default;
  // The next frame to draw into; waits for the screen a little. Null: nothing to draw now.
  virtual Frame* next() = 0;
  virtual void show(Frame& f) = 0;
  // Between pictures (paused): answers the desktop, and waits up to `ms` for it. True when the window changed and wants a
  // new picture.
  virtual bool idle(int ms = 0) = 0;
  // Bytes from one row of Frame::pixels to the next.
  virtual size_t stride() const = 0;
  // Fewer pixels, for a processor that cannot keep up. False: it is as small as it gets.
  virtual bool smaller() = 0;
  virtual bool alive() const = 0;
  virtual int width() const = 0;
  virtual int height() const = 0;
  virtual float refresh() const = 0;
};

// Black: a few pixels only, always black.
enum class Picture { Video, Black };
std::unique_ptr<Output> open_window(const std::string& socket, Picture picture, std::string& error);

}  // namespace APP_NAMESPACE::tv
