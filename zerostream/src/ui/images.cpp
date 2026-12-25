#include "ui/images.h"

#include "core/log.h"
#include "src/misc/cache/instance/lv_image_cache.h"
#include "src/misc/cache/instance/lv_image_header_cache.h"
#include "core/picture.h"

namespace zerostream::ui {
namespace {

constexpr size_t kMaxQueue = 40;

// LVGL caches decoded images and headers by source pointer: forget ours before the memory goes.
void drop(const lv_image_dsc_t* dsc) {
  lv_image_cache_drop(dsc);
  lv_image_header_cache_drop(dsc);
}

std::string make_key(const ImageRef& r, int w, int h) {
  return r.url + (r.contain ? "#c" + std::to_string(r.bg) : "") + "@" + std::to_string(w) + "x" + std::to_string(h);
}

}  // namespace

ImageCache::ImageCache(net::Http& http, size_t max_bytes) : http_(http), max_bytes_(max_bytes) {
  thread_ = std::thread([this] { loop(); });
}

ImageCache::~ImageCache() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_ = true;
    queue_.clear();
  }
  wake_.notify_all();
  if (thread_.joinable()) thread_.join();
  for (auto& [key, e] : cache_) drop(&e.picture->dsc);
}

PicturePtr ImageCache::get(const ImageRef& ref, int w, int h) {
  if (!ref.valid() || w <= 0 || h <= 0) return nullptr;
  const std::string key = make_key(ref, w, h);
  auto it = cache_.find(key);
  if (it != cache_.end()) {
    lru_.splice(lru_.begin(), lru_, it->second.lru);
    return it->second.picture;
  }
  if (failed_.count(key)) return nullptr;
  std::lock_guard<std::mutex> lock(mutex_);
  if (pending_.count(key)) {
    // Asked again: it is on screen now, so move it to the front of the line.
    for (auto q = queue_.begin(); q != queue_.end(); ++q) {
      if (q->key == key) {
        Request r = std::move(*q);
        queue_.erase(q);
        queue_.push_back(std::move(r));
        break;
      }
    }
    return nullptr;
  }
  pending_.insert(key);
  queue_.push_back({key, ref, w, h});
  while (queue_.size() > kMaxQueue) {  // the oldest asks scrolled away long ago
    pending_.erase(queue_.front().key);
    queue_.pop_front();
  }
  wake_.notify_one();
  return nullptr;
}

void ImageCache::loop() {
  int epoch = 0;
  for (;;) {
    Request r;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_ || !queue_.empty(); });
      if (stopping_) return;
      r = std::move(queue_.back());  // newest first
      queue_.pop_back();
      epoch = epoch_;
    }
    PicturePtr pic;
    try {
      net::HttpRequest req;
      req.url = r.ref.url;
      for (const auto& h : r.ref.headers)
        if (const size_t colon = h.find(": "); colon != std::string::npos) req.headers.emplace_back(h.substr(0, colon), h.substr(colon + 2));
      req.timeout_ms = 15000;
      req.max_body = 6 * 1024 * 1024;
      net::HttpResponse body = http_.send(req);
      if (body.status >= 200 && body.status < 300) {
        auto p = std::make_shared<Picture>();
        if (picture::decode(body.body, r.w, r.h, r.ref.contain, r.ref.bg, p->pixels)) {
          p->dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
          p->dsc.header.cf = LV_COLOR_FORMAT_RGB565;
          p->dsc.header.w = static_cast<uint32_t>(r.w);
          p->dsc.header.h = static_cast<uint32_t>(r.h);
          p->dsc.header.stride = static_cast<uint32_t>(r.w * 2);
          p->dsc.data_size = static_cast<uint32_t>(p->pixels.size() * 2);
          p->dsc.data = reinterpret_cast<const uint8_t*>(p->pixels.data());
          pic = std::move(p);
        } else {
          log::warn("image %s: could not decode %zu bytes", r.ref.url.c_str(), body.body.size());
        }
      }
    } catch (const std::exception& e) {
      log::error("image loader: %s", e.what());
    } catch (...) {
      log::error("image loader: unknown exception");
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (epoch == epoch_) done_.push_back({r.key, std::move(pic)});
  }
}

void ImageCache::pump() {
  std::vector<Done> done;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    if (done_.empty()) return;
    done.swap(done_);
    for (const auto& d : done) pending_.erase(d.key);
  }
  for (auto& d : done) {
    if (!d.picture) {
      failed_.insert(d.key);
      continue;
    }
    if (cache_.count(d.key)) continue;
    lru_.push_front(d.key);
    bytes_ += d.picture->bytes();
    cache_[d.key] = Entry{std::move(d.picture), lru_.begin()};
  }
  evict();
  ++generation_;
}

void ImageCache::evict() {
  // Oldest first, and never a picture a card still shows (the card holds a reference).
  auto it = lru_.end();
  while (bytes_ > max_bytes_ && it != lru_.begin()) {
    --it;
    auto e = cache_.find(*it);
    if (e == cache_.end()) {
      it = lru_.erase(it);
      continue;
    }
    if (e->second.picture.use_count() > 1) continue;
    drop(&e->second.picture->dsc);  // LVGL may remember the pixel pointer
    bytes_ -= e->second.picture->bytes();
    cache_.erase(e);
    it = lru_.erase(it);
  }
}

void ImageCache::clear() {
  {
    std::lock_guard<std::mutex> lock(mutex_);
    queue_.clear();
    pending_.clear();
    done_.clear();
    ++epoch_;
  }
  failed_.clear();
  // Pictures still on screen stay alive through their cards; the rest go now.
  for (auto it = cache_.begin(); it != cache_.end();) {
    if (it->second.picture.use_count() == 1) {
      drop(&it->second.picture->dsc);
      bytes_ -= it->second.picture->bytes();
      lru_.erase(it->second.lru);
      it = cache_.erase(it);
    } else {
      ++it;
    }
  }
  ++generation_;
}

}  // namespace zerostream::ui
