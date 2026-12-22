// Screen brightness through /sys/class/backlight, when this user may write it.
#pragma once

#include <string>

namespace beyond {

class Backlight {
 public:
  Backlight();
  ~Backlight();  // gives the screen back as it was
  bool available() const { return !path_.empty(); }
  int percent() const { return start_ * 100 / max_; }
  void set(int percent);
  void off();

 private:
  void write(int value);
  std::string path_;
  int max_ = 1, start_ = 1, last_ = -1;
};

}  // namespace beyond
