#include "ui/demo_server.h"

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <thread>
#include <vector>

#include "core/picture.h"
#include "ext/sha256.h"
#include "media/json.h"
#include "media/models.h"
#include "ui/app.h"

namespace zerostream::ui {
namespace {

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

// Pretend artwork for the demo: a gradient sky, a sun, layered hills. Same picture for the same item every time.
std::string demo_art(const std::string& id, const std::string& type, int w, int h) {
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
  int top[3], bottom[3], sun[3], hill[3];
  hsv(hue, 0.65, 0.35, top);
  hsv(std::fmod(hue + 40, 360), 0.75, 0.95, bottom);
  hsv(std::fmod(hue + 180, 360), 0.35, 1.0, sun);
  hsv(std::fmod(hue + 200, 360), 0.6, 0.18, hill);
  const double sx = 0.25 + (rnd() % 50) / 100.0, sy = 0.25 + (rnd() % 25) / 100.0, sr = 0.10 + (rnd() % 10) / 100.0;
  const double f1 = 2 + rnd() % 4, f2 = 5 + rnd() % 6, p1 = rnd() % 628 / 100.0, p2 = rnd() % 628 / 100.0;
  std::vector<uint8_t> rgb(static_cast<size_t>(w) * h * 3);
  const double scale = std::min(w, h);
  for (int y = 0; y < h; ++y) {
    for (int x = 0; x < w; ++x) {
      const double u = static_cast<double>(x) / w, v = static_cast<double>(y) / h;
      double c[3];
      for (int k = 0; k < 3; ++k) c[k] = top[k] + (bottom[k] - top[k]) * v;
      const double dx = (u - sx) * w / scale, dy = (v - sy) * h / scale, d = std::sqrt(dx * dx + dy * dy);
      if (d < sr) for (int k = 0; k < 3; ++k) c[k] = sun[k];
      else if (d < sr * 1.8) for (int k = 0; k < 3; ++k) c[k] += (sun[k] - c[k]) * 0.25 * (1 - (d - sr) / (sr * 0.8));
      const double ridge1 = 0.62 + 0.08 * std::sin(u * f1 + p1) + 0.03 * std::sin(u * f2 * 2 + p2);
      const double ridge2 = 0.78 + 0.06 * std::sin(u * f2 + p2);
      if (v > ridge1) for (int k = 0; k < 3; ++k) c[k] = hill[k] * 1.8 + 10;
      if (v > ridge2) for (int k = 0; k < 3; ++k) c[k] = hill[k];
      uint8_t* px = &rgb[(static_cast<size_t>(y) * w + x) * 3];
      for (int k = 0; k < 3; ++k) px[k] = static_cast<uint8_t>(std::clamp(c[k], 0.0, 255.0));
    }
  }
  return picture::encode_jpeg(rgb, w, h, 85);
}



struct Film {
  const char* id;
  const char* name;
  int year;
  double stars;
  int seconds;
  const char* collection;
  const char* plot;
};

const Film kFilms[] = {
    {"lantern_harbor", "Lantern Harbor", 1946, 4.4, 5520, "feature_films", "A lighthouse keeper finds a boat without a crew and a letter addressed to her."},
    {"paper_comet", "The Paper Comet", 1951, 4.1, 4980, "feature_films", "Two newspaper rivals chase a story about a comet that nobody else can see."},
    {"seven_bridges", "Seven Bridges Road", 1938, 3.9, 6120, "feature_films", "A travelling clockmaker must cross seven bridges before the last train of the year."},
    {"midnight_orchard", "Midnight Orchard", 1949, 4.6, 5760, "feature_films", "Every autumn the orchard grows one tree more than was planted. This year someone counts them."},
    {"copper_canyon_line", "The Copper Canyon Line", 1942, 3.6, 4320, "feature_films", "A train crew keeps an old mountain line running through one hard winter."},
    {"glass_violin", "The Glass Violin", 1954, 4.2, 5880, "feature_films", "A violin maker and a glassblower make a bet that changes a small town."},
    {"uncle_barnaby", "Uncle Barnaby Moves In", 1940, 4.0, 4680, "Comedy_Films", "He only wanted to stay the weekend. That was three months and one goat ago."},
    {"wrong_wedding", "The Wrong Wedding", 1936, 3.8, 4500, "Comedy_Films", "Two weddings, one church and a very confused organist."},
    {"tea_for_eleven", "Tea for Eleven", 1939, 4.1, 4260, "Comedy_Films", "A quiet afternoon tea, until the football team arrives."},
    {"runaway_hat", "The Runaway Hat", 1931, 3.7, 1320, "Comedy_Films", "A hat, a windy day and the whole length of the promenade."},
    {"signal_from_ganymede", "Signal from Ganymede", 1957, 3.9, 4740, "SciFi_Horror", "A radio amateur answers a call that was sent four hundred years ago."},
    {"moss_people", "The Moss People", 1959, 3.3, 4080, "SciFi_Horror", "They are slow. They are green. They only wanted to be left alone."},
    {"thirteenth_floor_down", "Thirteen Floors Down", 1953, 3.8, 4440, "SciFi_Horror", "The lift goes further down than the house is deep."},
    {"rain_on_mercer", "Rain on Mercer Street", 1947, 4.3, 5340, "Film_Noir", "A night porter sees the same man leave the hotel twice."},
    {"last_ferry", "The Last Ferry", 1950, 4.0, 5100, "Film_Noir", "Everyone on board has a reason not to arrive."},
    {"tin_captain", "The Tin Captain", 1955, 4.5, 9000, "classic_tv", "The adventures of a toy ship captain in a very large garden."},
    {"garden_of_gears", "Garden of Gears", 1927, 4.2, 5040, "silent_films", "A gardener falls in love with a machine that grows flowers."},
    {"cat_and_the_moon", "The Cat and the Moon", 1935, 4.4, 480, "animationandcartoons", "A cat decides to bring the moon home."},
};

const char* const kDemo = "https://demo.zerostream.test";

class DemoServer : public net::Http {
 public:
  net::HttpResponse send(const net::HttpRequest& r) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(40));
    net::HttpResponse res;
    const size_t host_end = r.url.find('/', 8);
    const std::string host = r.url.substr(0, host_end), path = host_end == std::string::npos ? "" : r.url.substr(host_end);
    const std::string route = path.substr(0, path.find('?')), last = route.substr(route.rfind('/') + 1);
    res.status = 200;
    if (route.rfind("/services/img/", 0) == 0 || route.rfind("/poster/", 0) == 0) res.body = demo_art(last, "Primary", 160, 240);
    else if (host == "https://archive.org" && route == "/advancedsearch.php") res.body = films(param(r.url, "q")).dump();
    else if (host == "https://archive.org" && route.rfind("/metadata/", 0) == 0) res.body = film(last).dump();
    else if (host == kDemo && route == "/repo.json") res.body = json({{"name", "Demo repository"}, {"description", "Made-up extensions"}, {"manifestVersion", 1}, {"pluginLists", {std::string(kDemo) + "/plugins.json"}}}).dump();
    else if (host == kDemo && route == "/plugins.json") res.body = plugins().dump();
    else if (host == kDemo && ends(route, ".jar")) res.body = jar(last);
    else res.status = 404;
    return res;
  }

