#include "core/downloads.h"

#include <sys/statvfs.h>

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <nlohmann/json.hpp>
#include <sstream>

#include "core/text.h"

namespace podshelf {

namespace fs = std::filesystem;
using nlohmann::json;

namespace {

const char* status_name(Download::Status s) {
  switch (s) {
    case Download::Status::Queued: return "queued";
    case Download::Status::Active: return "queued";  // a running download starts over as queued
    case Download::Status::Done: return "done";
    case Download::Status::Failed: return "failed";
  }
  return "queued";
}

Download::Status status_from(const std::string& s) {
  if (s == "done") return Download::Status::Done;
  if (s == "failed") return Download::Status::Failed;
  return Download::Status::Queued;
}

// A file or folder name that works on any disk: no slashes or odd characters, not too long.
std::string safe_name(const std::string& in, size_t max_bytes) {
  std::string out;
  for (unsigned char c : in) {
    if (c < 0x20 || c == '/' || c == '\\' || c == ':' || c == '*' || c == '?' || c == '"' || c == '<' ||
        c == '>' || c == '|') {
      out += '_';
    } else {
      out += static_cast<char>(c);
    }
  }
  out = trim(out);
  while (!out.empty() && out.front() == '.') out.erase(out.begin());
  if (out.size() > max_bytes) {
    size_t cut = max_bytes;
    while (cut > 0 && (static_cast<unsigned char>(out[cut]) & 0xC0) == 0x80) --cut;  // keep UTF-8 whole
    out = trim(out.substr(0, cut));
  }
  return out.empty() ? "Untitled" : out;
}

std::string extension_for(const Episode& ep) {
  std::string path = to_lower(ep.audio_url.substr(0, ep.audio_url.find_first_of("?#")));
  const auto slash = path.rfind('/');
  const auto dot = path.rfind('.');
  if (dot != std::string::npos && (slash == std::string::npos || dot > slash)) {
    const std::string ext = path.substr(dot);
    for (const char* ok : {".mp3", ".m4a", ".aac", ".ogg", ".opus", ".oga", ".flac", ".wav", ".mp4", ".m4b"}) {
      if (ext == ok) return ext;
    }
  }
  if (ep.mime.find("mp4") != std::string::npos || ep.mime.find("m4a") != std::string::npos) return ".m4a";
  if (ep.mime.find("ogg") != std::string::npos) return ".ogg";
  if (ep.mime.find("opus") != std::string::npos) return ".opus";
  if (ep.mime.find("aac") != std::string::npos) return ".aac";
  return ".mp3";
}

json to_json(const Download& d) {
  return json{{"status", status_name(d.status)},
              {"guid", d.guid},
              {"feed_url", d.feed_url},
              {"show", d.show},
              {"title", d.title},
              {"audio_url", d.audio_url},
              {"file", d.file},
              {"published", d.published},
              {"duration", d.duration},
              {"bytes", d.bytes},
              {"total", d.total},
              {"error", d.error},
              {"added", d.added}};
}

Download from_json(const json& j) {
  Download d;
  d.status = status_from(j.value("status", "queued"));
  d.guid = j.value("guid", "");
  d.feed_url = j.value("feed_url", "");
  d.show = j.value("show", "");
  d.title = j.value("title", "");
  d.audio_url = j.value("audio_url", "");
  d.file = j.value("file", "");
  d.published = j.value("published", static_cast<std::time_t>(0));
  d.duration = j.value("duration", 0.0);
  d.bytes = j.value("bytes", static_cast<uint64_t>(0));
  d.total = j.value("total", static_cast<uint64_t>(0));
  d.error = j.value("error", "");
  d.added = j.value("added", static_cast<std::time_t>(0));
  return d;
}

uint64_t file_size(const std::string& path) {
  std::error_code ec;
  const auto n = fs::file_size(path, ec);
  return ec ? 0 : static_cast<uint64_t>(n);
}

void delete_file(const std::string& path) {
  if (path.empty()) return;
  std::error_code ec;
  fs::remove(path, ec);
  fs::remove(path + ".part", ec);
  // Remove the show's folder once it is empty.
  const fs::path parent = fs::path(path).parent_path();
  if (fs::is_empty(parent, ec) && !ec) fs::remove(parent, ec);
}

}  // namespace

Episode Download::episode() const {
  Episode e;
  e.guid = guid;
  e.title = title;
  e.audio_url = audio_url;
  e.published = published;
  e.duration = duration;
  e.size = total;
  return e;
}

Podcast Download::podcast() const {
  Podcast p;
  p.feed_url = feed_url;
  p.title = show;
  return p;
}

std::string Downloads::default_dir() {
  if (const char* d = std::getenv("PODSHELF_DOWNLOADS"); d && *d) return d;
  if (const char* x = std::getenv("XDG_DATA_HOME"); x && *x) return std::string(x) + "/podshelf/downloads";
  const char* home = std::getenv("HOME");
  return std::string(home && *home ? home : "/tmp") + "/.local/share/podshelf/downloads";
}

Downloads::Downloads(Http& http, std::string dir) : http_(http), dir_(std::move(dir)) {}

Downloads::~Downloads() { stop(); }

void Downloads::start() {
  std::lock_guard<std::mutex> lock(mu_);
  if (started_) return;
  started_ = true;
  stopping_ = false;
  load();
  thread_ = std::thread([this] { loop(); });
}

void Downloads::stop() {
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (!started_) return;
    stopping_ = true;
    cancel_active_ = true;
  }
  cv_.notify_all();
  if (thread_.joinable()) thread_.join();
  std::lock_guard<std::mutex> lock(mu_);
  started_ = false;
  save_locked();
}

