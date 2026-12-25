#include "video/curtain.h"

#include <cstring>
#include <memory>
#include <utility>

#include "video/window.h"

namespace APP_NAMESPACE::tv {

bool Curtain::open(const std::vector<std::string>& sockets, std::string& error) {
  close();
  std::unique_ptr<Output> out;
  for (const std::string& s : sockets) {
    if ((out = open_window(s, Picture::Black, error))) break;
  }
  if (!out) return false;
  const auto paint = [](Output& o) {
    if (Frame* f = o.next()) {
      std::memset(f->pixels, 0, o.stride() * static_cast<size_t>(o.height()));
      o.show(*f);
    }
  };
  paint(*out);
  out->next();  // waits until it is on the screen: a window that opens now comes in front
  quit_ = false;
  open_ = true;
  thread_ = std::thread([this, paint, o = std::move(out)] {
    while (!quit_ && o->alive()) {
      if (o->idle(200)) paint(*o);
    }
    if (!quit_) log::warn("video: the black window on the monitor is gone");
    open_ = false;
  });
  return true;
}

void Curtain::close() {
  quit_ = true;
  if (thread_.joinable()) thread_.join();
  open_ = false;
}

}  // namespace APP_NAMESPACE::tv
