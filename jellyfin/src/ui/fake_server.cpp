#include "ui/fake_server.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <map>
#include <mutex>
#include <nlohmann/json.hpp>
#include <thread>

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

    if (r.headers.empty() || r.headers[0].second.find("Token=") == std::string::npos) return {401, "", "", ""};

    if (route == "/UserViews") return ok(page(views_, 0, 100));
    if (route == "/UserItems/Resume") return ok(page(resume_, 0, 20));
    if (route == "/Shows/NextUp") return ok(page(next_up_, 0, 20));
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
        {{"Id", "lib-movies"}, {"Name", "Movies"}, {"Type", "CollectionFolder"}, {"CollectionType", "movies"}, {"IsFolder", true}},
        {{"Id", "lib-shows"}, {"Name", "Shows"}, {"Type", "CollectionFolder"}, {"CollectionType", "tvshows"}, {"IsFolder", true}},
        {{"Id", "lib-music"}, {"Name", "Music"}, {"Type", "CollectionFolder"}, {"CollectionType", "music"}, {"IsFolder", true}},
    };
    for (auto& v : views_) by_id_[v["Id"].get<std::string>()] = v;

    const char* names[] = {"Arrival",       "Blade Runner 2049", "Amélie",          "Coco",     "Dune",
                           "Everything Everywhere All at Once", "Für immer", "Gravity", "Her",   "Inception",
                           "Jojo Rabbit",   "Knives Out",        "La La Land",      "Moonlight", "Nomadland",
                           "Oldboy",        "Parasite",          "千と千尋の神隠し", "Roma",     "Soul"};
    int n = 0;
    for (const char* name : names) {
      ++n;
      json m = {{"Id", "m" + std::to_string(n)}, {"Name", name}, {"Type", "Movie"}, {"MediaType", "Video"},
                {"ParentId", "lib-movies"}, {"TopParentId", "lib-movies"}, {"ProductionYear", 1995 + n},
                {"RunTimeTicks", (90LL + n * 3) * 600000000LL}, {"IsFolder", false},
                {"Overview", std::string(name) + " is a demo film. This text stands in for the plot summary that a real server "
                             "sends, long enough to wrap over several lines on the small screen of the Cardputer Zero."},
                {"UserData", {{"Played", n % 4 == 0}, {"PlaybackPositionTicks", n == 5 ? 1800LL * 10000000 : 0}, {"IsFavorite", n % 6 == 0}}}};
      json added = add(m);
      if (n == 5) resume_.push_back(added);
    }
    // A big library for paging and the scroll bar: "Demo film 001" ... "Demo film 480".
    for (int i = 1; i <= 480; ++i) {
      char nm[32];
      std::snprintf(nm, sizeof(nm), "Zz demo film %03d", i);
      add({{"Id", "mz" + std::to_string(i)}, {"Name", nm}, {"Type", "Movie"}, {"MediaType", "Video"},
           {"ParentId", "lib-movies"}, {"TopParentId", "lib-movies"}, {"ProductionYear", 2000 + i % 25},
           {"RunTimeTicks", 100LL * 600000000LL}, {"IsFolder", false}});
    }

    const char* shows[] = {"Severance", "The Bear", "Dark"};
    int s = 0;
    for (const char* show : shows) {
      ++s;
      const std::string sid = "s" + std::to_string(s);
      add({{"Id", sid}, {"Name", show}, {"Type", "Series"}, {"ParentId", "lib-shows"}, {"TopParentId", "lib-shows"},
           {"IsFolder", true}, {"ProductionYear", 2016 + s}, {"ChildCount", 2},
           {"UserData", {{"UnplayedItemCount", 12}}}});
      for (int season = 1; season <= 2; ++season) {
        const std::string seid = sid + "-se" + std::to_string(season);
        add({{"Id", seid}, {"Name", "Season " + std::to_string(season)}, {"Type", "Season"}, {"ParentId", sid},
             {"TopParentId", "lib-shows"}, {"IndexNumber", season}, {"IsFolder", true}, {"SeriesName", show}, {"ChildCount", 6}});
        for (int ep = 1; ep <= 6; ++ep) {
          json e = add({{"Id", seid + "-e" + std::to_string(ep)}, {"Name", "Episode title " + std::to_string(ep)},
                        {"Type", "Episode"}, {"MediaType", "Video"}, {"ParentId", seid}, {"TopParentId", "lib-shows"},
                        {"SeriesName", show}, {"SeriesId", sid}, {"SeasonId", seid}, {"IndexNumber", ep},
                        {"ParentIndexNumber", season}, {"RunTimeTicks", 45LL * 600000000LL}, {"IsFolder", false},
                        {"Overview", "An episode of the demo series."},
                        {"UserData", {{"Played", season == 1 && ep < 3}, {"PlaybackPositionTicks", 0}}}});
          if (season == 1 && ep == 3) next_up_.push_back(e);
        }
      }
    }

    const char* albums[][2] = {{"Kind of Blue", "Miles Davis"}, {"Random Access Memories", "Daft Punk"}, {"Björk Post", "Björk"}};
    int a = 0;
    for (auto& al : albums) {
      ++a;
      const std::string aid = "a" + std::to_string(a);
      add({{"Id", aid}, {"Name", al[0]}, {"Type", "MusicAlbum"}, {"AlbumArtist", al[1]}, {"ParentId", "lib-music"},
           {"TopParentId", "lib-music"}, {"IsFolder", true}, {"ProductionYear", 1959 + a * 20}, {"ChildCount", 8}});
      for (int t = 1; t <= 8; ++t) {
        add({{"Id", aid + "-t" + std::to_string(t)}, {"Name", "Track number " + std::to_string(t)}, {"Type", "Audio"},
             {"MediaType", "Audio"}, {"ParentId", aid}, {"TopParentId", "lib-music"}, {"Album", al[0]}, {"AlbumArtist", al[1]},
             {"Artists", json::array({al[1]})}, {"IndexNumber", t}, {"RunTimeTicks", (180LL + t * 13) * 10000000LL},
             {"IsFolder", false}});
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