  static std::string jar(const std::string& name) { return "PK demo " + name; }

  static json plugins() {
    json list = json::array();
    auto add = [&](const char* id, const char* text, json types, bool here, int status) {
      json p = {{"internalName", id}, {"name", id}, {"version", 3}, {"status", status}, {"authors", {"Demo"}}, {"description", text},
                {"tvTypes", std::move(types)}, {"language", "en"}, {"url", std::string(kDemo) + "/" + id + ".cs3"}, {"apiVersion", 1}};
      if (here) {
        const std::string file = std::string(id) + ".jar";
        p["jarUrl"] = std::string(kDemo) + "/" + file;
        p["jarHash"] = "sha256-" + ext::sha256_hex(jar(file));
      }
      list.push_back(std::move(p));
    };
    add("OpenCinema", "Short films their makers share freely", {"Movie", "TvSeries"}, true, 1);
    add("CampusLectures", "Lectures of an open university", {"Documentary"}, true, 1);
    add("TownRadio", "Live pictures from town squares", {"Live"}, true, 3);
    add("PocketAnime", "Only built for phones", {"Anime"}, false, 1);
    return list;
  }

 private:
  static bool ends(const std::string& s, const std::string& t) { return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0; }

  static json films(const std::string& q) {
    json docs = json::array();
    const size_t t = q.find("title:(");
    const std::string words = t == std::string::npos ? "" : media::fold(q.substr(t + 7, q.rfind(')') - t - 7));
    for (const Film& f : kFilms) {
      if (words.empty() ? q.find(std::string("collection:") + f.collection) == std::string::npos : media::fold(f.name).find(words) == std::string::npos) continue;
      docs.push_back({{"identifier", f.id}, {"title", f.name}, {"year", f.year}, {"avg_rating", f.stars}, {"runtime", std::to_string(f.seconds)}});
    }
    return {{"response", {{"numFound", docs.size()}, {"docs", docs}}}};
  }

  static json film(const std::string& id) {
    for (const Film& f : kFilms) {
      if (id != f.id) continue;
      json files = json::array();
      const int parts = std::string(f.collection) == "classic_tv" ? 8 : 1;
      for (int i = 1; i <= parts; ++i) {
        const std::string stem = parts == 1 ? id : id + "_0" + std::to_string(i);
        for (const auto& [tail, lines] : {std::pair{".mp4", 720}, {"_512kb.mp4", 240}, {".ia.mp4", 480}}) {
          json file = {{"name", stem + tail}, {"format", "h.264"}, {"height", std::to_string(lines)}, {"length", std::to_string(f.seconds / parts)}};
          if (parts > 1) file["title"] = "Chapter " + std::to_string(i);
          files.push_back(std::move(file));
        }
        files.push_back({{"name", stem + ".en.srt"}, {"format", "SubRip"}});
      }
      return {{"metadata", {{"identifier", id}, {"title", f.name}, {"year", std::to_string(f.year)}, {"description", f.plot}, {"director", "M. Demo"}}}, {"files", files}};
    }
    return json::object();
  }
};

