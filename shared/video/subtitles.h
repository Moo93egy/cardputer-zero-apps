// Subtitles for the pictures of the hardware decoder. Anything in front of the video would make the desktop put every
// picture together itself, which takes the Zero five times as long as it has. So the text is written into the pictures.
#pragma once

#include <condition_variable>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "video/app.h"

namespace APP_NAMESPACE::player {

// A piece of a picture with see-through parts: blue, green, red (already multiplied), opacity.
struct Overlay {
  int x = 0, y = 0, w = 0, h = 0;
  std::vector<uint8_t> pixels;
};
// Writes the overlay into a decoded picture (an AVFrame) that lies in graphics memory.
void write_into(const void* frame, const Overlay& o);
// Draws it into 32-bit pixels, of which `to` is the first in the overlay's first row. Reads as little as it can: the
// memory of the decoder is slow to read.
void draw(const Overlay& o, uint8_t* to, size_t stride);

class Subtitles {
 public:
  struct Look {
    std::string text;           // lines separated by "\n"; empty: none
    int w = 0, h = 0;           // of the pictures
    int left = 0, top = 0;      // cut off on each side
    double pixel_aspect = 1, scale = 1;
    std::string font, fonts_dir;
    bool operator==(const Look& o) const {
      return text == o.text && w == o.w && h == o.h && left == o.left && top == o.top && pixel_aspect == o.pixel_aspect && scale == o.scale &&
             font == o.font && fonts_dir == o.fonts_dir;
    }
  };
  Subtitles();
  ~Subtitles();
  // Gets it ready on a thread of its own and writes it into the pictures decoded from then on.
  void show(const Look& look);

 private:
  void run();
  std::mutex mutex_;
  std::condition_variable changed_;
  Look wanted_, shown_;
  bool quit_ = false;
  std::thread thread_;
};
// The text as a picture. Null when there is none, or no libass.
std::shared_ptr<const Overlay> render(const Subtitles::Look& look);

}  // namespace APP_NAMESPACE::player
