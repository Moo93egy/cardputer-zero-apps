#include "esp/port.h"

#include <asm/termbits.h>  // termios2: any baud rate (74880 for the ESP8266's boot messages)
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstring>

#include "core/log.h"

namespace esp32flasher::esp {

int64_t now_ms() {
  timespec t{};
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<int64_t>(t.tv_sec) * 1000 + t.tv_nsec / 1000000;
}

std::string SerialPort::open(const std::string& path, uint32_t baud) {
  close();
  fd_ = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd_ < 0) {
    if (errno == EACCES) return "No permission for " + path + ". Over SSH run: sudo usermod -aG dialout $USER, then restart the Zero.";
    if (errno == EBUSY) return path + " is used by another app";
    return path + ": " + strerror(errno);
  }
  if (ioctl(fd_, TIOCEXCL) != 0 || !set_baud(baud)) {
    close();
    return path + " isn't a serial port";
  }
  return "";
}

void SerialPort::close() {
  if (fd_ < 0) return;
  ioctl(fd_, TIOCNXCL);
  ::close(fd_);
  fd_ = -1;
}

bool SerialPort::set_baud(uint32_t baud) {
  termios2 t{};
  if (ioctl(fd_, TCGETS2, &t) != 0) return false;
  t.c_iflag = 0;
  t.c_oflag = 0;
  t.c_lflag = 0;
  t.c_cflag = CS8 | CREAD | CLOCAL | BOTHER;  // no HUPCL: closing the port doesn't touch the lines
  t.c_ispeed = t.c_ospeed = baud;
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  return ioctl(fd_, TCSETSW2, &t) == 0;
}

bool SerialPort::set_lines(bool dtr, bool rts) {
  // Both lines in one call, so the board's reset circuit sees no state in between.
  int s = 0;
  if (ioctl(fd_, TIOCMGET, &s) != 0) return false;
  s &= ~(TIOCM_DTR | TIOCM_RTS);
  if (dtr) s |= TIOCM_DTR;
  if (rts) s |= TIOCM_RTS;
  return ioctl(fd_, TIOCMSET, &s) == 0;
}

bool SerialPort::write_all(const uint8_t* data, size_t n, int timeout_ms, const std::atomic<bool>* cancel) {
  const int64_t end = now_ms() + timeout_ms;
  while (n) {
    if (cancel && *cancel) return false;
    const ssize_t w = ::write(fd_, data, n);
    if (w > 0) {
      data += w;
      n -= static_cast<size_t>(w);
      continue;
    }
    if (w < 0 && errno != EAGAIN && errno != EINTR) return false;
    if (now_ms() >= end) return false;
    pollfd p{fd_, POLLOUT, 0};
    poll(&p, 1, 50);
    if (p.revents & (POLLERR | POLLHUP | POLLNVAL)) return false;
  }
  return true;
}

int SerialPort::read_some(uint8_t* data, size_t n, int timeout_ms) {
  pollfd p{fd_, POLLIN, 0};
  const int r = poll(&p, 1, timeout_ms);
  if (r < 0) return errno == EINTR ? 0 : -1;
  if (r == 0) return 0;
  if (p.revents & POLLIN) {
    const ssize_t got = ::read(fd_, data, n);
    if (got > 0) return static_cast<int>(got);
    if (got < 0 && (errno == EAGAIN || errno == EINTR)) return 0;
  }
  return -1;  // hung up: unplugged
}

void SerialPort::drop_input() { ioctl(fd_, TCFLSH, TCIFLUSH); }

void reset_to_program(SerialPort& s) {
  // RTS holds the chip in reset, DTR stays off so it starts its program.
  s.set_lines(false, true);
  usleep(100000);
  s.set_lines(false, false);
}

// ---------- the library's port functions ----------

