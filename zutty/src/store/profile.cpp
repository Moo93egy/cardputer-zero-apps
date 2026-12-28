#include "store/profile.h"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <nlohmann/json.hpp>
#include <sstream>

#include "core/files.h"
#include "core/log.h"
#include "term/fonts.h"
#include "term/screen.h"

namespace zutty {

using nlohmann::json;

int default_port(Kind k) { return k == Kind::Ssh ? 22 : k == Kind::Telnet ? 23 : 0; }

const char* kind_name(Kind k) {
  static const char* const n[] = {"SSH", "Telnet", "Raw", "Serial"};
  return n[static_cast<int>(k)];
}

std::string Profile::line_settings() const {
  return std::to_string(baud) + " " + std::to_string(data_bits) + static_cast<char>(std::toupper(static_cast<unsigned char>(parity))) + std::to_string(stop_bits);
}

std::string Profile::target() const {
  if (kind == Kind::Serial) return (device.empty() ? "USB adapter" : device.substr(device.rfind('/') + 1)) + ", " + line_settings();
  std::string s = kind == Kind::Ssh && !user.empty() ? user + "@" + host : host;
  if (port != default_port(kind)) s += (host.find(':') != std::string::npos ? " port " : ":") + std::to_string(port);
  return s;
}

std::string Profile::title() const { return name.empty() ? target() : name; }

namespace {

// Names go to the ssh command as arguments: no spaces or control characters, and no leading dash.
bool plain_word(const std::string& s) {
  if (s.empty() || s[0] == '-') return false;
  return std::all_of(s.begin(), s.end(), [](unsigned char c) { return c > 32 && c != 127 && !std::strchr("\"'`$;&|<>(){}", c); });
}

}  // namespace

bool parse_tunnel(const std::string& s, std::string& flag, std::string& spec) {
  std::istringstream in(s);
  std::string kind, from, to, more;
  in >> kind >> from >> to >> more;
  if (kind.size() != 1 || !more.empty() || from.empty() || !plain_word(from)) return false;
  const char k = static_cast<char>(std::toupper(static_cast<unsigned char>(kind[0])));
  const std::string port = from.substr(from.rfind(':') == std::string::npos ? 0 : from.rfind(':') + 1);
  if (port.empty() || port.size() > 5 || !std::all_of(port.begin(), port.end(), [](unsigned char c) { return std::isdigit(c); })) return false;
  if (const int n = std::atoi(port.c_str()); n < 1 || n > 65535) return false;
  flag = std::string("-") + k;
  if (k == 'D') return spec = from, to.empty();
  if (k != 'L' && k != 'R') return false;
  const size_t colon = to.rfind(':');
  if (!plain_word(to) || colon == std::string::npos || colon == 0) return false;
  if (const int n = std::atoi(to.c_str() + colon + 1); n < 1 || n > 65535) return false;
  spec = from + ":" + to;
  return true;
}

std::string check(const Profile& p) {
  if (p.kind == Kind::Serial) {
    if (p.baud < 50 || p.baud > 4000000) return "The speed must be between 50 and 4000000";
    return "";
  }
  if (p.host.empty()) return "Type the host name or address";
  if (!plain_word(p.host)) return "The host name has a character that can't be in one";
  if (p.port < 1 || p.port > 65535) return "The port must be between 1 and 65535";
  if (p.kind == Kind::Ssh) {
    if (!p.user.empty() && !plain_word(p.user)) return "The user name has a character that can't be in one";
    if (!p.jump.empty() && !plain_word(p.jump)) return "\"Go through\" must look like user@host or user@host:port";
    std::string a, b;
    for (const auto& t : p.tunnels)
      if (!parse_tunnel(t, a, b)) return "Tunnel \"" + t + "\" isn't right. Example: L 8080 localhost:80";
  }
  return "";
}

namespace {

json as_json(const Profile& p) {
  return {{"name", p.name}, {"kind", kind_name(p.kind)}, {"host", p.host}, {"port", p.port}, {"user", p.user}, {"keepalive", p.keepalive},
          {"key", p.key}, {"jump", p.jump}, {"command", p.command}, {"tunnels", p.tunnels}, {"compress", p.compress}, {"old_devices", p.old_devices},
          {"device", p.device}, {"baud", p.baud}, {"data_bits", p.data_bits}, {"parity", std::string(1, p.parity)}, {"stop_bits", p.stop_bits},
          {"flow", p.flow}, {"font", p.font}, {"fixed_size", p.fixed_size}, {"scheme", p.scheme}, {"charset", p.charset}, {"enter", p.enter},
          {"backspace_h", p.backspace_h}, {"echo", p.echo}, {"line_edit", p.line_edit}, {"lf_cr", p.lf_cr}, {"term", p.term}, {"log", p.log}};
}

Profile of_json(const json& j) {
  Profile p;
  if (!j.is_object()) return p;
  const auto str = [&](const char* k, std::string& v) { if (j.contains(k) && j[k].is_string()) v = j[k].get<std::string>(); };
  const auto num = [&](const char* k, auto& v, long lo, long hi) {
    if (j.contains(k) && j[k].is_number_integer()) v = static_cast<std::decay_t<decltype(v)>>(std::clamp(j[k].get<long>(), lo, hi));
  };
  const auto yes = [&](const char* k, bool& v) { if (j.contains(k) && j[k].is_boolean()) v = j[k].get<bool>(); };
  std::string kind, parity = "n";
  str("kind", kind);
  for (int i = 0; i < 4; ++i)
    if (kind == kind_name(static_cast<Kind>(i))) p.kind = static_cast<Kind>(i);
  str("name", p.name), str("host", p.host), str("user", p.user), str("key", p.key), str("jump", p.jump), str("command", p.command);
  str("device", p.device), str("scheme", p.scheme), str("term", p.term), str("parity", parity);
  if (parity.size() == 1 && std::strchr("noems", parity[0])) p.parity = parity[0];
  num("port", p.port, 0, 65535), num("keepalive", p.keepalive, 0, 3600), num("baud", p.baud, 50, 4000000), num("data_bits", p.data_bits, 5, 8);
  num("stop_bits", p.stop_bits, 1, 2), num("flow", p.flow, 0, 2), num("font", p.font, 0, term::kFontCount - 1), num("charset", p.charset, 0, 2);
  num("enter", p.enter, 0, 2), num("echo", p.echo, 0, 2), num("line_edit", p.line_edit, 0, 2), num("log", p.log, 0, 2);
  yes("compress", p.compress), yes("old_devices", p.old_devices), yes("fixed_size", p.fixed_size), yes("backspace_h", p.backspace_h), yes("lf_cr", p.lf_cr);
  if (j.contains("tunnels") && j["tunnels"].is_array())
    for (const auto& t : j["tunnels"])
      if (t.is_string()) p.tunnels.push_back(t.get<std::string>());
  if (p.term.empty()) p.term = "xterm-256color";
  return p;
}

}  // namespace

std::string to_json(const Profile& p) { return as_json(p).dump(2, ' ', false, json::error_handler_t::replace); }
Profile from_json(const std::string& s) { return of_json(json::parse(s, nullptr, false)); }

void Store::load(const std::string& path) {
  path_ = path;
  usb.kind = Kind::Serial;
  std::string text;
  if (!read_file(path, text, 4 << 20)) return;
  const auto j = json::parse(text, nullptr, false);
  if (!j.is_object()) {
    // Never write over a file that can't be read.
    log::warn("sessions: %s is damaged, kept as .damaged", path.c_str());
    std::rename(path.c_str(), (path + ".damaged").c_str());
    return;
  }
  if (j.contains("sessions") && j["sessions"].is_array())
    for (const auto& s : j["sessions"]) sessions.push_back(of_json(s));
  if (j.contains("usb")) usb = of_json(j["usb"]);
  usb.kind = Kind::Serial;
  if (j.contains("fresh")) fresh = of_json(j["fresh"]);
  sort();
}

Profile* Store::find(const std::string& name) {
  for (auto& s : sessions)
    if (s.name == name) return &s;
  return nullptr;
}

void Store::sort() {
  const auto low = [](std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
  };
  std::stable_sort(sessions.begin(), sessions.end(), [&](const Profile& a, const Profile& b) { return low(a.name) < low(b.name); });
}

std::string Store::save() const {
  json list = json::array();
  for (const auto& s : sessions) list.push_back(as_json(s));
  const json j = {{"sessions", list}, {"usb", as_json(usb)}, {"fresh", as_json(fresh)}};
  return write_file(path_, j.dump(2, ' ', false, json::error_handler_t::replace), true);
}

// ---------- PuTTY ----------

namespace {

std::string to_utf8(const std::string& in) {
  std::string out;
  const auto* b = reinterpret_cast<const unsigned char*>(in.data());
  if (in.size() >= 2 && b[0] == 0xFF && b[1] == 0xFE) {
    for (size_t i = 2; i + 1 < in.size(); i += 2) {
      uint32_t c = static_cast<uint32_t>(b[i] | b[i + 1] << 8);
      if (c >= 0xD800 && c < 0xDC00 && i + 3 < in.size()) {
        c = 0x10000 + ((c - 0xD800) << 10) + (static_cast<uint32_t>(b[i + 2] | b[i + 3] << 8) - 0xDC00);
        i += 2;
      }
      term::append_utf8(out, c);
    }
    return out;
  }
  return in.rfind("\xEF\xBB\xBF", 0) == 0 ? in.substr(3) : in;
}

std::string percent(const std::string& s) {
  std::string o;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && std::isxdigit(static_cast<unsigned char>(s[i + 1])) && std::isxdigit(static_cast<unsigned char>(s[i + 2]))) {
      o += static_cast<char>(std::strtol(s.substr(i + 1, 2).c_str(), nullptr, 16));
      i += 2;
    } else {
      o += s[i];
    }
  }
  return o;
}

