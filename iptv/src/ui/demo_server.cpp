#include "ui/demo_server.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <ctime>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>

#include "core/picture.h"

namespace smartzeros::ui {
namespace {

using nlohmann::json;

std::string param(const std::string& url, const std::string& key) {
  const auto q = url.find('?');
  if (q == std::string::npos) return {};
  std::string s = url.substr(q + 1);
  size_t pos = 0;
  while (pos <= s.size()) {
    size_t amp = s.find('&', pos);
    if (amp == std::string::npos) amp = s.size();
    const std::string kv = s.substr(pos, amp - pos);
    const auto eq = kv.find('=');
    std::string k = kv.substr(0, eq);
    std::transform(k.begin(), k.end(), k.begin(), ::tolower);
    std::string want = key;
    std::transform(want.begin(), want.end(), want.begin(), ::tolower);
    if (k == want && eq != std::string::npos) {
      std::string v = kv.substr(eq + 1), out;
      for (size_t i = 0; i < v.size(); ++i) {
        if (v[i] == '%' && i + 2 < v.size()) {
          out += static_cast<char>(std::strtol(v.substr(i + 1, 2).c_str(), nullptr, 16));
          i += 2;
        } else {
          out += v[i] == '+' ? ' ' : v[i];
        }
      }
      return out;
    }
    pos = amp + 1;
  }
  return {};
}

// Pretend artwork for the demo: a gradient sky, a sun, layered hills (films, shows, episodes) or a
// record with a coloured label (music). Same picture for the same item every time.
std::string demo_art(const std::string& id, const std::string& type, int w, int h, bool music) {
  w = std::clamp(w, 8, 640);
  h = std::clamp(h, 8, 640);
  uint32_t seed = 2166136261u;
  for (char c : id) seed = (seed ^ static_cast<uint8_t>(c)) * 16777619u;
  if (type == "Backdrop") seed ^= 0x5bd1e995u;
  auto rnd = [&seed] {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
  };
  auto hsv = [](double hdeg, double s, double v, int out[3]) {
    const double c = v * s, x = c * (1 - std::fabs(std::fmod(hdeg / 60.0, 2) - 1)), m = v - c;
    double r = 0, g = 0, b = 0;
    if (hdeg < 60) r = c, g = x;
    else if (hdeg < 120) r = x, g = c;
    else if (hdeg < 180) g = c, b = x;
    else if (hdeg < 240) g = x, b = c;
    else if (hdeg < 300) r = x, b = c;
    else r = c, b = x;
    out[0] = static_cast<int>((r + m) * 255);
    out[1] = static_cast<int>((g + m) * 255);
    out[2] = static_cast<int>((b + m) * 255);
  };
  const double hue = rnd() % 360;
  int top[3], bottom[3], sun[3], hill[3], label[3];
  hsv(hue, 0.65, 0.35, top);
  hsv(std::fmod(hue + 40, 360), 0.75, 0.95, bottom);
  hsv(std::fmod(hue + 180, 360), 0.35, 1.0, sun);
  hsv(std::fmod(hue + 200, 360), 0.6, 0.18, hill);
  hsv(std::fmod(hue + 120, 360), 0.7, 0.9, label);
  const double sx = 0.25 + (rnd() % 50) / 100.0, sy = 0.25 + (rnd() % 25) / 100.0, sr = 0.10 + (rnd() % 10) / 100.0;
  const double f1 = 2 + rnd() % 4, f2 = 5 + rnd() % 6, p1 = rnd() % 628 / 100.0, p2 = rnd() % 628 / 100.0;
  std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
  const double scale = std::min(w, h);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const double u = static_cast<double>(x) / w, v = static_cast<double>(y) / h;
      double c[3];
      if (music) {
        const double dx = (x - w / 2.0) / scale, dy = (y - h / 2.0) / scale, d = std::sqrt(dx * dx + dy * dy);
        for (int k = 0; k < 3; ++k) c[k] = top[k] * 0.6;
        if (d < 0.46) {
          const double groove = 0.5 + 0.5 * std::sin(d * 160);
          for (int k = 0; k < 3; ++k) c[k] = 18 + 14 * groove;
        }
        if (d < 0.17) for (int k = 0; k < 3; ++k) c[k] = label[k];
        if (d < 0.025) for (int k = 0; k < 3; ++k) c[k] = 10;
      } else {
        for (int k = 0; k < 3; ++k) c[k] = top[k] + (bottom[k] - top[k]) * v;
        const double dx = (u - sx) * w / scale, dy = (v - sy) * h / scale, d = std::sqrt(dx * dx + dy * dy);
        if (d < sr) for (int k = 0; k < 3; ++k) c[k] = sun[k];
        else if (d < sr * 1.8) for (int k = 0; k < 3; ++k) c[k] += (sun[k] - c[k]) * 0.25 * (1 - (d - sr) / (sr * 0.8));
        const double ridge1 = 0.62 + 0.08 * std::sin(u * f1 + p1) + 0.03 * std::sin(u * f2 * 2 + p2);
        const double ridge2 = 0.78 + 0.06 * std::sin(u * f2 + p2);
        if (v > ridge1) for (int k = 0; k < 3; ++k) c[k] = hill[k] * 1.8 + 10;
        if (v > ridge2) for (int k = 0; k < 3; ++k) c[k] = hill[k];
      }
      uint8_t* px = &rgb[(static_cast<size_t>(y) * w + x) * 3];
      for (int k = 0; k < 3; ++k) px[k] = static_cast<uint8_t>(std::clamp(c[k], 0.0, 255.0));
    }
  }
  return picture::encode_jpeg(rgb, w, h, 85);
}



