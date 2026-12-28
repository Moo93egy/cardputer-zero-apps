#include <asm/termbits.h>  // termios2: any speed
#include <fcntl.h>
#include <poll.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

#include "net/link.h"

namespace fs = std::filesystem;

namespace zutty::net {
namespace {

std::string line_of(const fs::path& p) {
  std::ifstream f(p);
  std::string s;
  std::getline(f, s);
  while (!s.empty() && (s.back() == '\r' || s.back() == ' ')) s.pop_back();
  return s;
}

int hex_of(const fs::path& p) { return static_cast<int>(std::strtol(line_of(p).c_str(), nullptr, 16)); }

const char* chip_maker(int vid) {
  switch (vid) {
    case 0x10C4: return "CP210x adapter";
    case 0x1A86: return "CH340 adapter";
    case 0x0403: return "FTDI adapter";
    case 0x067B: return "PL2303 adapter";
    default: return nullptr;
  }
}

}  // namespace

std::vector<SerialPortInfo> list_serial(const std::string& sys, const std::string& dev) {
  std::vector<SerialPortInfo> usb, pins;
  if (const char* env = std::getenv("ZUTTY_PORTS")) {  // tests: path=label,path=label
    std::stringstream ss(env);
    std::string item;
    while (std::getline(ss, item, ',')) {
      const size_t eq = item.find('=');
      std::error_code ec;
      if (fs::exists(item.substr(0, eq), ec)) usb.push_back({item.substr(0, eq), eq == std::string::npos ? "Test port" : item.substr(eq + 1), "test"});
    }
    return usb;
  }
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(sys + "/class/tty", ec)) {
    const std::string n = e.path().filename().string();
    SerialPortInfo p;
    p.path = dev + "/" + n;
    std::error_code ec2;
    if (n.rfind("ttyUSB", 0) == 0 || n.rfind("ttyACM", 0) == 0) {
      fs::path d = fs::canonical(e.path() / "device", ec2);
      for (int i = 0; !ec2 && i < 5 && d.has_relative_path(); ++i, d = d.parent_path()) {
        if (!fs::exists(d / "idVendor", ec2)) continue;
        p.usb = d.filename().string();
        const char* maker = chip_maker(hex_of(d / "idVendor"));
        p.label = maker ? maker : line_of(d / "product");
        break;
      }
      if (p.label.empty()) p.label = "USB serial";
      if (p.usb.empty()) p.usb = n;
      usb.push_back(std::move(p));
    } else if ((n.rfind("ttyAMA", 0) == 0 || n.rfind("ttyS", 0) == 0) && fs::exists(e.path() / "device", ec2) && line_of(e.path() / "type") != "0") {
      p.label = "Built-in pins, 3.3 V";
      pins.push_back(std::move(p));
    }
  }
  const auto by_path = [](const auto& a, const auto& b) { return a.path < b.path; };
  std::sort(usb.begin(), usb.end(), by_path);
  std::sort(pins.begin(), pins.end(), by_path);
  usb.insert(usb.end(), pins.begin(), pins.end());
  return usb;
}

UsbHint usb_hint(const std::string& sys) {
  UsbHint h;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(sys + "/bus/usb/devices", ec)) {
    const std::string n = e.path().filename().string();
    if (n.find(':') != std::string::npos || n.rfind("usb", 0) == 0) continue;
    h.host_mode = true;
    const char* maker = chip_maker(hex_of(e.path() / "idVendor"));
    if (!maker) continue;
    bool driver = false;
    std::error_code ec2;
    for (const auto& i : fs::directory_iterator(e.path(), ec2)) {
      std::error_code ec3;
      if (i.path().filename().string().rfind(n + ":", 0) == 0 && fs::exists(i.path() / "driver", ec3)) driver = true;
    }
    if (!driver) h.no_driver = maker;
  }
  return h;
}

double text_score(const std::string& s) {
  if (s.empty()) return 0;
  const auto good = std::count_if(s.begin(), s.end(), [](unsigned char c) { return (c >= 32 && c < 127) || c == '\r' || c == '\n' || c == '\t' || c == 27 || c == 8 || c == 7; });
  return static_cast<double>(good) / static_cast<double>(s.size());
}

SerialLink::SerialLink(const Profile& p) : p_(p), baud_(p.baud) { start(); }
SerialLink::~SerialLink() { stop(); }

std::string SerialLink::path() const {
  std::lock_guard<std::mutex> l(path_mutex_);
  return path_;
}