void Downloads::load() {
  items_.clear();
  std::ifstream in(dir_ + "/downloads.json");
  if (!in) return;
  std::stringstream ss;
  ss << in.rdbuf();
  const json j = json::parse(ss.str(), nullptr, false);
  if (j.is_discarded() || !j.contains("downloads") || !j["downloads"].is_array()) return;
  for (const auto& e : j["downloads"]) {
    Download d = from_json(e);
    if (d.guid.empty() || d.file.empty()) continue;
    if (d.done()) {
      // A file deleted by hand is no longer downloaded.
      d.bytes = file_size(d.file);
      if (d.bytes == 0) continue;
    } else {
      d.bytes = file_size(d.file + ".part");
    }
    items_.push_back(std::move(d));
  }
}

void Downloads::save_locked() const {
  std::error_code ec;
  fs::create_directories(dir_, ec);
  json j;
  j["version"] = 1;
  j["downloads"] = json::array();
  for (const auto& d : items_) j["downloads"].push_back(to_json(d));
  const std::string path = dir_ + "/downloads.json";
  {
    std::ofstream out(path + ".tmp", std::ios::trunc);
    if (!out) return;
    out << j.dump(1);
    if (!out) return;
  }
  std::rename((path + ".tmp").c_str(), path.c_str());
}

std::string Downloads::file_for(const Podcast& podcast, const Episode& ep) const {
  char tag[16];
  std::snprintf(tag, sizeof tag, "%06zx", std::hash<std::string>{}(podcast.feed_url + "\n" + ep.guid) & 0xFFFFFF);
  const std::string show = safe_name(podcast.title.empty() ? "Podcast" : podcast.title, 60);
  const std::string title = safe_name(ep.title, 80);
  return dir_ + "/" + show + "/" + title + " [" + tag + "]" + extension_for(ep);
}

bool Downloads::enqueue(const Podcast& podcast, const Episode& ep) {
  if (ep.audio_url.empty() || ep.guid.empty()) return false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& d : items_) {
      if (d.guid != ep.guid) continue;
      if (d.status != Download::Status::Failed) return false;
      d.status = Download::Status::Queued;
      d.error.clear();
      save_locked();
      touch();
      cv_.notify_all();
      return true;
    }
    Download d;
    d.guid = ep.guid;
    d.feed_url = podcast.feed_url;
    d.show = podcast.title;
    d.title = ep.title;
    d.audio_url = ep.audio_url;
    d.file = file_for(podcast, ep);
    d.published = ep.published;
    d.duration = ep.duration;
    d.total = ep.size;
    d.added = std::time(nullptr);
    items_.push_back(std::move(d));
    save_locked();
  }
  touch();
  cv_.notify_all();
  return true;
}

