#include "media/files.h"

#include <dirent.h>
#include <sys/stat.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <set>

namespace zlc::media {
namespace {

std::string lower(std::string s) {
  for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return s;
}

const std::map<std::string, Kind>& endings() {
  static const std::map<std::string, Kind> all = [] {
    std::map<std::string, Kind> m;
    const auto add = [&m](Kind k, std::initializer_list<const char*> list) {
      for (const char* e : list) m[e] = k;
    };
    add(Kind::Video, {"mkv", "mp4", "m4v", "avi", "mov", "webm", "mpg", "mpeg", "mpe", "m2v", "ts", "m2ts", "mts", "wmv", "asf",
                      "flv", "f4v", "vob", "ogv", "ogm", "3gp", "3g2", "divx", "rm", "rmvb", "mxf", "nut", "dv", "gif", "y4m",
                      "h264", "264", "h265", "265", "hevc", "av1", "ivf", "trp", "tp", "evo", "amv", "wtv"});
    add(Kind::Audio, {"mp3", "flac", "ogg", "oga", "opus", "m4a", "m4b", "aac", "wav", "wma", "ape", "wv", "mka", "aiff", "aif",
                      "alac", "ac3", "eac3", "dts", "mp2", "mpc", "tta", "tak", "amr", "au", "caf", "dsf", "dff", "spx", "mod",
                      "xm", "it", "s3m", "ra", "weba"});
    add(Kind::Playlist, {"m3u", "m3u8", "pls", "xspf"});
    add(Kind::Subtitle, {"srt", "ass", "ssa", "sub", "vtt", "sup", "smi", "lrc", "idx"});
    return m;
  }();
  return all;
}

int compare_natural(const std::string& a, const std::string& b) {
  size_t i = 0, j = 0;
  while (i < a.size() && j < b.size()) {
    const auto x = static_cast<unsigned char>(a[i]), y = static_cast<unsigned char>(b[j]);
    if (std::isdigit(x) && std::isdigit(y)) {
      while (i < a.size() && a[i] == '0') ++i;
      while (j < b.size() && b[j] == '0') ++j;
      size_t m = i, n = j;
      while (m < a.size() && std::isdigit(static_cast<unsigned char>(a[m]))) ++m;
      while (n < b.size() && std::isdigit(static_cast<unsigned char>(b[n]))) ++n;
      if (m - i != n - j) return m - i < n - j ? -1 : 1;  // more digits: a bigger number
      const int c = a.compare(i, m - i, b, j, n - j);
      if (c) return c;
      i = m, j = n;
      continue;
    }
    const int p = std::tolower(x), q = std::tolower(y);
    if (p != q) return p - q;
    ++i, ++j;
  }
  return static_cast<int>(a.size() - i) - static_cast<int>(b.size() - j);
}

}  // namespace

bool has_scheme(const std::string& url) {
  const size_t p = url.find("://");
  if (p == std::string::npos || p == 0) return false;
  return std::all_of(url.begin(), url.begin() + static_cast<long>(p),
                     [](unsigned char c) { return std::isalnum(c) || c == '+' || c == '-' || c == '.'; });
}

bool is_network(const std::string& url) {
  static const std::set<std::string> kNet = {"http", "https", "rtsp", "rtsps", "rtmp", "rtmps", "rtmpe", "rtmpt", "rtp", "udp", "tcp",
                                             "srt", "mms", "mmsh", "mmst", "ftp", "ftps", "sftp", "smb", "hls"};
  const size_t p = url.find("://");
  return p != std::string::npos && kNet.count(lower(url.substr(0, p))) > 0;
}

std::string base_name(const std::string& path) {
  size_t end = path.size();
  while (end > 1 && path[end - 1] == '/') --end;
  const size_t s = path.rfind('/', end - 1);
  return s == std::string::npos ? path.substr(0, end) : path.substr(s + 1, end - s - 1);
}

std::string parent(const std::string& path) {
  size_t end = path.size();
  while (end > 1 && path[end - 1] == '/') --end;
  const size_t s = path.rfind('/', end - 1);
  return s == std::string::npos || s == 0 ? "/" : path.substr(0, s);
}

std::string extension(const std::string& path) {
  const std::string n = base_name(path);
  const size_t d = n.rfind('.');
  return d == std::string::npos || d == 0 || n.size() - d > 8 ? std::string() : lower(n.substr(d + 1));
}

std::string stem(const std::string& path) {
  const std::string n = base_name(path);
  const std::string e = extension(path);
  return e.empty() ? n : n.substr(0, n.size() - e.size() - 1);
}

Kind kind_of(const std::string& path) {
  const auto it = endings().find(extension(path));
  return it == endings().end() ? Kind::Other : it->second;
}

bool natural_less(const std::string& a, const std::string& b) {
  const int c = compare_natural(a, b);
  return c ? c < 0 : a < b;
}

Item item_of(const std::string& where) {
  Item it;
  it.url = where;
  if (has_scheme(where)) {
    const std::string path = where.substr(0, where.find_first_of("?#"));
    it.kind = kind_of(path);
    // A playlist only when it says so: "/list.m3u". Anything else from the network is played as it is.
    const std::string e = extension(path);
    if (it.kind == Kind::Playlist && e == "m3u8") it.kind = Kind::Stream;
    if (it.kind == Kind::Other || it.kind == Kind::Subtitle || e == "ts") it.kind = Kind::Stream;
    const std::string rest = where.substr(where.find("://") + 3);
    const std::string host = rest.substr(0, rest.find_first_of("/?#"));
    it.title = it.kind == Kind::Stream ? host.substr(host.rfind('@') + 1) : stem(path);
    if (it.title.empty()) it.title = where;
    return it;
  }
  it.kind = kind_of(where);
  it.title = it.kind == Kind::Other ? base_name(where) : stem(where);
  return it;
}

void sort_items(std::vector<Item>& items, Sort order) {
  std::sort(items.begin(), items.end(), [order](const Item& a, const Item& b) {
    if ((a.kind == Kind::Folder) != (b.kind == Kind::Folder)) return a.kind == Kind::Folder;
    if (order == Sort::Newest && a.mtime != b.mtime) return a.mtime > b.mtime;
    if (order == Sort::Biggest && a.size != b.size) return a.size > b.size;
    const int c = compare_natural(a.title, b.title);
    return c ? c < 0 : a.url < b.url;
  });
}

std::vector<Item> list_folder(const std::string& dir, std::string& error, bool subtitles) {
  std::vector<Item> out;
  DIR* d = opendir(dir.c_str());
  if (!d) {
    error = std::strerror(errno);
    return out;
  }
  const std::string base = dir == "/" ? "" : dir;
  errno = 0;
  while (const dirent* e = readdir(d)) {
    const std::string name = e->d_name;
    if (name[0] == '.' || name == "System Volume Information" || name == "$RECYCLE.BIN" || name == "lost+found") continue;
    const std::string path = base + "/" + name;
    // Looking at a file takes long in a big folder of a USB stick, so not at those that are of no use here.
    if (e->d_type == DT_REG && kind_of(name) == Kind::Other) continue;
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) continue;
    Item it;
    if (S_ISDIR(st.st_mode)) {
      it.kind = Kind::Folder;
      it.url = path;
      it.title = name;
    } else if (S_ISREG(st.st_mode)) {
      it = item_of(path);
      if (it.kind == Kind::Other || (it.kind == Kind::Subtitle) != subtitles) continue;
      if (subtitles) it.title = name;
      it.size = static_cast<uint64_t>(st.st_size);
    } else {
      continue;
    }
    it.mtime = st.st_mtime;
    out.push_back(std::move(it));
  }
  if (errno) error = std::strerror(errno);
  closedir(d);
  return out;
}

