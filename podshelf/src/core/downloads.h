#pragma once

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <ctime>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/http.h"
#include "core/models.h"

namespace podshelf {

// One episode saved (or being saved) on the device for listening offline.
struct Download {
  enum class Status { Queued, Active, Done, Failed };
  Status status = Status::Queued;
  std::string guid;
  std::string feed_url;
  std::string show;        // podcast title
  std::string title;       // episode title
  std::string audio_url;
  std::string file;        // absolute path of the audio file (".part" while downloading)
  std::time_t published = 0;
  double duration = 0;
  uint64_t bytes = 0;      // in the file so far
  uint64_t total = 0;      // expected size, 0 when unknown
  std::string error;       // why it failed
  std::time_t added = 0;

  bool done() const { return status == Status::Done; }
  // 0..1 while downloading, -1 when the size is unknown.
  double fraction() const { return total > 0 ? static_cast<double>(bytes) / static_cast<double>(total) : -1; }
  Episode episode() const;
  Podcast podcast() const;
};

// Downloads episodes one at a time on its own thread and remembers them in downloads.json, next to
// the audio files. Every method may be called from any thread.
class Downloads {
 public:
  // Where downloads go: $PODSHELF_DOWNLOADS, else $XDG_DATA_HOME/podshelf/downloads, else
  // ~/.local/share/podshelf/downloads.
  static std::string default_dir();

  Downloads(Http& http, std::string dir = default_dir());
  ~Downloads();

  // Reads downloads.json and starts the download thread. Unfinished downloads carry on.
  void start();
  void stop();
  const std::string& dir() const { return dir_; }

  // Adds an episode to the queue. False when it is already downloaded or queued.
  bool enqueue(const Podcast& podcast, const Episode& episode);
  // Stops and forgets a queued or running download, or deletes a downloaded file.
  void remove(const std::string& guid);
  // Removes every download of one show; returns how many.
  int remove_show(const std::string& feed_url);
  // Puts a failed download back in the queue.
  void retry(const std::string& guid);
  void retry_failed();
  // Stops every download that has not finished.
  void cancel_all();

  std::optional<Download> get(const std::string& guid) const;
  // The audio file of a finished download, empty when there is none.
  std::string local_file(const std::string& guid) const;
  // Running first, then queued, then failed, then finished (newest episode first).
  std::vector<Download> list() const;

  uint64_t used_bytes() const;    // finished files
  uint64_t free_bytes() const;    // free space on the disk that holds dir()
  int pending() const;            // queued + running
  // Changes whenever anything above changes, so screens know when to redraw.
  unsigned generation() const { return generation_.load(); }

  // Keep this much free when downloading.
  static constexpr uint64_t kReserveBytes = 200ull * 1024 * 1024;

 private:
  void loop();
  void save_locked() const;
  void load();
  std::string file_for(const Podcast& podcast, const Episode& episode) const;
  void touch() { ++generation_; }

  Http& http_;
  std::string dir_;
  mutable std::mutex mu_;
  std::condition_variable cv_;
  std::vector<Download> items_;
  std::string active_;            // guid of the running download
  bool cancel_active_ = false;
  bool stopping_ = false;
  bool started_ = false;
  std::thread thread_;
  std::atomic<unsigned> generation_{1};
};

// "1.2 GB", "340 MB", "12 KB".
std::string format_bytes(uint64_t bytes);

// A rough size for an episode when the feed does not give one: 128 kbit/s for its length.
uint64_t estimate_size(const Episode& episode);

}  // namespace podshelf