void Downloads::remove(const std::string& guid) {
  std::string file;
  {
    std::lock_guard<std::mutex> lock(mu_);
    if (guid == active_) {
      cancel_active_ = true;  // the thread deletes the part file and the entry
      return;
    }
    for (auto it = items_.begin(); it != items_.end(); ++it) {
      if (it->guid == guid) {
        file = it->file;
        items_.erase(it);
        break;
      }
    }
    save_locked();
  }
  delete_file(file);
  touch();
}

int Downloads::remove_show(const std::string& feed_url) {
  std::vector<std::string> guids;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto& d : items_) {
      if (d.feed_url == feed_url) guids.push_back(d.guid);
    }
  }
  for (const auto& g : guids) remove(g);
  return static_cast<int>(guids.size());
}

void Downloads::retry(const std::string& guid) {
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& d : items_) {
      if (d.guid == guid && d.status == Download::Status::Failed) {
        d.status = Download::Status::Queued;
        d.error.clear();
      }
    }
    save_locked();
  }
  touch();
  cv_.notify_all();
}

void Downloads::retry_failed() {
  bool any = false;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (auto& d : items_) {
      if (d.status == Download::Status::Failed) {
        d.status = Download::Status::Queued;
        d.error.clear();
        any = true;
      }
    }
    if (any) save_locked();
  }
  if (any) {
    touch();
    cv_.notify_all();
  }
}

void Downloads::cancel_all() {
  std::vector<std::string> guids;
  {
    std::lock_guard<std::mutex> lock(mu_);
    for (const auto& d : items_) {
      if (!d.done()) guids.push_back(d.guid);
    }
  }
  for (const auto& g : guids) remove(g);
}

std::optional<Download> Downloads::get(const std::string& guid) const {
  std::lock_guard<std::mutex> lock(mu_);
  for (const auto& d : items_) {
    if (d.guid == guid) return d;
  }
  return std::nullopt;
}

std::string Downloads::local_file(const std::string& guid) const {
  std::lock_guard<std::mutex> lock(mu_);
  for (const auto& d : items_) {
    if (d.guid == guid && d.done()) {
      std::error_code ec;
      return fs::exists(d.file, ec) ? d.file : std::string();
    }
  }
  return {};
}

std::vector<Download> Downloads::list() const {
  std::vector<Download> out;
  {
    std::lock_guard<std::mutex> lock(mu_);
    out = items_;
  }
  auto rank = [](const Download& d) {
    switch (d.status) {
      case Download::Status::Active: return 0;
      case Download::Status::Queued: return 1;
      case Download::Status::Failed: return 2;
      case Download::Status::Done: return 3;
    }
    return 3;
  };
  std::stable_sort(out.begin(), out.end(), [&](const Download& a, const Download& b) {
    if (rank(a) != rank(b)) return rank(a) < rank(b);
    if (a.done()) return a.published > b.published;
    return false;  // the queue keeps its order
  });
  return out;
}

uint64_t Downloads::used_bytes() const {
  std::lock_guard<std::mutex> lock(mu_);
  uint64_t n = 0;
  for (const auto& d : items_) n += d.bytes;
  return n;
}

uint64_t Downloads::free_bytes() const {
  std::error_code ec;
  fs::create_directories(dir_, ec);
  struct statvfs s {};
  if (::statvfs(dir_.c_str(), &s) != 0) return 0;
  return static_cast<uint64_t>(s.f_bavail) * static_cast<uint64_t>(s.f_frsize);
}