std::vector<Item> Library::albums() const {
  std::map<std::string, Item> all;
  for (const Item& s : songs) {
    Item& a = all[parent(s.url)];
    if (a.url.empty()) {
      a.kind = Kind::Folder;
      a.url = parent(s.url);
      a.title = base_name(a.url);
      // "Artist/Album/CD 1": the disc alone says little.
      if (lower(a.title).rfind("cd", 0) == 0 && a.title.size() <= 5) a.title = base_name(parent(a.url)) + " " + a.title;
      a.group = base_name(parent(a.url));
      a.logo = s.url;  // its cover
    }
    ++a.size;
    a.mtime = std::max(a.mtime, s.mtime);
  }
  std::vector<Item> out;
  for (auto& [path, a] : all) out.push_back(std::move(a));
  sort_items(out, Sort::Name);
  return out;
}

Library scan(const std::vector<std::string>& roots, const std::atomic<bool>& stop, size_t limit) {
  Library lib;
  std::set<std::pair<dev_t, ino_t>> seen;  // links to folders that were visited already
  std::vector<std::pair<std::string, int>> todo;
  for (const auto& r : roots) todo.emplace_back(r, 0);
  size_t files = 0;
  for (size_t i = 0; i < todo.size() && !stop && files < limit; ++i) {
    const auto [dir, depth] = todo[i];
    struct stat st {};
    if (stat(dir.c_str(), &st) != 0 || !seen.insert({st.st_dev, st.st_ino}).second) continue;
    std::string error;
    for (Item& it : list_folder(dir, error)) {
      if (it.kind == Kind::Folder) {
        if (depth < 10 && todo.size() < limit) todo.emplace_back(it.url, depth + 1);
        continue;
      }
      ++files;
      auto& to = it.kind == Kind::Video ? lib.videos : it.kind == Kind::Audio ? lib.songs : lib.playlists;
      to.push_back(std::move(it));
    }
  }
  sort_items(lib.videos, Sort::Name);
  // Songs in the order of their folders and names, which is the order of an album.
  std::sort(lib.songs.begin(), lib.songs.end(), [](const Item& a, const Item& b) { return natural_less(a.url, b.url); });
  sort_items(lib.playlists, Sort::Name);
  return lib;
}

