#include "video/hls.h"

#include <cstdlib>
#include <sstream>
#include <vector>

namespace APP_NAMESPACE::player {
namespace {

// The value of an attribute, e.g. of GROUP-ID in `#EXT-X-MEDIA:TYPE=AUDIO,GROUP-ID="a"`, without quotes.
std::string attribute(const std::string& line, const std::string& name, size_t* at = nullptr) {
  size_t i = line.find(':');
  while (i != std::string::npos && ++i < line.size()) {
    const size_t equals = line.find('=', i);
    if (equals == std::string::npos) break;
    const size_t key = line.find_first_not_of(' ', i);
    const bool quoted = equals + 1 < line.size() && line[equals + 1] == '"';
    const size_t from = equals + (quoted ? 2 : 1);
    size_t to = line.find(quoted ? '"' : ',', from);
    if (to == std::string::npos) to = line.size();
    if (line.compare(key, equals - key, name) == 0) {
      if (at) *at = from;
      return line.substr(from, to - from);
    }
    i = line.find(',', to);
  }
  return "";
}

struct Variant {
  std::string line, address;
  long rate = 0;
  bool good = false;
};

}  // namespace

std::string complete_address(const std::string& address, const std::string& of_playlist) {
  const size_t colon = address.find_first_of(":/?#");
  if (colon != std::string::npos && address[colon] == ':') return address;
  const std::string base = of_playlist.substr(0, of_playlist.find_first_of("?#"));
  const size_t scheme = base.find("://");
  if (scheme == std::string::npos) return address;
  if (address.rfind("//", 0) == 0) return base.substr(0, scheme + 1) + address;
  const size_t path = base.find('/', scheme + 3);
  if (address.rfind("/", 0) == 0) return base.substr(0, path) + address;
  if (path == std::string::npos) return base + "/" + address;
  if (address.rfind("?", 0) == 0) return base + address;
  return base.substr(0, base.rfind('/') + 1) + address;
}

std::string one_variant(const std::string& text, const std::string& url, long most) {
  if (text.find("#EXT-X-STREAM-INF:") == std::string::npos || text.find("#EXT-X-DEFINE:") != std::string::npos) return "";
  std::vector<Variant> variants;
  std::vector<std::string> sounds;
  std::istringstream in(text);
  std::string line, info;
  while (std::getline(in, line)) {
    while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) line.pop_back();
    if (line.empty()) continue;
    if (line.rfind("#EXT-X-STREAM-INF:", 0) == 0) info = line;
    else if (line.rfind("#EXT-X-MEDIA:", 0) == 0 && attribute(line, "TYPE") == "AUDIO") sounds.push_back(line);
    if (line[0] == '#' || info.empty()) continue;
    Variant v{info, line, std::atol(attribute(info, "BANDWIDTH").c_str()), false};
    const std::string codecs = attribute(info, "CODECS"), size = attribute(info, "RESOLUTION");
    const size_t x = size.find('x');
    const int height = x == std::string::npos ? 0 : std::atoi(size.c_str() + x + 1);
    // Without a picture, or one the decoder does not know: only when there is nothing else.
    v.good = (codecs.empty() || codecs.find("avc") != std::string::npos) && height <= 720 && std::atof(attribute(info, "FRAME-RATE").c_str()) < 31;
    variants.push_back(v);
    info.clear();
  }
  const Variant* best = nullptr;
  for (const auto& v : variants) {
    if (!best) {
      best = &v;
      continue;
    }
    const bool fits = v.rate <= most, had = best->rate <= most;
    if (v.good != best->good ? v.good : fits != had ? fits : fits ? v.rate > best->rate : v.rate < best->rate) best = &v;
  }
  if (!best || complete_address(best->address, url).rfind("http", 0) != 0) return "";
  std::string out = "#EXTM3U\n#EXT-X-VERSION:6\n";
  const std::string group = attribute(best->line, "AUDIO");
  int kept = 0;
  for (auto& s : sounds) {
    if (group.empty() || attribute(s, "GROUP-ID") != group || ++kept > 3) continue;  // each language costs time, too
    size_t at = 0;
    const std::string address = attribute(s, "URI", &at);
    if (!address.empty() && complete_address(address, url).rfind("http", 0) != 0) continue;
    if (!address.empty()) s.replace(at, address.size(), complete_address(address, url));
    out += s + "\n";
  }
  return out + best->line + "\n" + complete_address(best->address, url) + "\n";
}

}  // namespace APP_NAMESPACE::player