using Values = std::map<std::string, std::string>;  // numbers as decimal text

Profile from_putty(const std::string& name, Values v, std::vector<std::string>& notes) {
  Profile p;
  p.name = name;
  const auto num = [&](const char* k, long def) { return v.count(k) ? std::atol(v[k].c_str()) : def; };
  const std::string proto = v["Protocol"];
  p.kind = proto == "telnet" ? Kind::Telnet : proto == "raw" ? Kind::Raw : proto == "serial" ? Kind::Serial : Kind::Ssh;
  if (!proto.empty() && proto != "ssh" && p.kind == Kind::Ssh) {
    notes.push_back(name + ": " + proto + " connections aren't supported, left out");
    p.host.clear();
    return p;
  }
  p.host = v["HostName"];
  p.user = v["UserName"];
  if (const size_t at = p.host.rfind('@'); at != std::string::npos) p.user = p.host.substr(0, at), p.host = p.host.substr(at + 1);
  p.port = static_cast<int>(num("PortNumber", default_port(p.kind)));
  p.keepalive = static_cast<int>(std::clamp(num("PingInterval", 0) * 60 + num("PingIntervalSecs", 0), 0L, 3600L));
  p.compress = num("Compression", 0) != 0;
  p.command = v["RemoteCommand"];
  p.backspace_h = num("BackspaceIsDelete", 1) == 0;
  p.lf_cr = num("LFImpliesCR", 0) != 0;
  // PuTTY: 0 on, 1 off, 2 auto.
  static const int force[3] = {1, 2, 0};
  p.echo = force[std::clamp(num("LocalEcho", 2), 0L, 2L)];
  p.line_edit = force[std::clamp(num("LocalEdit", 2), 0L, 2L)];
  p.log = num("LogType", 0) == 1 ? 1 : num("LogType", 0) >= 2 ? 2 : 0;
  if (!v["TerminalType"].empty() && v["TerminalType"] != "xterm") p.term = v["TerminalType"];
  const std::string cs = v["LineCodePage"];
  if (cs.find("8859-1") != std::string::npos || cs.find("1252") != std::string::npos) p.charset = 1;
  if (cs.find("437") != std::string::npos) p.charset = 2;
  p.baud = static_cast<uint32_t>(std::clamp(num("SerialSpeed", 9600), 50L, 4000000L));
  p.data_bits = static_cast<int>(std::clamp(num("SerialDataBits", 8), 5L, 8L));
  p.stop_bits = num("SerialStopHalfbits", 2) > 2 ? 2 : 1;
  p.parity = "noems"[std::clamp(num("SerialParity", 0), 0L, 4L)];
  p.flow = static_cast<int>(num("SerialFlowControl", 1));
  if (p.flow > 2) p.flow = 0, notes.push_back(name + ": DSR/DTR flow control isn't supported, set to none");
  if (p.kind == Kind::Ssh && !v["PublicKeyFile"].empty()) notes.push_back(name + ": choose its key again (" + v["PublicKeyFile"].substr(v["PublicKeyFile"].find_last_of("\\/") + 1) + ")");
  if (num("ProxyMethod", 0) != 0) notes.push_back(name + ": its proxy (" + v["ProxyHost"] + ") was not taken over");
  std::istringstream f(v["PortForwardings"]);
  std::string t;
  while (std::getline(f, t, ',')) {
    if (!t.empty() && (t[0] == '4' || t[0] == '6')) t.erase(0, 1);
    if (t.size() < 2) continue;
    const size_t eq = t.find('=');
    const std::string from = t.substr(1, eq == std::string::npos ? eq : eq - 1), to = eq == std::string::npos ? "" : t.substr(eq + 1);
    const std::string line = std::string(1, t[0]) + " " + from + (t[0] == 'D' || to.empty() ? "" : " " + to);
    std::string a, b;
    if (parse_tunnel(line, a, b)) p.tunnels.push_back(line);
    else notes.push_back(name + ": tunnel " + t + " left out");
  }
  return p;
}

}  // namespace

