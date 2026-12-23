// The Cardputer Zero's LCD (framebuffer) and keyboards (evdev).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "canvas.h"
#include "keys.h"

namespace dirtduel {

class Display {
 public:
  ~Display();
  bool open(std::string& error);
  // Copies the lines that changed since the last call to the screen.
  void show(const Canvas& canvas);

 private:
  int fd_ = -1;
  uint8_t* map_ = nullptr;
  size_t map_len_ = 0, stride_ = 0;
  int width_ = 0, height_ = 0, bpp_ = 0;
  std::vector<Color> shown_;
};

class Keyboard {
 public:
  Keyboard();
  ~Keyboard();
  // Reads what was pressed since the last call.
  void poll(uint32_t now_ms, std::vector<ui::KeyEvent>& out);
  // Which directions are held: x is -1 for left, +1 for right; y is -1 for up, +1 for down.
  void direction(int& x, int& y) const;

 private:
  struct Device {
    int fd;
    std::string path;
    ui::KeyLayout layout;
    std::vector<unsigned> held[4];  // up, down, left, right
  };
  void scan();
  void handle(Device& d, unsigned code, int value, std::vector<ui::KeyEvent>& out);

  std::vector<Device> devices_;
  uint32_t last_scan_ = 0;
  bool shift_ = false, caps_ = false;
};

}  // namespace dirtduel
