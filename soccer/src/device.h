// The Cardputer Zero's LCD (framebuffer) and keyboards (evdev).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace zk {

class Display {
 public:
  ~Display();
  bool open(std::string& error);
  // 320x170 RGB565, bottom row first, as OpenGL hands it over.
  void show(const std::vector<uint16_t>& picture);
  void clear();

 private:
  int fd_ = -1;
  uint8_t* map_ = nullptr;
  size_t map_len_ = 0, stride_ = 0;
  int width_ = 0, height_ = 0, bytes_ = 0;
};

// Linux key codes (input-event-codes.h). Letters are the same on the Zero's own keyboard.
namespace key {
constexpr unsigned kEsc = 1, kBackspace = 14, kEnter = 28, kSpace = 57;
constexpr unsigned kF = 33, kZ = 44, kX = 45, kC = 46;  // the Zero's arrow keys without fn
constexpr unsigned kUp = 103, kLeft = 105, kRight = 106, kDown = 108;
constexpr unsigned kJ = 36, kK = 37, kL = 38;
}  // namespace key

class Keyboard {
 public:
  Keyboard();
  ~Keyboard();
  // Adds the keys pressed since the last call. Arrow keys repeat while they are held, for menus.
  void poll(double now, std::vector<unsigned>& pressed);
  // True while the key is held, and for at least one poll after a short tap.
  bool held(unsigned code) const;

 private:
  struct Device {
    int fd;
    std::string path;
    std::vector<unsigned> held;
  };
  void scan();

  std::vector<Device> devices_;
  std::vector<unsigned> tapped_;
  double scanned_ = 0;
};

}  // namespace zk
