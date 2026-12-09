#pragma once

#include <string>

namespace finch::store {

enum class Quality { Low = 0, Medium = 1, High = 2 };

struct Config {
  std::string device_id;
  std::string server_url;
  std::string server_name;
  std::string token;
  std::string user_id;
  std::string user_name;
  Quality quality = Quality::Medium;
  int volume = 80;
  bool signed_in() const { return !server_url.empty() && !token.empty() && !user_id.empty(); }
};

// The folder for settings, logs and crash reports: $FINCH_HOME, else $HOME/.config/finch, else the
// home folder of the user from the password database, else /tmp/finch. Created if missing.
std::string config_dir();

// Loads config.json. A missing file gives defaults; a damaged one gives defaults and sets `damaged`.
Config load(const std::string& dir, bool* damaged);

// Writes config.json atomically (temp file, fsync, rename), mode 0600 (it holds the token).
bool save(const std::string& dir, const Config& c);

}  // namespace finch::store