std::string b64(const std::string& in) {
  static const char* t = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
  std::string out;
  uint32_t val = 0;  // unsigned: the bits already written run out at the top
  int bits = -6;
  for (unsigned char c : in) {
    val = (val << 8) + c;
    bits += 8;
    while (bits >= 0) {
      out.push_back(t[(val >> bits) & 0x3F]);
      bits -= 6;
    }
  }
  if (bits > -6) out.push_back(t[((val << 8) >> (bits + 8)) & 0x3F]);
  while (out.size() % 4) out.push_back('=');
  return out;
}

// A channel logo: a bold geometric mark in the channel's colour on a light or dark plate.
std::string demo_logo(const std::string& id, int w, int h) {
  w = std::clamp(w, 16, 320);
  h = std::clamp(h, 16, 200);
  uint32_t seed = 2166136261u;
  for (char c : id) seed = (seed ^ static_cast<uint8_t>(c)) * 16777619u;
  auto rnd = [&seed] {
    seed ^= seed << 13;
    seed ^= seed >> 17;
    seed ^= seed << 5;
    return seed;
  };
  static const int palette[][3] = {{229, 52, 42}, {245, 166, 35}, {63, 185, 160}, {108, 160, 220}, {170, 92, 195},
                                   {90, 190, 80},  {240, 110, 60}, {50, 120, 200}, {220, 60, 120}};
  const int* a = palette[rnd() % 9];
  const int* b = palette[rnd() % 9];
  const int shape = static_cast<int>(rnd() % 4);
  const bool light = rnd() % 3 == 0;
  std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
  const double cx = w * 0.5, cy = h * 0.5, r = std::min(w, h) * 0.38;
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      int c[3] = {light ? 236 : 24, light ? 238 : 28, light ? 242 : 36};
      const double dx = x - cx, dy = y - cy, d = std::sqrt(dx * dx + dy * dy);
      bool in_a = false, in_b = false;
      switch (shape) {
        case 0: in_a = d < r; in_b = d < r * 0.55 && dx > -r * 0.1; break;                       // ring and dot
        case 1: in_a = std::fabs(dx) + std::fabs(dy) < r * 1.2; in_b = std::fabs(dy) < r * 0.18; break;  // diamond and bar
        case 2: in_a = std::fabs(dx) < r * 1.3 && std::fabs(dy) < r * 0.8; in_b = dx > 0 && std::fabs(dy) < (r * 1.3 - dx) * 0.6; break;  // box and play
        default: in_a = d < r && dy < 0; in_b = d < r && dy >= 0 && dx > -r * 0.3; break;        // half moons
      }
      if (in_a) c[0] = a[0], c[1] = a[1], c[2] = a[2];
      if (in_b) c[0] = b[0] * 3 / 4 + 60, c[1] = b[1] * 3 / 4 + 60, c[2] = b[2] * 3 / 4 + 60;
      uint8_t* px = &rgb[(static_cast<size_t>(y) * w + x) * 3];
      for (int k = 0; k < 3; ++k) px[k] = static_cast<uint8_t>(std::clamp(c[k], 0, 255));
    }
  }
  return picture::encode_jpeg(rgb, w, h, 88);
}

