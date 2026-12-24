#pragma once

#include <condition_variable>
#include <deque>
#include <functional>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <set>
#include <string>
#include <thread>
#include <vector>

#include "lvgl.h"
#include "net/http.h"

namespace zerostream::ui {

// A picture on the web: a poster, a still or a channel logo.
struct ImageRef {
  std::string url;
  std::vector<std::string> headers;  // "Name: value", some servers want them
  bool contain = false;   // logos: keep the whole picture, letterboxed (posters fill the card)
  uint32_t bg = 0x262626; // around a contained picture and under transparent pixels
  bool valid() const { return !url.empty(); }
  bool operator==(const ImageRef& o) const { return url == o.url && contain == o.contain && bg == o.bg; }
};

// A decoded picture, ready for an lv_image (RGB565, exactly the size asked for).
struct Picture {
  lv_image_dsc_t dsc{};
  std::vector<uint16_t> pixels;
  size_t bytes() const { return pixels.size() * 2 + sizeof(Picture); }
};
using PicturePtr = std::shared_ptr<Picture>;

// Poster art: fetched and decoded on its own thread (so browsing requests never wait behind it),
// newest request first (what is on screen now matters more than what scrolled past), and kept in a
// RAM cache with a byte budget. Every call is on the UI thread except the loader's own work.
class ImageCache {
 public:
  ImageCache(net::Http& http, size_t max_bytes);
  ~ImageCache();
  ImageCache(const ImageCache&) = delete;
  ImageCache& operator=(const ImageCache&) = delete;

  // The picture when it is ready; otherwise asks for it (once) and returns null.
  PicturePtr get(const ImageRef& ref, int w, int h);
  // Moves finished pictures into the cache. Call every loop.
  void pump();
  // Changes whenever new pictures arrive: screens then refresh their cards.
  uint32_t generation() const { return generation_; }
  // Forget everything .
  void clear();
  size_t bytes() const { return bytes_; }

 private:
  struct Request {
    std::string key;
    ImageRef ref;
    int w, h;
  };
  struct Done {
    std::string key;
    PicturePtr picture;  // null: failed
  };
  struct Entry {
    PicturePtr picture;
    std::list<std::string>::iterator lru;
  };
  void loop();
  void evict();

  net::Http& http_;
  size_t max_bytes_;
  size_t bytes_ = 0;
  uint32_t generation_ = 0;
  std::map<std::string, Entry> cache_;
  std::list<std::string> lru_;  // front: most recent
  std::set<std::string> pending_, failed_;

  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<Request> queue_;
  std::vector<Done> done_;
  bool stopping_ = false;
  int epoch_ = 0;  // clear() drops results of older requests
  std::thread thread_;
};

}  // namespace zerostream::ui