namespace {

LoaderPort& self(esp_loader_port_t* p) { return *reinterpret_cast<LoaderPort*>(reinterpret_cast<char*>(p) - offsetof(LoaderPort, port)); }

void enter_bootloader(esp_loader_port_t* port) {
  LoaderPort& p = self(port);
  SerialPort& s = p.serial;
  switch (p.reset) {
    case LoaderPort::Reset::None: break;
    case LoaderPort::Reset::Classic:
    case LoaderPort::Reset::ClassicSlow:
      // RTS: reset, DTR: the boot pin, both through the board's two transistors.
      s.set_lines(false, false);
      s.set_lines(true, true);
      s.set_lines(false, true);
      usleep(100000);
      s.set_lines(true, false);
      usleep(p.reset == LoaderPort::Reset::ClassicSlow ? 550000 : 50000);
      s.set_lines(false, false);
      break;
    case LoaderPort::Reset::Jtag:
      s.set_lines(false, false);
      usleep(100000);
      s.set_lines(true, false);
      usleep(100000);
      s.set_lines(true, true);
      s.set_lines(false, true);
      usleep(100000);
      s.set_lines(false, false);
      usleep(100000);
      break;
  }
  s.drop_input();
  p.have = p.used = 0;
}

void reset_target(esp_loader_port_t* port) { reset_to_program(self(port).serial); }
void start_timer(esp_loader_port_t* port, uint32_t ms) { self(port).deadline = now_ms() + ms; }
uint32_t remaining_time(esp_loader_port_t* port) { return static_cast<uint32_t>(std::max<int64_t>(0, self(port).deadline - now_ms())); }
void delay_ms(esp_loader_port_t*, uint32_t ms) { usleep(ms * 1000); }

void log_line(esp_loader_port_t* port, esp_loader_log_level_t level, const char* fmt, va_list args) {
  char b[200];
  vsnprintf(b, sizeof b, fmt, args);
  if (level == ESP_LOADER_LOG_LEVEL_ERROR) self(port).last_error = b;
  log::info("loader: %s", b);
}

esp_loader_error_t change_rate(esp_loader_port_t* port, uint32_t baud) {
  return self(port).serial.set_baud(baud) ? ESP_LOADER_SUCCESS : ESP_LOADER_ERROR_FAIL;
}

esp_loader_error_t write_bytes(esp_loader_port_t* port, const uint8_t* data, uint16_t size, uint32_t) {
  LoaderPort& p = self(port);
  return p.serial.write_all(data, size, 5000, p.cancel) ? ESP_LOADER_SUCCESS : ESP_LOADER_ERROR_FAIL;
}

esp_loader_error_t read_bytes(esp_loader_port_t* port, uint8_t* data, uint16_t size, uint32_t) {
  LoaderPort& p = self(port);
  while (size) {
    if (p.used < p.have) {
      const size_t n = std::min<size_t>(size, p.have - p.used);
      std::memcpy(data, p.buffer + p.used, n);
      p.used += n;
      data += n;
      size = static_cast<uint16_t>(size - n);
      continue;
    }
    if (p.cancel && *p.cancel) return ESP_LOADER_ERROR_FAIL;
    const int64_t left = p.deadline - now_ms();
    if (left <= 0) return ESP_LOADER_ERROR_TIMEOUT;
    const int n = p.serial.read_some(p.buffer, sizeof p.buffer, static_cast<int>(std::min<int64_t>(left, 100)));
    if (n < 0) return p.gone = true, ESP_LOADER_ERROR_FAIL;
    p.used = 0;
    p.have = static_cast<size_t>(n);
  }
  return ESP_LOADER_SUCCESS;
}

const esp_loader_port_ops_t kOps = [] {
  esp_loader_port_ops_t o{};
  o.enter_bootloader = enter_bootloader;
  o.reset_target = reset_target;
  o.start_timer = start_timer;
  o.remaining_time = remaining_time;
  o.delay_ms = delay_ms;
  o.log = log_line;
  o.change_transmission_rate = change_rate;
  o.write = write_bytes;
  o.read = read_bytes;
  return o;
}();

}  // namespace

LoaderPort::LoaderPort() { port.ops = &kOps; }

}  // namespace esp32flasher::esp
