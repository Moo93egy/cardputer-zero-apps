#include "modbus/serial.h"

#include <fcntl.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#include <algorithm>
#include <cerrno>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace fieldrack::modbus {

std::vector<SerialPort> list_serial() {
  std::vector<SerialPort> out;
  std::error_code ec;
  for (const auto& e : fs::directory_iterator("/dev", ec)) {
    const std::string n = e.path().filename().string();
    if (n.rfind("ttyUSB", 0) != 0 && n.rfind("ttyACM", 0) != 0) continue;
    SerialPort p{e.path().string(), "USB serial adapter"};
    // The USB device's product name is a few levels up from the tty in sysfs.
    std::error_code ec2;
    fs::path d = fs::canonical("/sys/class/tty/" + n + "/device", ec2);
    for (int i = 0; !ec2 && i < 4 && d.has_parent_path(); ++i, d = d.parent_path()) {
      std::ifstream f(d / "product");
      std::string name;
      if (f && std::getline(f, name) && !name.empty()) {
        p.label = name;
        break;
      }
    }
    out.push_back(p);
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
  return out;
}

int frame_gap_us(int baud) {
  // Above 19200 baud the serial line guide fixes the pause at 1.75 ms.
  return baud > 19200 ? 1750 : static_cast<int>(3.5 * 11 * 1e6 / std::max(baud, 300));
}

int open_serial(const sim::Profile& p, std::string& path, std::string& error) {
  path = p.serial;
  if (path.empty()) {
    const auto ports = list_serial();
    if (ports.empty()) return error = "No USB to RS-485 adapter found", -1;
    path = ports.front().path;
  }
  static const struct { int baud; speed_t s; } speeds[] = {{1200, B1200}, {2400, B2400}, {4800, B4800}, {9600, B9600}, {19200, B19200},
                                                         {38400, B38400}, {57600, B57600}, {115200, B115200}, {230400, B230400}};
  speed_t speed = 0;
  for (const auto& s : speeds) if (s.baud == p.baud) speed = s.s;
  if (!speed) return error = "Unsupported baud rate", -1;
  const int fd = open(path.c_str(), O_RDWR | O_NOCTTY | O_NONBLOCK | O_CLOEXEC);
  if (fd < 0) {
    error = errno == EACCES ? "No permission for " + path + ": add your user to the dialout group" : path + ": " + strerror(errno);
    return -1;
  }
  termios t{};
  if (tcgetattr(fd, &t) != 0) {
    error = path + " isn't a serial port";
    close(fd);
    return -1;
  }
  cfmakeraw(&t);
  t.c_cflag |= CLOCAL | CREAD;
  t.c_cflag &= ~static_cast<tcflag_t>(CRTSCTS | CSTOPB | PARENB | PARODD);
  if (p.stop_bits == 2) t.c_cflag |= CSTOPB;
  if (p.parity != 'N') t.c_cflag |= PARENB;
  if (p.parity == 'O') t.c_cflag |= PARODD;
  t.c_cc[VMIN] = 0;
  t.c_cc[VTIME] = 0;
  cfsetispeed(&t, speed);
  cfsetospeed(&t, speed);
  if (tcsetattr(fd, TCSANOW, &t) != 0) {
    error = path + ": " + strerror(errno);
    close(fd);
    return -1;
  }
  ioctl(fd, TIOCEXCL);
  tcflush(fd, TCIOFLUSH);
  return fd;
}

}  // namespace fieldrack::modbus
