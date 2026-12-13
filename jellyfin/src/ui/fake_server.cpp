#include "ui/fake_server.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>
#include <cmath>

#include "core/picture.h"

namespace finch::ui {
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

std::string lower(std::string s) {
  std::transform(s.begin(), s.end(), s.begin(), ::tolower);
  return s;
}

class FakeServer : public net::Http {
 public:
  FakeServer() { build(); }

  net::HttpResponse send(const net::HttpRequest& r) override {
    // A little latency, so loading states show up like on a real network.
    std::this_thread::sleep_for(std::chrono::milliseconds(60));
    std::lock_guard<std::mutex> lock(mutex_);
    std::string path = r.url;
    const auto scheme = path.find("://");
    if (scheme != std::string::npos) path = path.substr(path.find('/', scheme + 3));
    const std::string route = path.substr(0, path.find('?'));

    if (r.url.find("demo.local") == std::string::npos && r.url.find("demo") == std::string::npos) {
      return {0, "", "Could not resolve host", ""};
    }
    if (route == "/System/Info/Public") return ok({{"ServerName", "Demo server"}, {"Version", "10.10.3"}, {"Id", "demo"}});
    if (route == "/Users/AuthenticateByName") {
      const json b = json::parse(r.body, nullptr, false);
      if (!b.is_object() || b.value("Pw", "") != "demo") return {401, "", "", ""};
      return ok(auth());
    }
    if (route == "/QuickConnect/Initiate") return ok({{"Secret", "s3cr3t"}, {"Code", "482913"}, {"Authenticated", false}});
    if (route == "/QuickConnect/Connect") {
      ++qc_polls_;
      return ok({{"Secret", "s3cr3t"}, {"Code", "482913"}, {"Authenticated", qc_polls_ >= 2}});
    }
    if (route == "/Users/AuthenticateWithQuickConnect") return ok(auth());
    if (r.method == "POST" && route.rfind("/Sessions", 0) == 0) return {204, "", "", ""};
    if (r.method == "DELETE") return {204, "", "", ""};
    if (route.rfind("/UserPlayedItems", 0) == 0 || route.rfind("/UserFavoriteItems", 0) == 0) return ok({});

    if (route.rfind("/Items/", 0) == 0 && route.find("/Images/") != std::string::npos) {
      const std::string id = route.substr(7, route.find("/Images/") - 7);
      const std::string type = route.substr(route.find("/Images/") + 8);
      auto it = by_id_.find(id);
      if (it == by_id_.end()) return {404, "", "", ""};
      const std::string t = it->second.value("Type", "");
      const bool music = t == "MusicAlbum" || t == "Audio" || it->second.value("CollectionType", "") == "music";
      std::this_thread::sleep_for(std::chrono::milliseconds(20));
      return {200, demo_art(id, type, std::atoi(param(r.url, "fillWidth").c_str()), std::atoi(param(r.url, "fillHeight").c_str()),
                            music && type == "Primary"), "", ""};
    }

    if (r.headers.empty() || r.headers[0].second.find("Token=") == std::string::npos) return {401, "", "", ""};

    if (route == "/UserViews") return ok(page(views_, 0, 100));
    if (route == "/UserItems/Resume") return ok(page(resume_, 0, 20));
    if (route == "/Shows/NextUp") {
      const std::string series = param(r.url, "SeriesId");
      std::vector<json> out;
      for (const auto& e : next_up_) {
        if (series.empty() || e.value("SeriesId", "") == series) out.push_back(e);
      }
      return ok(page(out, 0, 20));
    }
    if (route == "/Items/Latest") {
      const std::string parent = param(r.url, "ParentId");
      json arr = json::array();
      for (auto it = all_.rbegin(); it != all_.rend(); ++it) {
        const std::string t = it->value("Type", "");
        if (it->value("ParentId", "") != parent || it->value("Name", "").rfind("Zz", 0) == 0) continue;
        if (t != "Movie" && t != "Series" && t != "MusicAlbum") continue;
        arr.push_back(*it);
        if (arr.size() >= 16) break;
      }
      return ok(arr);
    }
    if (route.rfind("/Items/", 0) == 0 && route.find("/PlaybackInfo") != std::string::npos) {
      return ok({{"PlaySessionId", "demo-session"},
                 {"MediaSources",
                  json::array({{{"Id", "src1"},
                                {"MediaStreams",
                                 json::array({{{"Type", "Video"}, {"Index", 0}},
                                              {{"Type", "Audio"}, {"Index", 1}, {"DisplayTitle", "English - AAC - Stereo"}, {"IsDefault", true}},
                                              {{"Type", "Audio"}, {"Index", 2}, {"DisplayTitle", "Deutsch - AC3 - 5.1"}},
                                              {{"Type", "Subtitle"}, {"Index", 3}, {"DisplayTitle", "English - SRT"}},
                                              {{"Type", "Subtitle"}, {"Index", 4}, {"DisplayTitle", "Español - SRT"}}})}}})}});
    }
    if (route.rfind("/Items/", 0) == 0) {
      const std::string id = route.substr(7);
      auto it = by_id_.find(id);
      if (it == by_id_.end()) return {404, "", "", ""};
      return ok(it->second);
    }
    if (route == "/Items") {
      const std::string parent = param(r.url, "ParentId");
      const std::string types = param(r.url, "IncludeItemTypes");
      const std::string search = lower(param(r.url, "searchTerm"));
      const std::string filters = param(r.url, "Filters");
      const int start = std::atoi(param(r.url, "StartIndex").c_str());
      int limit = std::atoi(param(r.url, "Limit").c_str());
      if (limit <= 0) limit = 100;
      std::vector<json> out;
      for (const auto& item : all_) {
        if (!parent.empty() && item.value("ParentId", "") != parent && item.value("TopParentId", "") != parent) continue;
        if (!parent.empty() && param(r.url, "Recursive") != "true" && item.value("ParentId", "") != parent) continue;
        if (!types.empty() && types.find(item.value("Type", "")) == std::string::npos) continue;
        if (!search.empty() && lower(item.value("Name", "")).find(search) == std::string::npos) continue;
        if (filters == "IsFavorite" && !item["UserData"].value("IsFavorite", false)) continue;
        out.push_back(item);
      }
      return ok(page(out, start, limit));
    }
    return {404, "", "", ""};
  }

