// Jellyfin: who is watching what, transcodes, library size, disk space and failed tasks.
// "url": "http://jellyfin.lan:8096", "token": an API key (Dashboard > API Keys) or a user's token.
// Only an administrator's token sees every stream, the disks and the tasks.
#include <algorithm>
#include <ctime>
#include <set>

#include "core/format.h"
#include "core/widgets/widgets.h"

namespace labdash::widgets {
namespace {

class Jellyfin : public Widget {
 public:
  using Widget::Widget;

  WidgetState fetch(Http& http) override {
    json info, sessions;
    std::string err;
    if (!get(http, "/System/Info", info, err)) return error_state(err);
    if (!get(http, "/Sessions?activeWithinSeconds=960", sessions, err)) return error_state(err);
    if (std::time(nullptr) - slow_at_ >= 600) load_slow(http);

    WidgetState s;
    s.health = Health::Ok;
    int streams = 0, transcodes = 0;
    double bitrate = 0;
    std::vector<Line> playing;
    if (sessions.is_array()) {
      for (const json& x : sessions) {
        if (!x.is_object() || !x.contains("NowPlayingItem") || !x["NowPlayingItem"].is_object()) continue;
        ++streams;
        const json& item = x["NowPlayingItem"];
        const json play = x.value("PlayState", json::object());
        const json trans = x.contains("TranscodingInfo") && x["TranscodingInfo"].is_object() ? x["TranscodingInfo"] : json::object();
        const bool transcode = fmt::str(play, "PlayMethod") == "Transcode";
        if (transcode) ++transcodes;
        bitrate += fmt::num(trans, "Bitrate");
        std::string title = fmt::str(item, "Name", "?");
        const std::string series = fmt::str(item, "SeriesName");
        if (!series.empty()) {
          title = series + " " + std::to_string(static_cast<int>(fmt::num(item, "ParentIndexNumber"))) + "x" +
                  std::to_string(static_cast<int>(fmt::num(item, "IndexNumber")));
        }
        std::string v = fmt::str(x, "UserName", "?");
        const double total = fmt::num(item, "RunTimeTicks");
        if (total > 0) v += " · " + fmt::percent(fmt::num(play, "PositionTicks") * 100 / total, 0);
        v += fmt::flag(play, "IsPaused") ? " · paused" : transcode ? " · transcode" : " · direct";
        playing.push_back({Health::Ok, title, v});
      }
    }

    s.lines = playing;
    s.highlights = playing;
    s.lines.insert(s.lines.end(), tasks_.begin(), tasks_.end());
    s.lines.insert(s.lines.end(), disks_.begin(), disks_.end());
    for (const Line& l : s.lines) s.health = worst(s.health, l.health);
    if (bitrate > 0) s.lines.push_back({Health::Ok, "transcoding", fmt::rate(bitrate / 8)});
    s.lines.insert(s.lines.end(), counts_.begin(), counts_.end());
    std::string server = fmt::str(info, "Version", "?");
    if (fmt::flag(info, "HasPendingRestart")) server += " · restart pending";
    s.lines.push_back({Health::Ok, fmt::str(info, "ServerName", "Jellyfin"), server});

    s.metric = streams;
    s.metric_label = "Streams";
    s.value = streams == 0 ? "idle" : std::to_string(streams) + (streams == 1 ? " stream" : " streams");
    s.caption = transcodes ? std::to_string(transcodes) + " transcoding" : streams ? "direct play" : summary_;
    if (!tasks_.empty()) s.caption = std::to_string(tasks_.size()) + " failed task" + (tasks_.size() > 1 ? "s" : "");
    if (s.caption.empty()) s.caption = "version " + fmt::str(info, "Version", "?");
    return s;
  }

 private:
  bool get(Http& http, const std::string& path, json& out, std::string& err) {
    HttpRequest r = req("GET", path);
    // Jellyfin 12 only takes this header; X-Emby-Token and api_key are gone.
    r.headers.push_back({"Authorization", "MediaBrowser Token=\"" + cfg_.str("token") + "\""});
    return parse_json(http.request(r), out, err);
  }

  // What changes slowly: library counts, disks (Jellyfin 10.11+) and scheduled tasks. A user's token
  // may not read the last two; they are left out then.
  void load_slow(Http& http) {
    slow_at_ = std::time(nullptr);
    json j;
    std::string err;
    if (get(http, "/Items/Counts", j, err) && j.is_object()) {
      counts_.clear();
      const auto add = [&](const char* key, const char* label) {
        const double n = fmt::num(j, key);
        if (n > 0) counts_.push_back({Health::Ok, label, fmt::text(json(static_cast<long long>(n)))});
      };
      add("MovieCount", "movies");
      add("SeriesCount", "series");
      add("EpisodeCount", "episodes");
      add("SongCount", "songs");
      summary_.clear();
      for (size_t i = 0; i < counts_.size() && i < 2; ++i)
        summary_ += (i ? " · " : "") + counts_[i].value + " " + counts_[i].label;
    }
    if (get(http, "/ScheduledTasks?isHidden=false", j, err) && j.is_array()) {
      tasks_.clear();
      for (const json& t : j) {
        const json last = t.is_object() ? t.value("LastExecutionResult", json::object()) : json::object();
        if (fmt::str(last, "Status") != "Failed") continue;
        const int64_t end = fmt::parse_iso(fmt::str(last, "EndTimeUtc"));
        tasks_.push_back({Health::Warn, fmt::str(t, "Name", "task"),
                          "failed" + (end ? " " + fmt::ago(std::time(nullptr) - end) : std::string())});
      }
    }
    if (get(http, "/System/Info/Storage", j, err) && j.is_object()) {
      disks_.clear();
      std::set<std::string> seen;  // several libraries usually share a disk
      if (j.contains("ProgramDataFolder")) add_disk("server data", j["ProgramDataFolder"], seen);
      if (j.contains("Libraries") && j["Libraries"].is_array()) {
        for (const json& lib : j["Libraries"]) {
          if (!lib.is_object() || !lib.contains("Folders") || !lib["Folders"].is_array()) continue;
          for (const json& f : lib["Folders"]) add_disk(fmt::str(lib, "Name", "library"), f, seen);
        }
      }
    }
  }

  void add_disk(const std::string& name, const json& f, std::set<std::string>& seen) {
    const double used = fmt::num(f, "UsedSpace", -1), avail = fmt::num(f, "FreeSpace", -1);
    if (used < 0 || avail < 0 || used + avail <= 0) return;  // unknown, e.g. a folder that is gone
    if (!seen.insert(fmt::str(f, "DeviceId", fmt::str(f, "Path"))).second) return;
    const double pct = used * 100 / (used + avail);
    disks_.push_back({pct > 90 ? Health::Warn : Health::Ok, "disk " + name,
                      fmt::percent(pct, 0) + " · " + fmt::bytes(avail) + " free"});
  }

  std::vector<Line> counts_, tasks_, disks_;
  std::string summary_;
  int64_t slow_at_ = 0;
};

}  // namespace

std::unique_ptr<Widget> make_jellyfin(const WidgetConfig& cfg, std::string& error) {
  if (cfg.str("url").empty() || cfg.str("token").empty()) {
    error = "jellyfin needs \"url\" and \"token\" (an API key)";
    return nullptr;
  }
  return std::make_unique<Jellyfin>(cfg);
}

}  // namespace labdash::widgets
