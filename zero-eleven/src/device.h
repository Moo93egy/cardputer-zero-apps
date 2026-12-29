// The Cardputer Zero's LCD (framebuffer), keyboards and game controllers (evdev).
#pragma once

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

#include "pad.h"

namespace ze {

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
constexpr unsigned k1 = 2, kQ = 16;  // 1 to 6 and Q to Y follow each other: the strategies, then the team back and forward
constexpr unsigned kI = 23, kJ = 36, kK = 37, kL = 38;
// Buttons of a game controller, by their place; its directions arrive as the arrow keys. Outside the range of real keys.
constexpr unsigned kSouth = 0x301, kEast = 0x302, kWest = 0x303, kNorth = 0x304, kL1 = 0x305, kR1 = 0x306, kL2 = 0x307, kR2 = 0x308, kSelect = 0x309;
constexpr unsigned kStart = 0x310, kTwice = 0x311, kAimUp = 0x312, kAimDown = 0x313, kAimLeft = 0x314, kAimRight = 0x315;
}  // namespace key

struct Press {
  unsigned code;
  int from;  // 0: a keyboard, all of them count as one; otherwise a controller; it keeps its number when it comes back to the same port
};

class Keyboard {
 public:
  Keyboard();
  ~Keyboard();
  // Adds the keys pressed since the last call. Arrow keys repeat while they are held, for menus.
  void poll(double now, std::vector<Press>& pressed);
  // True while the key is held, and for at least one poll after a short tap.
  bool held(unsigned code) const;
  bool held(unsigned code, int from) const;
  int last() const { return last_; }  // what was used last, see Press::from
  const Pad* pad(int from) const;     // null for the keyboard, or if it is gone
  bool there(int from) const { return from == 0 || pad(from); }
  void rumble(int from, float force, int ms);  // if it can

 private:
  struct Device {
    int fd, id;
    std::string path;
    std::vector<unsigned> held;
    bool is_pad = false;
    Pad pad;
    double repeat = 0;  // when a held direction counts again
    int effect = -1;    // the driver's number for our rumble; -2: it cannot
    int stops = 0;      // how often it is still told to stop shaking, and when next
    double stop_at = 0;
  };
  void scan();
  static bool shake(Device& d, float force, int ms);
  void read_pad(Device& d, double now, std::vector<Press>& pressed);

  std::vector<Device> devices_;
  std::vector<Press> tapped_;
  std::map<std::string, unsigned long> others_;  // neither keyboard nor controller: path and inode, not to be opened again
  std::map<std::string, int> numbers_;           // of the controllers, by the port
  double scanned_ = 0, now_ = 0, shaken_ = -99;
  bool calm_ = false;  // a controller dropped out while it shook: the port has too little power for that
  int last_ = 0, pads_ = 0;  // pads_: how many controllers have been connected so far
};

}  // namespace ze
