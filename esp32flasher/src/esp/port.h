#pragma once

#include <atomic>
#include <cstdint>
#include <string>

#include "esp/usb.h"
#include "esp_loader_io.h"

namespace esp32flasher::esp {

// A serial port with the DTR and RTS lines that reset an ESP32 board.
class SerialPort {
 public:
  SerialPort() = default;
  ~SerialPort() { close(); }
  SerialPort(const SerialPort&) = delete;
  SerialPort& operator=(const SerialPort&) = delete;

  std::string open(const std::string& path, uint32_t baud);  // "" or why not
  void close();
  bool is_open() const { return fd_ >= 0; }
  bool set_baud(uint32_t baud);
  bool set_lines(bool dtr, bool rts);
  bool write_all(const uint8_t* data, size_t n, int timeout_ms, const std::atomic<bool>* cancel = nullptr);
  // One read of up to n bytes. 0: nothing came in time, -1: the port is gone.
  int read_some(uint8_t* data, size_t n, int timeout_ms);
  void drop_input();

 private:
  int fd_ = -1;
};

// Connects SerialPort to Espressif's flasher library.
struct LoaderPort {
  enum class Reset { None, Classic, ClassicSlow, Jtag };
  esp_loader_port_t port{};
  SerialPort serial;
  Reset reset = Reset::None;      // how to start the chip's boot mode
  const std::atomic<bool>* cancel = nullptr;
  std::string last_error;         // the library's last error message
  bool gone = false;              // the board was unplugged

  LoaderPort();

  int64_t deadline = 0;
  uint8_t buffer[4096];
  size_t have = 0, used = 0;
};

// Leaves boot mode and starts the board's program.
void reset_to_program(SerialPort& s);

int64_t now_ms();

}  // namespace esp32flasher::esp