struct Chan {
  int id;
  const char* name;
  int cat;
  bool archive;
};

const char* kLiveCats[] = {"News", "Sports", "Movies & Drama", "Kids", "Music", "Documentary", "Regional"};
const Chan kChannels[] = {
    {101, "Harbor News 24", 1, true},     {102, "Meridian World", 1, true},    {103, "Capital Report", 1, false},
    {104, "Northline Business", 1, false}, {105, "Daybreak Weather", 1, false}, {201, "Arena One", 2, true},
    {202, "Arena Two", 2, true},          {203, "Pitchside HD", 2, false},     {204, "Fastlane Motors", 2, false},
    {205, "Courtside", 2, false},         {206, "Summit Outdoors", 2, false},  {301, "Silverline Cinema", 3, true},
    {302, "Nightfall Drama", 3, false},   {303, "Classic Reel", 3, false},     {304, "Velvet Series", 3, true},
    {401, "Pebble Kids", 4, false},       {402, "Tumble Toons", 4, false},     {403, "Junior Lab", 4, false},
    {501, "Groove FM TV", 5, false},      {502, "Retro Hits", 5, false},       {503, "Studio Live", 5, false},
    {601, "Wild Planet", 6, true},        {602, "Deep Blue", 6, false},        {603, "History Lens", 6, true},
    {604, "Skyward", 6, false},           {701, "Valley Channel", 7, false},   {702, "Coastline TV", 7, false},
    {703, "Old Town Local", 7, false},
    {704, "قناة الوادي", 7, false}};  // "Valley Channel" in Arabic

const char* kShows[][6] = {
    {"Morning Brief", "Headlines at the top of the hour", "World Desk", "Market Watch", "The Big Interview", "Evening Wrap"},
    {"Matchday Live", "Goals Tonight", "Race Weekend", "The Locker Room", "Classic Finals", "Training Ground"},
    {"The Long Night", "Harbor Lights", "A Quiet Storm", "Paper Moons", "The Glass House", "Westward"},
    {"Little Explorers", "Bubble Bay", "Robo Pals", "Story Time", "Puzzle Hunt", "Doodle Club"},
    {"Top 40 Countdown", "Unplugged Sessions", "Retro Mix", "Live at the Hall", "Chill Hours", "New Releases"},
    {"Into the Wild", "Ocean Deep", "Ancient Cities", "Planet Machines", "Sky Watchers", "Hidden Rivers"},
    {"Valley Today", "Local Kitchen", "Town Hall", "Weekend Markets", "Coastal Walks", "Community News"}};

struct Film {
  int id;
  const char* name;
  int year;
  double rating;
  int cat;
  int mins;
  const char* genre;
};

const char* kVodCats[] = {"New Releases", "Action", "Drama", "Comedy", "Family", "Sci-Fi"};
const Film kFilms[] = {
    {1001, "The Lantern Keeper", 2025, 7.6, 1, 118, "Drama"},  {1002, "Copper Sky", 2025, 6.9, 1, 104, "Adventure"},
    {1003, "Night Train to Sorrel", 2024, 7.2, 1, 97, "Thriller"}, {1004, "Small Hours", 2025, 6.4, 1, 92, "Comedy"},
    {1005, "Glasswater", 2024, 7.9, 1, 131, "Drama"},           {1006, "The Ninth Signal", 2025, 6.8, 1, 109, "Sci-Fi"},
    {1101, "Iron Meridian", 2023, 6.7, 2, 121, "Action"},       {1102, "Redline Run", 2022, 6.2, 2, 99, "Action"},
    {1103, "Hollow Point Bay", 2024, 7.0, 2, 112, "Action"},    {1104, "Stormbreak", 2021, 6.5, 2, 107, "Action"},
    {1105, "The Last Convoy", 2023, 7.1, 2, 126, "War"},        {1201, "Orchard Road", 2022, 7.8, 3, 115, "Drama"},
    {1202, "Letters to Juniper", 2021, 7.4, 3, 101, "Romance"}, {1203, "The Quiet Year", 2023, 8.1, 3, 138, "Drama"},
    {1204, "Saltmarsh", 2020, 7.0, 3, 96, "Drama"},             {1301, "Two Left Feet", 2022, 6.6, 4, 94, "Comedy"},
    {1302, "Holiday at Gran's", 2021, 6.1, 4, 88, "Comedy"},    {1303, "The Wrong Wedding", 2024, 6.9, 4, 102, "Comedy"},
    {1401, "Paper Kites", 2023, 7.3, 5, 86, "Family"},          {1402, "Moss and the Moon", 2022, 7.7, 5, 82, "Animation"},
    {1403, "Captain Biscuit", 2024, 6.8, 5, 79, "Family"},      {1501, "Orbitfall", 2023, 7.2, 6, 128, "Sci-Fi"},
    {1502, "The Silent Array", 2022, 6.9, 6, 117, "Sci-Fi"},    {1503, "Echoes of Vela", 2025, 7.5, 6, 133, "Sci-Fi"},
    {1504, "Lowlight", 2021, 6.3, 6, 98, "Sci-Fi"}};