std::vector<Profile> import_putty(const std::string& file, std::vector<std::string>& notes) {
  std::vector<Profile> out;
  std::istringstream in(to_utf8(file));
  std::string line, name;
  Values v;
  const auto flush = [&] {
    if (!name.empty() && name != "Default Settings") {
      Profile p = from_putty(name, v, notes);
      if (p.kind == Kind::Serial || !p.host.empty()) {
        if (const std::string e = check(p); e.empty()) out.push_back(std::move(p));
        else notes.push_back(name + ": " + e);
      }
    }
    name.clear();
    v.clear();
  };
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) continue;
    if (line[0] == '[') {
      flush();
      static const std::string root = "\\PuTTY\\Sessions\\";
      const size_t at = line.find(root);
      if (at != std::string::npos && line.back() == ']') name = percent(line.substr(at + root.size(), line.size() - at - root.size() - 1));
      continue;
    }
    if (name.empty() || line[0] != '"') continue;
    const size_t q = line.find("\"=");
    if (q == std::string::npos) continue;
    const std::string key = line.substr(1, q - 1);
    std::string val = line.substr(q + 2);
    if (val.rfind("dword:", 0) == 0) {
      v[key] = std::to_string(std::strtoul(val.c_str() + 6, nullptr, 16));
    } else if (val.size() >= 2 && val[0] == '"' && val.back() == '"') {
      std::string s;
      for (size_t i = 1; i + 1 < val.size(); ++i) {
        if (val[i] == '\\' && i + 2 < val.size()) ++i;
        s += val[i];
      }
      v[key] = s;
    }
  }
  flush();
  return out;
}

}  // namespace zutty