bool SerialLink::configure(int fd, uint32_t baud, std::string& error) {
  termios2 t{};
  if (ioctl(fd, TCGETS2, &t) != 0) return error = "This isn't a serial port", false;
  t.c_iflag = p_.flow == 1 ? IXON | IXOFF : 0;
  t.c_oflag = 0;
  t.c_lflag = 0;
  static const tcflag_t bits[4] = {CS5, CS6, CS7, CS8};
  t.c_cflag = bits[std::clamp(p_.data_bits, 5, 8) - 5] | CREAD | CLOCAL | BOTHER;
  if (p_.stop_bits == 2) t.c_cflag |= CSTOPB;
  if (p_.flow == 2) t.c_cflag |= CRTSCTS;
  if (p_.parity != 'n') t.c_cflag |= PARENB;
  if (p_.parity == 'o' || p_.parity == 'm') t.c_cflag |= PARODD;
  if (p_.parity == 'm' || p_.parity == 's') t.c_cflag |= CMSPAR;
  t.c_ispeed = t.c_ospeed = baud;
  t.c_cc[VMIN] = 1;
  t.c_cc[VTIME] = 0;
  t.c_cc[VSTART] = 17;
  t.c_cc[VSTOP] = 19;
  if (ioctl(fd, TCSETS2, &t) != 0) return error = "The adapter doesn't take these settings: " + strerror_text(errno), false;
  return true;
}

int SerialLink::open_fd(std::string& error) {
  const auto ports = list_serial();
  std::string path = p_.device, usb;
  if (path.empty()) {
    for (const auto& p : ports)
      if (!p.usb.empty() && (usb_.empty() || usb_ == p.usb)) {
        path = p.path;
        break;
      }
    if (path.empty()) return error = "No USB adapter is plugged in", -1;
  } else if (path[0] != '/') {
    path = "/dev/" + path;
  }
  for (const auto& p : ports)
    if (p.path == path) usb = p.usb;
  const int fd = ::open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    error = errno == EACCES  ? "No permission for " + path + ". Over SSH run: sudo usermod -aG dialout $USER, then restart the Zero."
            : errno == EBUSY ? path + " is used by another app"
            : errno == ENOENT || errno == ENXIO || errno == ENODEV ? path + " isn't there"
                             : path + ": " + strerror_text(errno);
    return -1;
  }
  if (!configure(fd, baud_, error)) return ::close(fd), -1;
  ioctl(fd, TIOCEXCL);
  lines_changed_ = true;
  std::lock_guard<std::mutex> l(path_mutex_);
  path_ = path;
  usb_ = usb;
  return fd;
}

bool SerialLink::reopen() {
  if (state() != State::Waiting) return false;
  if (!told_) told_ = true, say("\r\n\x1b[0;33m[The adapter is unplugged. Waiting for it.]\x1b[0m\r\n");
  std::string e;
  fd_ = open_fd(e);
  if (fd_ < 0) return false;
  told_ = false;
  say("\x1b[0;33m[Connected again]\x1b[0m\r\n");
  return true;
}

void SerialLink::on_break() {
  ioctl(fd_, TIOCSBRK);
  usleep(400000);
  ioctl(fd_, TIOCCBRK);
}

void SerialLink::on_idle() {
  if (probe_.exchange(false)) probe();
  if (lines_changed_.exchange(false)) {
    int s = 0;
    if (ioctl(fd_, TIOCMGET, &s) != 0) return;
    s &= ~TIOCM_DTR;
    if (dtr_) s |= TIOCM_DTR;
    if (p_.flow != 2) s = rts_ ? s | TIOCM_RTS : s & ~TIOCM_RTS;
    ioctl(fd_, TIOCMSET, &s);
  }
}

// Presses Enter at each common speed and keeps the one whose answer reads as text.
void SerialLink::probe() {
  say("\r\n\x1b[0;33m[Looking for the speed: pressing Enter at each one]\x1b[0m\r\n");
  uint32_t best = 0;
  size_t most = 0;
  std::string e;
  for (const uint32_t b : {9600u, 115200u, 19200u, 38400u, 57600u, 4800u, 2400u, 1200u, 230400u, 460800u, 921600u}) {
    if (quit_ || !configure(fd_, b, e)) continue;
    usleep(50000);
    ioctl(fd_, TCFLSH, TCIOFLUSH);
    if (::write(fd_, "\r", 1) != 1) continue;
    std::string got;
    char buf[512];
    for (int i = 0; i < 7 && !quit_; ++i) {
      pollfd p{fd_, POLLIN, 0};
      if (poll(&p, 1, 100) <= 0) continue;
      const ssize_t n = ::read(fd_, buf, sizeof buf);
      if (n > 0) got.append(buf, static_cast<size_t>(n));
      else usleep(20000);
    }
    const double score = text_score(got);
    say(std::to_string(b) + (got.empty() ? ": no answer\r\n" : score >= 0.95 && got.size() >= 3 ? ": text\r\n" : ": garbage\r\n"));
    if (score >= 0.95 && got.size() >= 3 && got.size() > most) most = got.size(), best = b;
  }
  if (best) baud_ = best;
  configure(fd_, baud_, e);
  ioctl(fd_, TCFLSH, TCIFLUSH);
  if (best) say("\x1b[1;32m[It is " + std::to_string(best) + "]\x1b[0m\r\n");
  else say("\x1b[1;31m[No speed gave readable text. Is the device on, and is it a console cable?]\x1b[0m\r\n");
  if (best && ::write(fd_, "\r", 1) < 0) {}
}

}  // namespace zutty::net
