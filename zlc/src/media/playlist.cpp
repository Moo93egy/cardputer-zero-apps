#include "media/playlist.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <map>
#include <nlohmann/json.hpp>
#include <sstream>

#include "media/files.h"

namespace zlc::media {
namespace {

std::string trim(const std::string& s) {
  const size_t a = s.find_first_not_of(" \t\r\n");
  if (a == std::string::npos) return {};
  return s.substr(a, s.find_last_not_of(" \t\r\n") - a + 1);
}

bool starts(const std::string& s, const char* with) { return s.compare(0, std::strlen(with), with) == 0; }

// The value of key="..." in an #EXTINF line.
std::string attribute(const std::string& line, const std::string& key) {
  const std::string want = key + "=\"";
  size_t at = line.find(want);
  while (at != std::string::npos && at > 0 && line[at - 1] != ' ' && line[at - 1] != ',') at = line.find(want, at + 1);
  if (at == std::string::npos) return {};
  at += want.size();
  const size_t end = line.find('"', at);
  return end == std::string::npos ? std::string() : trim(line.substr(at, end - at));
}

// The title comes after the first comma that is not inside quotes.
size_t title_start(const std::string& line) {
  bool quoted = false;
  for (size_t i = 0; i < line.size(); ++i) {
    if (line[i] == '"') quoted = !quoted;
    if (line[i] == ',' && !quoted) return i + 1;
  }
  // A quote that never closes.
  const size_t last = line.rfind(',');
  return last == std::string::npos ? line.size() : last + 1;
}

int hex(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

std::string percent_decode(const std::string& s) {
  std::string out;
  for (size_t i = 0; i < s.size(); ++i) {
    if (s[i] == '%' && i + 2 < s.size() && hex(s[i + 1]) >= 0 && hex(s[i + 2]) >= 0) {
      out += static_cast<char>(hex(s[i + 1]) * 16 + hex(s[i + 2]));
      i += 2;
    } else {
      out += s[i];
    }
  }
  return out;
}

std::string xml_text(std::string s) {
  static const std::pair<const char*, const char*> kNames[] = {
      {"&lt;", "<"}, {"&gt;", ">"}, {"&quot;", "\""}, {"&apos;", "'"}, {"&#39;", "'"}, {"&amp;", "&"}};
  for (const auto& [from, to] : kNames) {
    for (size_t p = 0; (p = s.find(from, p)) != std::string::npos; p += std::strlen(to)) s.replace(p, std::strlen(from), to);
  }
  return trim(s);
}

std::string xml_value(const std::string& block, const std::string& tag) {
  const size_t a = block.find("<" + tag + ">");
  if (a == std::string::npos) return {};
  const size_t from = a + tag.size() + 2;
  const size_t b = block.find("</" + tag + ">", from);
  return b == std::string::npos ? std::string() : xml_text(block.substr(from, b - from));
}

Item entry(const std::string& base, const std::string& address, const std::string& title, double seconds) {
  Item it = item_of(resolve(base, address));
  if (!title.empty()) it.title = title;
  if (seconds > 0) it.duration_s = seconds;
  return it;
}

bool allowed(const std::string& base, const std::string& address) {
  const std::string full = resolve(base, address);
  return full[0] == '/' ? !has_scheme(base) : is_network(full);
}

std::vector<Item> parse_xspf(const std::string& text, const std::string& base) {
  std::vector<Item> out;
  size_t p = 0;
  while ((p = text.find("<track>", p)) != std::string::npos) {
    const size_t end = text.find("</track>", p);
    const std::string block = text.substr(p, end == std::string::npos ? end : end - p);
    const std::string where = xml_value(block, "location");
    std::string title = xml_value(block, "title");
    const std::string who = xml_value(block, "creator");
    if (!who.empty() && !title.empty()) title = who + " - " + title;
    if (!where.empty() && allowed(base, where)) out.push_back(entry(base, where, title, std::atof(xml_value(block, "duration").c_str()) / 1000));
    if (end == std::string::npos) break;
    p = end;
  }
  return out;
}

std::vector<Item> parse_pls(const std::string& text, const std::string& base) {
  std::map<int, std::pair<std::string, std::string>> all;
  std::istringstream in(text);
  std::string l;
  while (std::getline(in, l)) {
    l = trim(l);
    const size_t eq = l.find('=');
    if (eq == std::string::npos) continue;
    if (starts(l, "File")) all[std::atoi(l.c_str() + 4)].first = l.substr(eq + 1);
    if (starts(l, "Title")) all[std::atoi(l.c_str() + 5)].second = l.substr(eq + 1);
  }
  std::vector<Item> out;
  for (const auto& [n, e] : all) {
    if (!e.first.empty() && allowed(base, e.first)) out.push_back(entry(base, e.first, e.second, 0));
  }
  return out;
}

}  // namespace

std::string resolve(const std::string& base, const std::string& entry) {
  if (starts(entry, "file://")) {
    const std::string rest = entry.substr(7);
    const size_t slash = rest.find('/');
    return slash == std::string::npos ? rest : percent_decode(rest.substr(slash));
  }
  if (has_scheme(entry) || entry.empty()) return entry;
  if (!has_scheme(base)) {
    std::string e = entry;
    if (e[0] != '/') std::replace(e.begin(), e.end(), '\\', '/');  // written on Windows
    return e[0] == '/' ? e : base + "/" + e;
  }
  const size_t host = base.find("://") + 3;
  if (starts(entry, "//")) return base.substr(0, host - 2) + entry;
  const size_t path = base.find('/', host);
  if (entry[0] == '/') return base.substr(0, path) + entry;
  if (path == std::string::npos) return base + "/" + entry;
  const std::string plain = base.substr(0, base.find_first_of("?#", path));
  return plain.substr(0, plain.rfind('/') + 1) + entry;
}

M3uReader::M3uReader(std::string base, size_t limit) : base_(std::move(base)), limit_(limit) {}

void M3uReader::line(std::string text) {
  if (first_) {
    if (starts(text, "\xEF\xBB\xBF")) text.erase(0, 3);
    first_ = false;
  }
  text = trim(text);
  if (text.empty()) return;
  if (text[0] == '#') {
    if (starts(text, "#EXTINF:")) {
      const size_t at = title_start(text);
      next_.title = trim(text.substr(at));
      const std::string head = text.substr(0, at);
      next_.duration_s = std::max(0.0, std::atof(text.c_str() + 8));
      next_.group = attribute(head, "group-title");
      next_.logo = attribute(head, "tvg-logo");
      if (next_.title.empty()) next_.title = attribute(head, "tvg-name");
      if (const std::string ua = attribute(head, "user-agent"); !ua.empty()) next_.user_agent = ua;
      if (const std::string r = attribute(head, "referrer"); !r.empty()) next_.referrer = r;
    } else if (starts(text, "#EXTGRP:")) {
      next_.group = trim(text.substr(8));
    } else if (starts(text, "#EXTVLCOPT:")) {
      const std::string o = text.substr(11);
      if (starts(o, "http-user-agent=")) next_.user_agent = o.substr(16);
      if (starts(o, "http-referrer=")) next_.referrer = o.substr(14);
    } else if (starts(text, "#EXT-X-TARGETDURATION") || starts(text, "#EXT-X-STREAM-INF")) {
      hls_ = true;
    }
    return;
  }
  Item it = item_of(resolve(base_, text));
  // A list from the internet may name addresses on the network, not files here; and no list may name mpv's inner sources.
  if (it.local() ? has_scheme(base_) : !is_network(it.url)) {
    next_ = {};
    return;
  }
  if (!next_.title.empty()) it.title = next_.title;
  it.group = next_.group;
  it.logo = next_.logo;
  it.user_agent = next_.user_agent;
  it.referrer = next_.referrer;
  it.duration_s = next_.duration_s;
  if (it.kind == Kind::Other) it.kind = has_scheme(it.url) ? Kind::Stream : Kind::Video;
  // The address of a channel often ends in .m3u8, which is a playlist only as a file.
  if (it.kind == Kind::Playlist && (has_scheme(it.url) || !next_.title.empty())) it.kind = Kind::Stream;
  items_.push_back(std::move(it));
  next_ = {};
}

bool M3uReader::feed(const char* data, size_t size) {
  rest_.append(data, size);
  size_t from = 0;
  for (size_t nl; (nl = rest_.find('\n', from)) != std::string::npos; from = nl + 1) {
    line(rest_.substr(from, nl - from));
    if (items_.size() >= limit_ || hls_) return false;
  }
  rest_.erase(0, from);
  return rest_.size() < 256 * 1024;  // no line is that long: not a playlist
}

std::vector<Item> M3uReader::finish() {
  if (rest_.size() < 256 * 1024 && items_.size() < limit_) line(rest_);
  rest_.clear();
  return std::move(items_);
}

std::vector<Item> parse_playlist(const std::string& text, const std::string& base, bool* hls) {
  if (hls) *hls = false;
  const std::string head = trim(text.substr(0, 2048));
  if (starts(head, "[playlist]") || starts(head, "[Playlist]")) return parse_pls(text, base);
  if (head.find("<playlist") != std::string::npos) return parse_xspf(text, base);
  M3uReader r(base);
  r.feed(text.data(), text.size());
  if (hls) *hls = r.is_hls();
  return r.finish();
}

std::vector<Item> read_playlist_file(const std::string& path, std::string& error) {
  std::ifstream in(path, std::ios::binary);
  if (!in) {
    error = "Cannot open the playlist";
    return {};
  }
  std::string text;
  char buf[65536];
  while (text.size() < 48u * 1024 * 1024 && (in.read(buf, sizeof(buf)) || in.gcount() > 0)) text.append(buf, static_cast<size_t>(in.gcount()));
  bool hls = false;
  auto items = parse_playlist(text, parent(path), &hls);
  if (hls) {
    Item it = item_of(path);
    it.kind = Kind::Video;
    return {it};
  }
  if (items.empty()) error = "Nothing to play in this playlist";
  return items;
}

std::string write_m3u(const std::vector<Item>& items) {
  std::string out = "#EXTM3U\n";
  auto clean = [](std::string s, bool quoted) {
    for (char& c : s) {
      if (c == '\n' || c == '\r') c = ' ';
      if (quoted && c == '"') c = '\'';
    }
    return s;
  };
  for (const Item& it : items) {
    out += "#EXTINF:" + std::to_string(it.duration_s > 0 ? static_cast<int>(it.duration_s) : -1);
    if (!it.logo.empty()) out += " tvg-logo=\"" + clean(it.logo, true) + "\"";
    if (!it.group.empty()) out += " group-title=\"" + clean(it.group, true) + "\"";
    out += "," + clean(it.title, false) + "\n";
    if (!it.user_agent.empty()) out += "#EXTVLCOPT:http-user-agent=" + clean(it.user_agent, false) + "\n";
    if (!it.referrer.empty()) out += "#EXTVLCOPT:http-referrer=" + clean(it.referrer, false) + "\n";
    out += clean(it.url, false) + "\n";
  }
  return out;
}

std::vector<Country> parse_countries(const std::string& text) {
  std::vector<Country> out;
  const auto j = nlohmann::json::parse(text, nullptr, false);
  if (!j.is_array()) return out;
  for (const auto& c : j) {
    if (!c.is_object()) continue;
    const auto name = c.find("name"), code = c.find("code");
    if (name == c.end() || code == c.end() || !name->is_string() || !code->is_string()) continue;
    Country n{code->get<std::string>(), name->get<std::string>()};
    // The code becomes part of an address.
    if (n.code.size() != 2 || !std::isalpha(static_cast<unsigned char>(n.code[0])) || !std::isalpha(static_cast<unsigned char>(n.code[1]))) continue;
    for (char& ch : n.code) ch = static_cast<char>(std::tolower(static_cast<unsigned char>(ch)));
    out.push_back(std::move(n));
  }
  std::sort(out.begin(), out.end(), [](const Country& a, const Country& b) { return natural_less(a.name, b.name); });
  return out;
}

}  // namespace zlc::media
