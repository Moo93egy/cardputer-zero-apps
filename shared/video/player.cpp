#include "video/player.h"

#include <unistd.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>

namespace APP_NAMESPACE::player {

bool find_connected_hdmi(HdmiConnector& out, const std::string& drm_dir) {
  namespace fs = std::filesystem;
  std::string dir = drm_dir;
  if (dir.empty()) {
    const char* e = APP_GETENV("DRM_DIR");
    dir = e && *e ? e : "/sys/class/drm";
  }
  auto first_line = [](const fs::path& p) {
    std::ifstream in(p);
    std::string line;
    std::getline(in, line);
    while (!line.empty() && (line.back() == '\n' || line.back() == '\r' || line.back() == ' ')) line.pop_back();
    return line;
  };
  std::error_code ec;
  for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();  // "card0-HDMI-A-1"
    const size_t dash = name.find('-');
    if (name.rfind("card", 0) != 0 || dash == std::string::npos) continue;
    const std::string connector = name.substr(dash + 1);
    if (connector.rfind("HDMI-A-", 0) != 0) continue;
    if (first_line(it->path() / "status") != "connected") continue;
    out.device = "/dev/dri/" + name.substr(0, dash);
    out.connector = connector;
    out.best_mode = first_line(it->path() / "modes");
    return true;
  }
  return false;
}

std::string DesktopSession::describe() const {
  if (!wayland_display.empty()) return "Wayland " + wayland_display;
  if (!x11_display.empty()) return "X11 " + x11_display;
  return "none";
}

bool find_desktop_session(DesktopSession& out) {
  namespace fs = std::filesystem;
  out = DesktopSession{};
  std::error_code ec;
  std::string runtime;
  if (const char* e = APP_GETENV("RUNTIME_DIR"); e && *e) runtime = e;
  else if (const char* x = std::getenv("XDG_RUNTIME_DIR"); x && *x) runtime = x;
  else runtime = "/run/user/" + std::to_string(getuid());
  out.runtime_dir = runtime;
  // Wayland: a socket "wayland-N" in the runtime folder (the Pi desktop runs labwc or wayfire).
  // There can be more than one (a second compositor or a stale one): all are kept, lowest first.
  std::vector<std::string> sockets;
  for (fs::directory_iterator it(runtime, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.rfind("wayland-", 0) != 0 || name.size() > 20) continue;
    if (name.find('.') != std::string::npos) continue;  // wayland-0.lock
    std::error_code e2;
    if (!fs::is_socket(it->status(e2))) continue;
    if (access(it->path().c_str(), R_OK | W_OK) != 0) continue;
    sockets.push_back(name);
  }
  std::sort(sockets.begin(), sockets.end());
  out.wayland_displays = sockets;
  if (!sockets.empty()) out.wayland_display = sockets.front();
  // X11 (also XWayland next to a Wayland desktop, as a fallback): /tmp/.X11-unix/XN that this user
  // may connect to (the login screen's own display belongs to another user).
  const char* xdir_env = APP_GETENV("X11_DIR");
  const std::string xdir = xdir_env && *xdir_env ? xdir_env : "/tmp/.X11-unix";
  std::vector<int> displays;
  for (fs::directory_iterator it(xdir, ec), end; !ec && it != end; it.increment(ec)) {
    const std::string name = it->path().filename().string();
    if (name.size() < 2 || name[0] != 'X' || name.find_first_not_of("0123456789", 1) != std::string::npos) continue;
    if (access(it->path().c_str(), R_OK | W_OK) != 0) continue;
    displays.push_back(std::atoi(name.c_str() + 1));
  }
  std::sort(displays.begin(), displays.end());
  for (int n : displays) out.x11_displays.push_back(":" + std::to_string(n));
  if (!displays.empty()) {
    out.x11_display = out.x11_displays.front();
    const char* home = std::getenv("HOME");
    const std::string xa = home ? std::string(home) + "/.Xauthority" : "";
    if (const char* e = std::getenv("XAUTHORITY"); e && *e) out.xauthority = e;
    else if (!xa.empty() && fs::exists(xa, ec)) out.xauthority = xa;
  }
  return out.valid();
}

std::string choose_audio_device(const std::vector<AudioDevice>& devices, bool monitor) {
  // The desktop's sound server first, as it may hold the sound card; then ALSA, where "default" converts the
  // sound to what the monitor takes.
  static const char* const kOrder[] = {"pipewire/", "pulse/", "alsa/default:", "alsa/sysdefault:", "alsa/hdmi:", "alsa/"};
  for (const char* prefix : kOrder) {
    // The Cardputer's speaker is only picked from the sound server: ALSA lists many names that are no speaker.
    if (!monitor && std::strncmp(prefix, "alsa/", 5) == 0) break;
    for (const AudioDevice& d : devices) {
      if (d.name.rfind(prefix, 0) != 0) continue;
      std::string all = d.name + " " + d.description;
      for (auto& c : all) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
      if ((all.find("hdmi") != std::string::npos) == monitor) return d.name;
    }
  }
  return "";
}

std::string audio_outputs_for(const std::string& device) {
  std::string out = device.substr(0, device.find('/'));
  for (const char* other : {"pipewire", "pulse", "alsa"})
    if (device.rfind(std::string(other) + "/", 0) != 0) out += std::string(out.empty() ? "" : ",") + other;
  return out + ",";
}

int decoder_pictures(int w, int h) {
  constexpr long kBudget = 20L << 20;
  if (w <= 0 || h <= 0) return 0;
  const long one = static_cast<long>((w + 31) / 32 * 32) * ((h + 15) / 16 * 16) * 4;
  const long n = std::min(8L, kBudget / one);
  return n < 4 ? 0 : static_cast<int>(n);
}

std::string crop_size(const std::string& shape, int w, int h, double pixel_aspect) {
  double a = 0, b = 1;  // "16/9" or "2.35"
  if (std::sscanf(shape.c_str(), "%lf/%lf", &a, &b) < 1 || a <= 0 || b <= 0 || w <= 0 || h <= 0) return "";
  const double want = a / b / (pixel_aspect > 0 ? pixel_aspect : 1);
  const int cw = std::min(w, static_cast<int>(std::lround(h * want)) / 2 * 2), ch = std::min(h, static_cast<int>(std::lround(w / want)) / 2 * 2);
  return std::to_string(cw) + "x" + std::to_string(ch);
}

}  // namespace APP_NAMESPACE::player
