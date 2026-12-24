#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace zlc::media {

enum class Kind { Video, Audio, Stream, Playlist, Subtitle, Folder, Other };

// One thing in a list: a file, a folder, a channel or a link.
struct Item {
  Kind kind = Kind::Other;
  std::string url;    // a full path, or an address with a scheme
  std::string title;  // what the list shows
  std::string group;  // the category of a channel
  std::string logo;   // address of a channel's logo
  std::string user_agent, referrer;  // some channels ask for them
  double duration_s = 0;
  uint64_t size = 0;
  int64_t mtime = 0;

  bool local() const { return !url.empty() && url[0] == '/'; }
  bool playable() const { return kind == Kind::Video || kind == Kind::Audio || kind == Kind::Stream; }
};

using ItemList = std::shared_ptr<const std::vector<Item>>;

}  // namespace zlc::media