 private:
  static net::HttpResponse ok(const json& j) { return {200, j.dump(), "", ""}; }

  static json auth() {
    return {{"AccessToken", "demo-token"}, {"User", {{"Id", "u1"}, {"Name", "demo"}}}};
  }

  static json page(const std::vector<json>& items, int start, int limit) {
    json arr = json::array();
    for (int i = start; i < static_cast<int>(items.size()) && i < start + limit; ++i) arr.push_back(items[static_cast<size_t>(i)]);
    return {{"Items", arr}, {"TotalRecordCount", items.size()}, {"StartIndex", start}};
  }

  json add(json j) {
    if (!j.contains("UserData")) j["UserData"] = {{"Played", false}, {"PlaybackPositionTicks", 0}, {"IsFavorite", false}};
    by_id_[j["Id"].get<std::string>()] = j;
    all_.push_back(j);
    return j;
  }

  void build() {
    views_ = {
        {{"Id", "lib-movies"}, {"Name", "Movies"}, {"Type", "CollectionFolder"}, {"CollectionType", "movies"}, {"IsFolder", true},
         {"ImageTags", {{"Primary", "lm"}}}},
        {{"Id", "lib-shows"}, {"Name", "Shows"}, {"Type", "CollectionFolder"}, {"CollectionType", "tvshows"}, {"IsFolder", true},
         {"ImageTags", {{"Primary", "ls"}}}},
        {{"Id", "lib-music"}, {"Name", "Music"}, {"Type", "CollectionFolder"}, {"CollectionType", "music"}, {"IsFolder", true},
         {"ImageTags", {{"Primary", "lu"}}}},
        {{"Id", "lib-lists"}, {"Name", "Playlists"}, {"Type", "CollectionFolder"}, {"CollectionType", "playlists"}, {"IsFolder", true}},
    };
    for (auto& v : views_) by_id_[v["Id"].get<std::string>()] = v;

    // Made-up titles (the demo shows on store screenshots).
    const char* names[] = {"Arrival at Dawn", "Blue Meridian", "Amélie's Garden", "Copper Sky", "Dune Riders",
                           "Every Little Star", "Für immer jung", "Glass Harbor", "Hollow Pines", "Inland Sea",
                           "June Bug", "Kingfisher", "Last Light", "Moonwalkers", "North of Nowhere",
                           "Orchard Road", "Paper Kites", "星の海", "River Song", "Summer Static",
                           "ليالي القاهرة"};  // Cairo Nights
    int n = 0;
    for (const char* name : names) {
      ++n;
      json m = {{"Id", "m" + std::to_string(n)}, {"Name", name}, {"Type", "Movie"}, {"MediaType", "Video"},
                {"ParentId", "lib-movies"}, {"TopParentId", "lib-movies"}, {"ProductionYear", 1995 + n},
                {"RunTimeTicks", (90LL + n * 3) * 600000000LL}, {"IsFolder", false},
                {"Overview", std::string(name) + " is a demo film. This text stands in for the plot summary that a real server "
                             "sends, long enough to wrap over several lines on the small screen of the Cardputer Zero."},
                {"UserData", {{"Played", n % 4 == 0}, {"PlaybackPositionTicks", (n == 5 || n == 10) ? 1800LL * 10000000 : 0}, {"IsFavorite", n % 6 == 0}}},
                {"ImageTags", {{"Primary", "p" + std::to_string(n)}}}, {"BackdropImageTags", json::array({"b" + std::to_string(n)})},
                {"PrimaryImageAspectRatio", 0.6667}, {"OfficialRating", n % 3 == 0 ? "PG-13" : n % 3 == 1 ? "R" : "PG"},
                {"CommunityRating", 6.4 + (n * 7 % 30) / 10.0},
                {"Genres", n % 2 ? json::array({"Drama", "Science Fiction"}) : json::array({"Comedy", "Romance"})}};
      json added = add(m);
      if (n == 5 || n == 10) resume_.push_back(added);
    }
    // A big library for paging and the scroll bar: "Demo film 001" ... "Demo film 480".
    for (int i = 1; i <= 480; ++i) {
      char nm[32];
      std::snprintf(nm, sizeof(nm), "Zz demo film %03d", i);
      add({{"Id", "mz" + std::to_string(i)}, {"Name", nm}, {"Type", "Movie"}, {"MediaType", "Video"},
           {"ParentId", "lib-movies"}, {"TopParentId", "lib-movies"}, {"ProductionYear", 2000 + i % 25},
           {"RunTimeTicks", 100LL * 600000000LL}, {"IsFolder", false}});
    }

    const char* shows[] = {"Signal Lost", "The Kitchen Line", "Darkwater"};
    int s = 0;
    for (const char* show : shows) {
      ++s;
      const std::string sid = "s" + std::to_string(s);
      add({{"Id", sid}, {"Name", show}, {"Type", "Series"}, {"ParentId", "lib-shows"}, {"TopParentId", "lib-shows"},
           {"IsFolder", true}, {"ProductionYear", 2016 + s}, {"ChildCount", 2}, {"Status", s == 3 ? "Ended" : "Continuing"},
           {"EndDate", "2020-06-27T00:00:00.0000000Z"}, {"OfficialRating", "TV-MA"}, {"CommunityRating", 8.1 + s * 0.2},
           {"Genres", json::array({"Drama", "Mystery"})},
           {"Overview", std::string(show) + " is a demo series. A real server sends the show's summary here."},
           {"ImageTags", {{"Primary", "p" + sid}}}, {"BackdropImageTags", json::array({"b" + sid})},
           {"UserData", {{"UnplayedItemCount", 10}}}});
      for (int season = 1; season <= 2; ++season) {
        const std::string seid = sid + "-se" + std::to_string(season);
        add({{"Id", seid}, {"Name", "Season " + std::to_string(season)}, {"Type", "Season"}, {"ParentId", sid},
             {"TopParentId", "lib-shows"}, {"IndexNumber", season}, {"IsFolder", true}, {"SeriesName", show}, {"SeriesId", sid},
             {"ChildCount", 6}, {"ImageTags", {{"Primary", "p" + seid}}}, {"ParentBackdropItemId", sid},
             {"ParentBackdropImageTags", json::array({"b" + sid})}, {"UserData", {{"UnplayedItemCount", season == 1 ? 4 : 6}}}});
        for (int ep = 1; ep <= 6; ++ep) {
          json e = add({{"Id", seid + "-e" + std::to_string(ep)}, {"Name", "Episode title " + std::to_string(ep)},
                        {"Type", "Episode"}, {"MediaType", "Video"}, {"ParentId", seid}, {"TopParentId", "lib-shows"},
                        {"SeriesName", show}, {"SeriesId", sid}, {"SeasonId", seid}, {"IndexNumber", ep},
                        {"ParentIndexNumber", season}, {"RunTimeTicks", 45LL * 600000000LL}, {"IsFolder", false},
                        {"Overview", "An episode of the demo series. Its summary from the server goes here, over a line or two."},
                        {"ImageTags", {{"Primary", "p" + seid + std::to_string(ep)}}}, {"SeriesPrimaryImageTag", "p" + sid},
                        {"ParentBackdropItemId", sid}, {"ParentBackdropImageTags", json::array({"b" + sid})},
                        {"CommunityRating", 7.5 + ep * 0.1},
                        {"UserData", {{"Played", season == 1 && ep < 3}, {"PlaybackPositionTicks", (season == 1 && ep == 3 && s == 2) ? 900LL * 10000000 : 0}}}});
          if (season == 1 && ep == 3 && s == 2) resume_.push_back(e);
          if (season == 1 && ep == 3) next_up_.push_back(e);
        }
      }
    }

    const char* albums[][2] = {{"Night Tram", "Ella Moreau"}, {"Neon Arcade", "Pixel Kids"}, {"Fjord", "Sól"},
                               {"Blue Hours", "The Quartet"}, {"Glacier", "Sól"}, {"Static Bloom", "Pixel Kids"}};
    int a = 0;
    for (auto& al : albums) {
      ++a;
      const std::string aid = "a" + std::to_string(a);
      add({{"Id", aid}, {"Name", al[0]}, {"Type", "MusicAlbum"}, {"AlbumArtist", al[1]}, {"ParentId", "lib-music"},
           {"TopParentId", "lib-music"}, {"IsFolder", true}, {"ProductionYear", 1957 + a * 8}, {"ChildCount", 8},
           {"ImageTags", {{"Primary", "p" + aid}}}});
      for (int t = 1; t <= 8; ++t) {
        add({{"Id", aid + "-t" + std::to_string(t)}, {"Name", "Track number " + std::to_string(t)}, {"Type", "Audio"},
             {"MediaType", "Audio"}, {"ParentId", aid}, {"TopParentId", "lib-music"}, {"Album", al[0]}, {"AlbumArtist", al[1]},
             {"Artists", json::array({al[1]})}, {"IndexNumber", t}, {"RunTimeTicks", (180LL + t * 13) * 10000000LL},
             {"IsFolder", false}, {"AlbumId", aid}, {"AlbumPrimaryImageTag", "p" + aid}});
      }
    }
  }

  std::mutex mutex_;
  std::vector<json> views_, all_, resume_, next_up_;
  std::map<std::string, json> by_id_;
  int qc_polls_ = 0;
};

}  // namespace

std::unique_ptr<net::Http> make_fake_server() { return std::make_unique<FakeServer>(); }

}  // namespace finch::ui
