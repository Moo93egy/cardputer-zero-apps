#include "core/state.h"

#include <sys/stat.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <sstream>
#include <thread>

namespace podshelf {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

json podcast_to_json(const Podcast& p) {
  json j{{"feed_url", p.feed_url}, {"title", p.title}, {"author", p.author}, {"artwork_url", p.artwork_url}};
  if (p.auto_download) j["auto_download"] = true;
  if (p.auto_seen) j["auto_seen"] = p.auto_seen;
  return j;
}

Podcast podcast_from_json(const json& j) {
  Podcast p;
  p.feed_url = j.value("feed_url", "");
  p.title = j.value("title", "");
  p.author = j.value("author", "");
  p.artwork_url = j.value("artwork_url", "");
  p.auto_download = j.value("auto_download", false);
  p.auto_seen = j.value("auto_seen", static_cast<std::time_t>(0));
  return p;
}

json item_to_json(const PlayItem& i) {
  return json{{"source", i.source == PlayItem::Source::Abs ? "abs" : "podcast"},
              {"id", i.id},
              {"episode_id", i.episode_id},
              {"title", i.title},
              {"subtitle", i.subtitle},
              {"feed_url", i.feed_url},
              {"audio_url", i.audio_url},
              {"duration", i.duration}};
}

PlayItem item_from_json(const json& j) {
  PlayItem i;
  i.source = j.value("source", "podcast") == "abs" ? PlayItem::Source::Abs : PlayItem::Source::Podcast;
  i.id = j.value("id", "");
  i.episode_id = j.value("episode_id", "");
  i.title = j.value("title", "");
  i.subtitle = j.value("subtitle", "");
  i.feed_url = j.value("feed_url", "");
  i.audio_url = j.value("audio_url", "");
  i.duration = j.value("duration", 0.0);
  return i;
}

}  // namespace

bool is_finished(double position, double duration) {
  if (duration <= 0) return false;
  return position >= duration - 60 || position >= duration * 0.97;
}

std::string State::default_dir() {
  if (const char* h = std::getenv("PODSHELF_HOME"); h && *h) return h;
  if (const char* x = std::getenv("XDG_CONFIG_HOME"); x && *x) return std::string(x) + "/podshelf";
  const char* home = std::getenv("HOME");
  return std::string(home && *home ? home : "/tmp") + "/.config/podshelf";
}

State::State(std::string dir) : dir_(std::move(dir)) {}

bool State::load() {
  std::ifstream in(dir_ + "/state.json");
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  const json j = json::parse(ss.str(), nullptr, false);
  if (j.is_discarded() || !j.is_object()) return false;

  subs_.clear();
  if (j.contains("subscriptions") && j["subscriptions"].is_array()) {
    for (const auto& s : j["subscriptions"]) {
      Podcast p = podcast_from_json(s);
      if (!p.feed_url.empty()) subs_.push_back(std::move(p));
    }
  }
  progress_.clear();
  if (j.contains("progress") && j["progress"].is_object()) {
    for (auto it = j["progress"].begin(); it != j["progress"].end(); ++it) {
      EpisodeProgress p;
      p.position = it.value().value("position", 0.0);
      p.duration = it.value().value("duration", 0.0);
      p.played = it.value().value("played", false);
      p.updated = it.value().value("updated", static_cast<std::time_t>(0));
      progress_[it.key()] = p;
    }
  }
  last_.reset();
  if (j.contains("last_played") && j["last_played"].is_object()) last_ = item_from_json(j["last_played"]);
  if (j.contains("settings") && j["settings"].is_object()) {
    const auto& s = j["settings"];
    settings_.skip_back = s.value("skip_back", settings_.skip_back);
    settings_.skip_forward = s.value("skip_forward", settings_.skip_forward);
    settings_.speed = s.value("speed", settings_.speed);
    settings_.volume = s.value("volume", settings_.volume);
    settings_.auto_keep = s.value("auto_keep", settings_.auto_keep);
    settings_.delete_finished = s.value("delete_finished", settings_.delete_finished);
  }
  if (j.contains("audiobookshelf") && j["audiobookshelf"].is_object()) {
    const auto& a = j["audiobookshelf"];
    abs_.server = a.value("server", "");
    abs_.username = a.value("username", "");
    abs_.access_token = a.value("access_token", "");
    abs_.refresh_token = a.value("refresh_token", "");
    abs_.api_key = a.value("api_key", "");
  }
  return true;
}