std::string fold(const std::string& text) {
  // U+00C0..U+00FF without their accents; a dot stands for "keep".
  static const char kLatin[] = "aaaaaaaceeeeiiiidnooooo.ouuuuypsaaaaaaaceeeeiiiidnooooo.ouuuuypy";
  std::string out;
  out.reserve(text.size());
  for (size_t i = 0; i < text.size(); ++i) {
    const auto c = static_cast<unsigned char>(text[i]);
    const auto d = i + 1 < text.size() ? static_cast<unsigned char>(text[i + 1]) : 0;
    if (c < 0xC2 || c > 0xDF || (d & 0xC0) != 0x80) {  // not a pair of bytes
      out += static_cast<char>(std::tolower(c));
      continue;
    }
    ++i;
    const unsigned u = (c & 0x1Fu) << 6 | (d & 0x3Fu);
    if (u >= 0xC0 && u <= 0xFF && kLatin[u - 0xC0] != '.') {
      out += kLatin[u - 0xC0];
    } else if (u == 0x622 || u == 0x623 || u == 0x625 || u == 0x671) {
      out += "\xD8\xA7";  // ا
    } else if (u == 0x629) {
      out += "\xD9\x87";  // ه
    } else if (u == 0x649) {
      out += "\xD9\x8A";  // ي
    } else if (u == 0x640 || (u >= 0x64B && u <= 0x652) || u == 0x670) {
      // stretching and vowel marks
    } else {
      out += static_cast<char>(c);
      out += static_cast<char>(d);
    }
  }
  return out;
}

std::vector<int> search(const std::vector<std::string>& folded, const std::string& query) {
  const std::string q = fold(query);
  std::vector<std::string> words;
  for (size_t at = 0; at < q.size();) {
    const size_t end = std::min(q.find(' ', at), q.size());
    if (end > at) words.push_back(q.substr(at, end - at));
    at = end + 1;
  }
  std::vector<int> starts, others;
  for (size_t i = 0; i < folded.size(); ++i) {
    const std::string& t = folded[i];
    if (!std::all_of(words.begin(), words.end(), [&t](const std::string& w) { return t.find(w) != std::string::npos; })) continue;
    (!words.empty() && t.rfind(words.front(), 0) == 0 ? starts : others).push_back(static_cast<int>(i));
  }
  starts.insert(starts.end(), others.begin(), others.end());
  return starts;
}

std::string size_text(uint64_t bytes) {
  static const char* const kUnits[] = {"B", "KB", "MB", "GB", "TB"};
  double v = static_cast<double>(bytes);
  int u = 0;
  while (v >= 1000 && u < 4) v /= 1024, ++u;
  char buf[32];
  std::snprintf(buf, sizeof(buf), u > 1 && v < 10 ? "%.1f %s" : "%.0f %s", v, kUnits[u]);
  return buf;
}

std::string time_text(double seconds) {
  if (!std::isfinite(seconds) || seconds < 0) seconds = 0;
  const auto s = static_cast<long>(std::min(seconds, 3.6e6));
  char buf[32];
  if (s >= 3600) std::snprintf(buf, sizeof(buf), "%ld:%02ld:%02ld", s / 3600, s / 60 % 60, s % 60);
  else std::snprintf(buf, sizeof(buf), "%ld:%02ld", s / 60, s % 60);
  return buf;
}

double parse_time(const std::string& text) {
  double total = 0, part = 0;
  bool digits = false, units = false, colons = false;
  for (char raw : text) {
    const char c = static_cast<char>(std::tolower(static_cast<unsigned char>(raw)));
    if (std::isdigit(static_cast<unsigned char>(c))) {
      part = part * 10 + (c - '0');
      digits = true;
      if (part > 1e7) return -1;
    } else if (c == ':' && !units) {
      total = (total + part) * 60;
      part = 0;
      colons = true;
    } else if ((c == 'h' || c == 'm' || c == 's') && digits && !colons) {
      total += part * (c == 'h' ? 3600 : c == 'm' ? 60 : 1);
      part = 0;
      units = true;
    } else if (c != ' ') {
      return -1;
    }
  }
  if (!digits) return -1;
  if (colons) return total + part;
  return total + part * (units ? 1 : 60);  // a number alone: minutes
}

}  // namespace zlc::media
