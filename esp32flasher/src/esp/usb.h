#pragma once

#include <string>
#include <vector>

// The boards plugged into the Zero's USB ports.
namespace esp32flasher::esp {

struct UsbPort {
  enum class Kind {
    Bridge,    // a USB serial chip (CP210x, CH340, FTDI) that can reset the board
    Jtag,      // the USB serial port built into S3, C3, C6, ... (always there, can reset the chip)
    Native,    // USB made by the running program, or the S2's boot mode
    Other,     // a serial port of something else
  };
  std::string path;    // /dev/ttyUSB0
  std::string usb;     // where it is plugged in ("1-1.3"): stays the same when the port number changes
  std::string label;   // "CP2102N USB to UART"
  Kind kind = Kind::Bridge;
  int vid = 0, pid = 0;
  std::string id() const { return usb.empty() ? path : usb; }
};

// $ESP32FLASHER_PORTS ("/dev/pts/3=Test board,...") replaces the search, for tests.
std::vector<UsbPort> list_ports(const std::string& sys = "/sys", const std::string& dev = "/dev");
// The port at the same USB socket, which may have a new name after a reset.
bool find_again(const UsbPort& old, UsbPort& now);

// What to check when no board shows up.
struct UsbHint {
  bool host_mode = true;     // the Zero's USB hub is there (side switch on Host)
  std::string no_driver;     // a USB serial chip without a driver
};
UsbHint usb_hint(const std::string& sys = "/sys");

}  // namespace esp32flasher::esp