struct Show {
  int id;
  const char* name;
  int year;
  double rating;
  int cat;
  int seasons;
  int eps;
  const char* genre;
};

const char* kSeriesCats[] = {"Drama", "Crime", "Comedy", "Documentary"};
const Show kSeries[] = {
    {2001, "Harbourside", 2022, 8.0, 1, 3, 8, "Drama"},       {2002, "The Cartographers", 2024, 7.6, 1, 2, 6, "Drama"},
    {2003, "Ember Falls", 2021, 7.2, 1, 4, 10, "Drama"},      {2101, "Ledger", 2023, 7.9, 2, 2, 8, "Crime"},
    {2102, "Night Desk", 2022, 7.4, 2, 3, 6, "Crime"},        {2103, "Cold Harbour", 2025, 7.1, 2, 1, 8, "Crime"},
    {2201, "Flat 4B", 2021, 7.0, 3, 3, 10, "Comedy"},         {2202, "Office of Small Wins", 2023, 7.3, 3, 2, 8, "Comedy"},
    {2301, "Rivers of Stone", 2024, 8.4, 4, 1, 6, "Documentary"}, {2302, "Night Skies", 2022, 8.1, 4, 2, 5, "Documentary"}};

const char* kEpisodeWords[] = {"Arrival", "The Offer", "Low Tide", "Crossings", "Smoke", "The Hearing", "Northbound",
                               "Turning", "Debts", "Open Water", "Fault Lines", "Homecoming"};

const char* kPlots[] = {
    "A lighthouse keeper on a remote island finds letters that change what she knows about her family.",
    "Two old friends set out on one last road trip and find the road has other plans.",
    "When a signal from deep space repeats a pattern only one engineer recognises, a small team races to answer it.",
    "A chef with one week to save her restaurant takes on an apprentice who cannot cook.",
    "A detective returns to the harbour town she left, to solve the case that drove her away."};


