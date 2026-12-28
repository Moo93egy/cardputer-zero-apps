#include "esp/usb.h"

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace esp32flasher::esp {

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
    case 0x10C4: return "CP210x USB serial";
    case 0x1A86: return "CH340 USB serial";
    case 0x0403: return "FTDI USB serial";
    case 0x067B: return "PL2303 USB serial";
    default: return nullptr;
  }
}

}  // namespace

std::vector<UsbPort> list_ports(const std::string& sys, const std::string& dev) {
  std::vector<UsbPort> out;
  if (const char* env = std::getenv("ESP32FLASHER_PORTS")) {
    std::stringstream ss(env);
    std::string item;
    while (std::getline(ss, item, ',')) {
      if (item.empty()) continue;
      UsbPort p;
      const size_t eq = item.find('=');
      p.path = item.substr(0, eq);
      p.label = eq == std::string::npos ? "Test port" : item.substr(eq + 1);
      std::error_code ec;
      if (fs::exists(p.path, ec)) out.push_back(p);
    }
    return out;
  }
  std::error_code ec;
  for (const auto& e : fs::directory_iterator(sys + "/class/tty", ec)) {
    const std::string n = e.path().filename().string();
    if (n.rfind("ttyUSB", 0) != 0 && n.rfind("ttyACM", 0) != 0) continue;
    UsbPort p;
    p.path = dev + "/" + n;
    std::error_code ec2;
    fs::path d = fs::canonical(e.path() / "device", ec2);
    for (int i = 0; !ec2 && i < 5 && d.has_relative_path(); ++i, d = d.parent_path()) {
      if (!fs::exists(d / "idVendor", ec2)) continue;
      p.usb = d.filename().string();
      p.vid = hex_of(d / "idVendor");
      p.pid = hex_of(d / "idProduct");
      p.label = line_of(d / "product");
      break;
    }
    const char* maker = chip_maker(p.vid);
    if (p.vid == 0x303A && p.pid == 0x1001) {
      p.kind = UsbPort::Kind::Jtag;
      p.label = "ESP32 with built-in USB";
    } else if (p.vid == 0x303A || (n.rfind("ttyACM", 0) == 0 && !maker)) {
      p.kind = p.vid == 0x303A ? UsbPort::Kind::Native : UsbPort::Kind::Other;
      if (p.label.empty()) p.label = "USB device";
    } else if (maker) {
      p.label = maker;
    } else if (p.label.empty()) {
      p.label = "USB serial adapter";
    }
    out.push_back(std::move(p));
  }
  std::sort(out.begin(), out.end(), [](const auto& a, const auto& b) { return a.path < b.path; });
  return out;
}

bool find_again(const UsbPort& old, UsbPort& now) {
  for (const auto& p : list_ports())
    if (p.id() == old.id()) return now = p, true;
  return false;
}

UsbHint usb_hint(const std::string& sys) {
  UsbHint h;
  std::error_code ec;
  bool any_device = false;
  for (const auto& e : fs::directory_iterator(sys + "/bus/usb/devices", ec)) {
    const std::string n = e.path().filename().string();
    if (n.find(':') != std::string::npos || n.rfind("usb", 0) == 0) continue;
    any_device = true;
    const char* maker = chip_maker(hex_of(e.path() / "idVendor"));
    if (!maker) continue;
    bool has_tty = false;
    std::error_code ec2;
    for (const auto& i : fs::directory_iterator(e.path(), ec2)) {
      if (i.path().filename().string().rfind(n + ":", 0) != 0) continue;
      std::error_code ec3;
      if (fs::exists(i.path() / "driver", ec3)) has_tty = true;
    }
    if (!has_tty) h.no_driver = maker;
  }
  h.host_mode = any_device;
  return h;
}

}  // namespace esp32flasher::esp