bool State::save() const {
  std::error_code ec;
  fs::create_directories(dir_, ec);
  json j;
  j["version"] = 1;
  j["subscriptions"] = json::array();
  for (const auto& p : subs_) j["subscriptions"].push_back(podcast_to_json(p));
  j["progress"] = json::object();
  for (const auto& [guid, p] : progress_) {
    j["progress"][guid] = {{"position", p.position}, {"duration", p.duration}, {"played", p.played}, {"updated", p.updated}};
  }
  if (last_) j["last_played"] = item_to_json(*last_);
  j["settings"] = {{"skip_back", settings_.skip_back},
                   {"skip_forward", settings_.skip_forward},
                   {"speed", settings_.speed},
                   {"volume", settings_.volume},
                   {"auto_keep", settings_.auto_keep},
                   {"delete_finished", settings_.delete_finished}};
  j["audiobookshelf"] = {{"server", abs_.server},
                         {"username", abs_.username},
                         {"access_token", abs_.access_token},
                         {"refresh_token", abs_.refresh_token},
                         {"api_key", abs_.api_key}};
  const std::string path = dir_ + "/state.json";
  const std::string tmp = path + ".tmp";
  {
    std::ofstream out(tmp, std::ios::trunc);
    if (!out) return false;
    out << j.dump(1);
    if (!out) return false;
  }
  chmod(tmp.c_str(), 0600);  // holds the Audiobookshelf tokens
  return std::rename(tmp.c_str(), path.c_str()) == 0;
}

bool State::is_subscribed(const std::string& feed_url) const {
  for (const auto& p : subs_) {
    if (p.feed_url == feed_url) return true;
  }
  return false;
}

void State::subscribe(const Podcast& p) {
  if (!is_subscribed(p.feed_url)) subs_.push_back(p);
}

void State::unsubscribe(const std::string& feed_url) {
  for (auto it = subs_.begin(); it != subs_.end(); ++it) {
    if (it->feed_url == feed_url) {
      subs_.erase(it);
      return;
    }
  }
}

void State::set_auto_download(const std::string& feed_url, bool on, std::time_t seen) {
  for (auto& s : subs_) {
    if (s.feed_url == feed_url) {
      s.auto_download = on;
      s.auto_seen = seen;
    }
  }
}

const Podcast* State::subscription(const std::string& feed_url) const {
  for (const auto& s : subs_) {
    if (s.feed_url == feed_url) return &s;
  }
  return nullptr;
}

void State::update_subscription(const Podcast& p) {
  for (auto& s : subs_) {
    if (s.feed_url == p.feed_url) {
      if (!p.title.empty()) s.title = p.title;
      if (!p.author.empty()) s.author = p.author;
      if (!p.artwork_url.empty()) s.artwork_url = p.artwork_url;
    }
  }
}

EpisodeProgress State::progress(const std::string& guid) const {
  auto it = progress_.find(guid);
  return it == progress_.end() ? EpisodeProgress{} : it->second;
}

void State::set_progress(const std::string& guid, double position, double duration) {
  EpisodeProgress& p = progress_[guid];
  p.position = position;
  if (duration > 0) p.duration = duration;
  if (is_finished(position, p.duration)) p.played = true;
  p.updated = std::time(nullptr);
}

void State::set_played(const std::string& guid, bool played) {
  EpisodeProgress& p = progress_[guid];
  p.played = played;
  if (!played) p.position = 0;
  p.updated = std::time(nullptr);
}

std::string State::feed_cache_path(const std::string& feed_url) const {
  char name[32];
  std::snprintf(name, sizeof name, "%016zx.xml", std::hash<std::string>{}(feed_url));
  return dir_ + "/feeds/" + name;
}

bool State::read_feed_cache(const std::string& feed_url, std::string& xml) const {
  std::ifstream in(feed_cache_path(feed_url), std::ios::binary);
  if (!in) return false;
  std::stringstream ss;
  ss << in.rdbuf();
  xml = ss.str();
  return !xml.empty();
}

void State::write_feed_cache(const std::string& feed_url, const std::string& xml) const {
  std::error_code ec;
  fs::create_directories(dir_ + "/feeds", ec);
  const std::string path = feed_cache_path(feed_url);
  // A temporary name of its own: the feed refresh and an open podcast can write at the same time.
  const std::string tmp = path + "." + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id())) + ".tmp";
  std::ofstream out(tmp, std::ios::binary | std::ios::trunc);
  if (!out) return;
  out << xml;
  out.close();
  std::rename(tmp.c_str(), path.c_str());
}

}  // namespace podshelf