class DemoServer : public net::Http {
 public:
  net::HttpResponse send(const net::HttpRequest& r) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    net::HttpResponse res;
    if (r.url.find("demo.smartzeros.tv") == std::string::npos) {
      res.error = "Could not resolve host";
      return res;
    }
    std::string path = r.url.substr(r.url.find('/', r.url.find("://") + 3));
    const std::string route = path.substr(0, path.find('?'));
    res.status = 200;
    if (route.rfind("/logo/", 0) == 0) {
      res.body = demo_logo(route.substr(6), 120, 72);
    } else if (route.rfind("/poster/", 0) == 0) {
      res.body = demo_art(route.substr(8), "Primary", 160, 240, false);
    } else if (route.rfind("/still/", 0) == 0) {
      res.body = demo_art(route.substr(7), "Backdrop", 192, 108, false);
    } else if (route == "/playlist.m3u") {
      res.body = playlist();
    } else if (route == "/player_api.php") {
      if (param(r.url, "username") != "demo" || param(r.url, "password") != "demo") {
        res.body = json({{"user_info", {{"auth", 0}}}}).dump();
      } else {
        res.body = api(param(r.url, "action"), r.url).dump();
      }
    } else {
      res.status = 404;
    }
    if (r.on_chunk && res.status == 200) {
      r.on_chunk(res.body.data(), res.body.size());
      res.body.clear();
    }
    return res;
  }

 private:
  static std::string img(const std::string& kind, int id) { return "http://demo.smartzeros.tv/" + kind + "/" + std::to_string(id); }

  json api(const std::string& action, const std::string& url) {
    const time_t now = std::time(nullptr);
    if (action.empty()) {
      return {{"user_info",
               {{"username", "demo"}, {"auth", 1}, {"status", "Active"}, {"exp_date", std::to_string(now + 142 * 86400)},
                {"is_trial", "0"}, {"active_cons", "0"}, {"max_connections", "2"}, {"message", "Welcome to the SmartZeros demo"}}},
              {"server_info", {{"url", "demo.smartzeros.tv"}, {"port", "80"}, {"server_protocol", "http"}, {"timezone", "Europe/Berlin"}}}};
    }
    if (action == "get_live_categories") return cats(kLiveCats, 7);
    if (action == "get_vod_categories") return cats(kVodCats, 6);
    if (action == "get_series_categories") return cats(kSeriesCats, 4);
    const std::string cat = param(url, "category_id");
    if (action == "get_live_streams") {
      json a = json::array();
      int num = 1;
      for (const auto& c : kChannels) {
        const int n = num++;
        if (!cat.empty() && std::to_string(c.cat) != cat) continue;
        a.push_back({{"num", n}, {"name", c.name}, {"stream_type", "live"}, {"stream_id", c.id}, {"stream_icon", img("logo", c.id)},
                     {"epg_channel_id", "ch" + std::to_string(c.id)}, {"category_id", std::to_string(c.cat)},
                     {"tv_archive", c.archive ? 1 : 0}, {"tv_archive_duration", c.archive ? "3" : "0"}});
      }
      return a;
    }
    if (action == "get_vod_streams") {
      json a = json::array();
      int num = 1;
      for (const auto& f : kFilms) {
        const int n = num++;
        if (!cat.empty() && std::to_string(f.cat) != cat) continue;
        a.push_back({{"num", n}, {"name", f.name}, {"stream_id", f.id}, {"stream_icon", img("poster", f.id)}, {"rating", f.rating},
                     {"year", std::to_string(f.year)}, {"category_id", std::to_string(f.cat)}, {"container_extension", "mkv"},
                     {"added", std::to_string(now - (f.id % 97) * 86400)}});
      }
      return a;
    }
    if (action == "get_series") {
      json a = json::array();
      for (const auto& s : kSeries) {
        if (!cat.empty() && std::to_string(s.cat) != cat) continue;
        a.push_back({{"name", s.name}, {"series_id", s.id}, {"cover", img("poster", s.id)}, {"rating", std::to_string(s.rating)},
                     {"releaseDate", std::to_string(s.year) + "-03-01"}, {"genre", s.genre}, {"category_id", std::to_string(s.cat)},
                     {"plot", kPlots[s.id % 5]}, {"last_modified", std::to_string(now - (s.id % 50) * 86400)}});
      }
      return a;
    }
    if (action == "get_vod_info") {
      const int id = std::atoi(param(url, "vod_id").c_str());
      for (const auto& f : kFilms) {
        if (f.id != id) continue;
        return {{"info",
                 {{"plot", kPlots[f.id % 5]}, {"genre", f.genre}, {"director", "R. Calloway"}, {"cast", "Mara Ellis, Theo Grant, Ines Varga"},
                  {"releasedate", std::to_string(f.year) + "-05-12"}, {"duration_secs", f.mins * 60}, {"rating", std::to_string(f.rating)}}},
                {"movie_data", {{"stream_id", f.id}, {"name", f.name}, {"container_extension", "mkv"}}}};
      }
      return json::object();
    }
    if (action == "get_series_info") {
      const int id = std::atoi(param(url, "series_id").c_str());
      for (const auto& s : kSeries) {
        if (s.id != id) continue;
        json seasons = json::array(), eps = json::object();
        int eid = s.id * 1000;
        for (int sn = 1; sn <= s.seasons; ++sn) {
          seasons.push_back({{"season_number", sn}, {"name", "Season " + std::to_string(sn)}, {"episode_count", s.eps}});
          json list = json::array();
          for (int e = 1; e <= s.eps; ++e) {
            ++eid;
            list.push_back({{"id", std::to_string(eid)}, {"episode_num", e}, {"season", sn},
                            {"title", kEpisodeWords[(e + sn * 3 + s.id) % 12]}, {"container_extension", "mp4"},
                            {"info", {{"plot", kPlots[(e + sn) % 5]}, {"duration_secs", (42 + e % 9) * 60}, {"movie_image", img("still", eid)}}}});
          }
          eps[std::to_string(sn)] = list;
        }
        return {{"seasons", seasons},
                {"info", {{"name", s.name}, {"plot", kPlots[s.id % 5]}, {"genre", s.genre}, {"cast", "Ada Moreno, Sam Okafor"},
                          {"rating", std::to_string(s.rating)}, {"releaseDate", std::to_string(s.year) + "-03-01"}}},
                {"episodes", eps}};
      }
      return json::object();
    }
    if (action == "get_short_epg" || action == "get_simple_data_table") {
      const int id = std::atoi(param(url, "stream_id").c_str());
      return {{"epg_listings", epg(id, action == "get_short_epg", std::atoi(param(url, "limit").c_str()))}};
    }
    return json::array();
  }

  static json cats(const char* const* names, int n) {
    json a = json::array();
    for (int i = 0; i < n; ++i) a.push_back({{"category_id", std::to_string(i + 1)}, {"category_name", names[i]}, {"parent_id", 0}});
    return a;
  }

  json epg(int id, bool short_epg, int limit) {
    const Chan* ch = nullptr;
    for (const auto& c : kChannels) if (c.id == id) ch = &c;
    json a = json::array();
    if (!ch) return a;
    const time_t now = std::time(nullptr);
    // Half-hour and hour blocks from three days ago to tomorrow, the same every time.
    time_t t = now - now % 1800 - 3 * 86400;
    int k = id;
    while (t < now + 86400) {
      const int len = (k % 3 == 0) ? 3600 : 1800;
      const time_t end = t + len;
      if (!short_epg || end > now) {
        std::tm tm{};
        gmtime_r(&t, &tm);
        char s1[32], s2[32];
        std::strftime(s1, sizeof(s1), "%Y-%m-%d %H:%M:%S", &tm);
        gmtime_r(&end, &tm);
        std::strftime(s2, sizeof(s2), "%Y-%m-%d %H:%M:%S", &tm);
        const std::string title = kShows[ch->cat - 1][k % 6];
        a.push_back({{"id", std::to_string(k)}, {"title", b64(title)}, {"description", b64(std::string(kPlots[k % 5]))},
                     {"start", s1}, {"end", s2}, {"start_timestamp", std::to_string(t)}, {"stop_timestamp", std::to_string(end)},
                     {"has_archive", ch->archive && end <= now ? 1 : 0}, {"now_playing", t <= now && now < end ? 1 : 0}});
        if (short_epg && limit > 0 && static_cast<int>(a.size()) >= limit) break;
      }
      t = end;
      k = k * 7 % 1013 + 1;
    }
    return a;
  }

  std::string playlist() {
    std::string out = "#EXTM3U url-tvg=\"http://demo.smartzeros.tv/guide.xml\"\n";
    for (const auto& c : kChannels) {
      out += "#EXTINF:-1 tvg-id=\"ch" + std::to_string(c.id) + "\" tvg-logo=\"" + img("logo", c.id) + "\" group-title=\"" +
             kLiveCats[c.cat - 1] + "\"" + (c.archive ? " catchup=\"shift\" catchup-days=\"3\"" : "") + "," + c.name + "\n";
      out += "http://demo.smartzeros.tv/live/demo/demo/" + std::to_string(c.id) + ".ts\n";
    }
    for (const auto& f : kFilms) {
      out += "#EXTINF:-1 tvg-logo=\"" + img("poster", f.id) + "\" group-title=\"" + kVodCats[f.cat - 1] + "\"," + f.name + "\n";
      out += "http://demo.smartzeros.tv/movie/demo/demo/" + std::to_string(f.id) + ".mkv\n";
    }
    return out;
  }
};

}  // namespace

std::unique_ptr<net::Http> make_demo_server() { return std::make_unique<DemoServer>(); }

}  // namespace smartzeros::ui