int Downloads::pending() const {
  std::lock_guard<std::mutex> lock(mu_);
  int n = 0;
  for (const auto& d : items_) {
    if (d.status == Download::Status::Queued || d.status == Download::Status::Active) ++n;
  }
  return n;
}

void Downloads::loop() {
  for (;;) {
    Download job;
    {
      std::unique_lock<std::mutex> lock(mu_);
      cv_.wait(lock, [this] {
        if (stopping_) return true;
        for (const auto& d : items_) {
          if (d.status == Download::Status::Queued) return true;
        }
        return false;
      });
      if (stopping_) return;
      for (auto& d : items_) {
        if (d.status == Download::Status::Queued) {
          d.status = Download::Status::Active;
          job = d;
          break;
        }
      }
      active_ = job.guid;
      cancel_active_ = false;
    }
    touch();

    std::string error;
    bool ok = false;
    const uint64_t free = free_bytes();
    const uint64_t have = file_size(job.file + ".part");
    const uint64_t need = job.total > have ? job.total - have : 0;
    if (free < kReserveBytes + need) {
      error = "Not enough free space (" + format_bytes(free) + " free)";
    } else {
      std::error_code ec;
      fs::create_directories(fs::path(job.file).parent_path(), ec);
      uint64_t last_bytes = 0;
      const Http::Progress progress = [this, &last_bytes](uint64_t done, uint64_t total) {
        std::lock_guard<std::mutex> lock(mu_);
        if (cancel_active_) return false;
        for (auto& d : items_) {
          if (d.guid == active_) {
            d.bytes = done;
            if (total > 0) d.total = total;
          }
        }
        // Redraw about every 64 KB, not on every callback.
        if (done - last_bytes >= 65536 || done < last_bytes) {
          last_bytes = done;
          ++generation_;
        }
        return true;
      };
      const HttpResponse r = http_.download(job.audio_url, job.file + ".part", progress);
      if (r.ok()) {
        std::rename((job.file + ".part").c_str(), job.file.c_str());
        ok = true;
      } else {
        error = r.status == 0 ? (r.error.empty() ? "Could not connect" : r.error) : describe_failure(r);
        if (r.status != 0) fs::remove(job.file + ".part", ec);  // an error page, not audio
      }
    }

    std::string drop;
    {
      std::lock_guard<std::mutex> lock(mu_);
      const bool cancelled = cancel_active_;
      active_.clear();
      cancel_active_ = false;
      for (auto it = items_.begin(); it != items_.end(); ++it) {
        if (it->guid != job.guid) continue;
        if (cancelled && !stopping_) {
          drop = it->file;
          items_.erase(it);
        } else if (ok) {
          it->status = Download::Status::Done;
          it->bytes = file_size(it->file);
          it->total = it->bytes;
          it->error.clear();
        } else if (stopping_) {
          it->status = Download::Status::Queued;  // carries on next time
        } else {
          it->status = Download::Status::Failed;
          it->error = error;
        }
        break;
      }
      save_locked();
    }
    delete_file(drop);
    touch();
  }
}

std::string format_bytes(uint64_t bytes) {
  char buf[32];
  const double b = static_cast<double>(bytes);
  if (b >= 1024.0 * 1024 * 1024) {
    std::snprintf(buf, sizeof buf, "%.1f GB", b / (1024.0 * 1024 * 1024));
  } else if (b >= 1024.0 * 1024) {
    std::snprintf(buf, sizeof buf, "%.0f MB", b / (1024.0 * 1024));
  } else if (b >= 1024.0) {
    std::snprintf(buf, sizeof buf, "%.0f KB", b / 1024.0);
  } else {
    std::snprintf(buf, sizeof buf, "%llu B", static_cast<unsigned long long>(bytes));
  }
  return buf;
}

uint64_t estimate_size(const Episode& ep) {
  if (ep.size > 0) return ep.size;
  if (ep.duration > 0) return static_cast<uint64_t>(ep.duration * 16000.0);
  return 30ull * 1024 * 1024;  // a typical half-hour episode
}

}  // namespace podshelf
