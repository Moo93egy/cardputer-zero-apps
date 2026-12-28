// The one folder that devices see, and the list of what went in and out of it.
#pragma once

#include <cstdint>
#include <deque>
#include <nlohmann/json.hpp>
#include <string>
#include <vector>

#include "box/config.h"

namespace sitebox {

class Files {
 public:
  struct Item {
    std::string name;
    bool folder = false;
    uint64_t size = 0;
    int64_t time = 0;
  };
  explicit Files(std::string dir);
  ~Files();
  Files(const Files&) = delete;
  Files& operator=(const Files&) = delete;

  const std::string& dir() const { return dir_; }
  // A device's path to one inside the folder ("a/b.cfg"; "" is the folder). `from` is where the device stands.
  // False: it leads out of the folder or to a hidden file.
  static bool resolve(const std::string& path, const std::string& from, std::string& out);

  int open_read(const std::string& path, uint64_t& size, std::string& error) const;
  // Writes to a hidden file first; finish() puts it in place, so nobody reads half a file.
  int begin_store(const std::string& path, Store allowed, std::string& part, std::string& error) const;
  bool finish_store(int fd, const std::string& part, const std::string& path, Store allowed, std::string& error) const;  // closes fd
  void abort_store(int fd, const std::string& part) const;                                                               // closes fd
  bool room_for(uint64_t bytes) const;  // keeps some space on the card free

  bool list(const std::string& path, std::vector<Item>& out) const;
  bool stat(const std::string& path, Item& out) const;
  bool remove(const std::string& path, std::string& error) const;  // a file, or an empty folder
  bool make_folder(const std::string& path, std::string& error) const;
  bool rename(const std::string& from, const std::string& to, Store allowed, std::string& error) const;
  void clean() const;  // half files of a run that ended early

 private:
  int open_in(const std::string& path, int flags, int mode = 0) const;
  int parent(const std::string& path, std::string& name) const;  // a descriptor of the folder it is in
  std::string dir_;
  int root_ = -1;
};

class Transfers {
 public:
  struct Item {
    uint64_t id = 0;
    const char* way = "";  // "TFTP", "FTP"
    uint32_t ip = 0;
    std::string name, error;
    bool store = false;  // the device writes
    uint64_t bytes = 0, size = 0;
    int64_t time = 0;    // unix
    int state = 0;        // 0 running, 1 done, 2 failed
  };
  uint64_t begin(const char* way, uint32_t ip, const std::string& name, bool store, uint64_t size, int64_t unix_now);
  void progress(uint64_t id, uint64_t bytes);
  void end(uint64_t id, const std::string& error);  // "": done
  nlohmann::json json() const;  // newest first
  int running() const;

 private:
  Item* find(uint64_t id);
  std::deque<Item> items_;
  uint64_t next_ = 1;
};

}  // namespace sitebox