// Stands in for Java: answers like the real host does.
class DemoHost : public ext::Host {
 public:
  DemoHost() : Host("/nonexistent") {}
  void set_jars(std::vector<std::string> jars) override { jars_ = std::move(jars); }

  media::Result<json> loaded() override {
    std::this_thread::sleep_for(std::chrono::milliseconds(300));
    json list = json::array();
    for (const auto& path : jars_) {
      const std::string stem = path.substr(path.rfind('/') + 1, path.rfind('.') - path.rfind('/') - 1);
      const std::string name = stem.substr(0, stem.find('-'));
      list.push_back({{"key", stem + "/" + name}, {"name", name}, {"lang", "en"}, {"sections", {"New", "Series"}}});
    }
    return media::Result<json>::of({{"providers", list}, {"failed", json::array()}});
  }

  media::Result<json> request(json m, int) override {
    std::this_thread::sleep_for(std::chrono::milliseconds(150));
    const std::string cmd = jstr(m, "cmd");
    json out = json::object();
    if (cmd == "home") {
      const bool series = jint(m, "section") == 1;
      out["rows"] = {{{"name", series ? "Series" : "New"}, {"items", items(series, "")}}};
    } else if (cmd == "search") {
      out["items"] = items(false, media::fold(jstr(m, "query")));
      for (auto& x : items(true, media::fold(jstr(m, "query")))) out["items"].push_back(x);
    } else if (cmd == "open") {
      const std::string url = jstr(m, "url"), name = url.substr(url.rfind('/') + 1);
      out = {{"name", name}, {"poster", std::string(kDemo) + "/poster/" + name}, {"plot", "Made by a group of friends over four summers, and free for everyone to watch."},
             {"year", 2021}, {"score", "7.9"}, {"tags", {"Drama", "Short film"}}, {"similar", items(false, "")}};
      if (url.find("/series/") == std::string::npos) {
        out["data"] = url;
        out["minutes"] = 24;
      } else {
        out["episodes"] = json::array();
        for (int s = 1; s <= 2; ++s)
          for (int e = 1; e <= 8; ++e)
            out["episodes"].push_back({{"data", url + "/" + std::to_string(s) + "/" + std::to_string(e)}, {"name", kEpisodes[(s * 8 + e) % 8]}, {"season", s}, {"episode", e}, {"minutes", 31 + e}});
      }
    } else if (cmd == "links") {
      out["links"] = {{{"name", "Mirror A"}, {"url", std::string(kDemo) + "/a.m3u8"}, {"quality", 1080}}, {{"name", "Mirror B"}, {"url", std::string(kDemo) + "/b.mp4"}, {"quality", 480}}};
      out["subtitles"] = {{{"lang", "English"}, {"url", std::string(kDemo) + "/en.srt"}}, {{"lang", "Arabic"}, {"url", std::string(kDemo) + "/ar.srt"}}};
    }
    return media::Result<json>::of(std::move(out));
  }

 private:
  static constexpr const char* kEpisodes[] = {"Arrival", "The Long Table", "Salt", "Three Keys", "A Map of Rain", "Quiet Hours", "The Other Door", "Home Again"};

  static json items(bool series, const std::string& words) {
    json list = json::array();
    static const std::vector<const char*> films = {"Lantern Season", "Paper Boats", "The Night Baker", "Two Rivers", "Slow Light", "Windmill"};
    static const std::vector<const char*> shows = {"Harbor Lights", "The Lantern Club", "North of June", "Little Observatory"};
    for (const char* n : series ? shows : films) {
      if (!words.empty() && media::fold(n).find(words) == std::string::npos) continue;
      list.push_back({{"name", n}, {"url", std::string(kDemo) + (series ? "/series/" : "/film/") + n}, {"type", series ? "TvSeries" : "Movie"}, {"poster", std::string(kDemo) + "/poster/" + n}});
    }
    return list;
  }

  std::vector<std::string> jars_;
};

}  // namespace

std::unique_ptr<net::Http> make_demo_server() { return std::make_unique<DemoServer>(); }
std::shared_ptr<ext::Host> make_demo_host() { return std::make_shared<DemoHost>(); }

void start_demo(App& app) {
  if (!app.library->history().empty()) return;
  int i = 0;
  for (const Film& f : kFilms) {
    if (++i % 5 != 2) continue;
    media::Entry e;
    e.source = "archive";
    e.id = f.id;
    e.name = f.name;
    e.year = f.year;
    e.rating = f.stars * 2;
    e.duration_s = f.seconds;
    e.image = std::string("https://archive.org/services/img/") + f.id;
    app.library->record(e, f.seconds * (0.15 * i > 0.9 ? 0.6 : 0.15 * i), f.seconds);
    app.library->toggle_favorite(e);
  }
}

}  // namespace zerostream::ui
