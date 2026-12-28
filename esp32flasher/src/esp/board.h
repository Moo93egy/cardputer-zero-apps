#pragma once

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "esp/plan.h"
#include "esp/port.h"
#include "esp_loader.h"

namespace esp32flasher::esp {

// How far a job is. Written by the job, read by the screen.
class Progress {
 public:
  std::atomic<uint64_t> done{0}, total{0};
  std::atomic<uint64_t> before{0}, overall{0};  // several files: bytes in the finished ones, and in all
  std::atomic<bool> cancel{false};
  std::atomic<bool> writing{false};  // the flash is being changed: stopping leaves it incomplete
  void step(const std::string& text, uint64_t total_bytes = 0);
  std::string text() const;
  int64_t step_started() const { return started_; }

 private:
  mutable std::mutex mutex_;
  std::string text_;
  std::atomic<int64_t> started_{0};
};

// A connected board: its chip runs Espressif's small helper program (in RAM) that reads and writes the flash.
// All calls block and return "" or what went wrong. Use from one thread at a time.
class Board {
 public:
  explicit Board(UsbPort port) : usb_(std::move(port)) {}
  ~Board();

  std::string connect(uint32_t speed, Progress& p);
  std::string write(const Plan& plan, Progress& p);
  std::string erase_all(Progress& p);
  std::string erase(uint32_t offset, uint32_t size, Progress& p);
  // Saves a part of the flash to a file and compares it with the board afterwards.
  std::string save(uint32_t offset, uint32_t size, const std::string& path, Progress& p);
  std::string read_table();  // fills target.table
  void restart();            // starts the board's program and closes the connection

  bool connected() const { return connected_; }
  const UsbPort& usb() const { return usb_; }

  Target target;
  std::string mac;
  bool encrypted = false, secure_boot = false;

 private:
  std::string attempt(LoaderPort::Reset reset, int trials);
  std::string fail(const std::string& what, int error, const Progress& p);

  UsbPort usb_;
  LoaderPort io_;
  esp_loader_t loader_{};
  bool connected_ = false;
};

std::string md5_hex(const Bytes& data);

}  // namespace esp32flasher::esp
