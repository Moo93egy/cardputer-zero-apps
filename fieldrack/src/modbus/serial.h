#pragma once

#include <string>
#include <vector>

#include "sim/profile.h"

namespace fieldrack::modbus {

struct SerialPort {
  std::string path;   // /dev/ttyUSB0
  std::string label;  // "FTDI USB-RS485 Cable"
};
std::vector<SerialPort> list_serial();

// Opens the adapter with the profile's speed and framing. Returns the descriptor, or -1 and why.
int open_serial(const sim::Profile& p, std::string& path, std::string& error);
// The pause that ends an RTU frame (3.5 characters), in microseconds.
int frame_gap_us(int baud);

}  // namespace fieldrack::modbus
