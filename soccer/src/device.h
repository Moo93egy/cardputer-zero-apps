// The Cardputer Zero's LCD (framebuffer), keyboards and game controllers (evdev).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include "pad.h"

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
constexpr unsigned kI = 23, kJ = 36, kK = 37, kL = 38;
// Buttons of a game controller, by their place; its directions arrive as the arrow keys. Outside the range of real keys.
constexpr unsigned kSouth = 0x301, kEast = 0x302, kWest = 0x303, kNorth = 0x304, kL1 = 0x305, kR1 = 0x306, kL2 = 0x307, kR2 = 0x308, kSelect = 0x309;
constexpr unsigned kStart = 0x310, kTwice = 0x311, kAimUp = 0x312, kAimDown = 0x313, kAimLeft = 0x314, kAimRight = 0x315;
}  // namespace key

class Keyboard {
 public:
  Keyboard();
  ~Keyboard();
  // Adds the keys pressed since the last call. Arrow keys repeat while they are held, for menus.
  void poll(double now, std::vector<unsigned>& pressed);
  // True while the key is held, and for at least one poll after a short tap.
  bool held(unsigned code) const;
  // The controller in use, or null if the last key came from a keyboard.
  const Pad* pad() const;
  void rumble(float force, int ms);  // the controller in use, if it can

 private:
  struct Device {
    int fd;
    std::string path;
    std::vector<unsigned> held;
    bool is_pad = false;
    Pad pad;
    double repeat = 0;  // when a held direction counts again
    int effect = -1;    // the driver's number for our rumble; -2: it cannot
  };
  void scan();
  void read_pad(Device& d, double now, std::vector<unsigned>& pressed);

  std::vector<Device> devices_;
  std::vector<unsigned> tapped_;
  double scanned_ = 0;
  std::string last_;  // the device that was used last
};

}  // namespace zk
