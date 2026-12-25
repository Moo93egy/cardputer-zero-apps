// Stands between FFmpeg and the driver of the hardware decoder, for things FFmpeg does not do. This program's ioctl()
// comes first in the search order of the dynamic linker.
#include <errno.h>
#include <fcntl.h>
#include <linux/dma-heap.h>
#include <linux/videodev2.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>
#include <mutex>
#include <vector>

#include "video/player.h"

namespace APP_NAMESPACE::player {
namespace {

std::atomic<bool> g_short{false};

// Next to the desktop's three screens the Zero has room for just four pictures of 720p, and any other data the kernel put
// there and cannot move at that moment makes one of them fail. So the room is taken while there is time, and given to the
// decoder at the moment it asks.
constexpr size_t kPicture = 1280 * 720 * 4, kPictures = 4;
std::mutex g_mutex;
std::vector<int> g_held;

int ask(int fd, unsigned long request, void* arg) { return static_cast<int>(syscall(SYS_ioctl, fd, request, arg)); }

// The pictures need stretches of graphics memory that the kernel lends out for other things in the meantime. When it does
// not get one back at that moment, it says "busy", the driver returns fewer pictures than asked, and FFmpeg goes on with
// them: with two or three the decoder hangs (seen on the Zero). A moment later the same request mostly succeeds.
int pictures(int fd, v4l2_requestbuffers& r) {
  const bool held = release_decoder_memory();
  const v4l2_requestbuffers wanted = r;
  for (int tries = 1;; ++tries) {
    const int rc = ask(fd, VIDIOC_REQBUFS, &r);
    const unsigned got = rc == 0 ? r.count : 0;
    if (rc != 0 && errno != ENOMEM) return rc;
    if (got >= wanted.count) {
      log::info("player: graphics memory for %u pictures, attempt %d%s", got, tries, held ? "" : ", none was kept");
      return rc;
    }
    if (tries == 12 || (tries >= 3 && got >= 4)) {
      log::warn("player: graphics memory for %u of %u pictures", got, wanted.count);
      if (got >= 4) return rc;
      g_short = true;
      errno = ENOMEM;
      return -1;
    }
    v4l2_requestbuffers none = wanted;
    none.count = 0;
    if (got) ask(fd, VIDIOC_REQBUFS, &none);
    usleep(50000);
    r = wanted;
  }
}

}  // namespace

bool hold_decoder_memory() {
  std::lock_guard<std::mutex> lock(g_mutex);
  if (g_held.size() == kPictures) return true;
  int heap = -1;
  for (const char* name : {"/dev/dma_heap/linux,cma", "/dev/dma_heap/default_cma_region", "/dev/dma_heap/reserved"})
    if (heap < 0) heap = open(name, O_RDWR | O_CLOEXEC);
  if (heap < 0) return true;  // not on this machine
  while (g_held.size() < kPictures) {
    dma_heap_allocation_data d{};
    d.len = kPicture, d.fd_flags = O_RDWR | O_CLOEXEC;
    if (ask(heap, DMA_HEAP_IOCTL_ALLOC, &d) != 0) break;
    g_held.push_back(static_cast<int>(d.fd));
  }
  close(heap);
  return g_held.size() == kPictures;
}

bool release_decoder_memory() {
  std::lock_guard<std::mutex> lock(g_mutex);
  for (int fd : g_held) close(fd);
  const bool all = g_held.size() == kPictures;
  g_held.clear();
  return all;
}

bool decoder_is_short() { return g_short.exchange(false); }

extern "C" __attribute__((visibility("default"))) int ioctl(int fd, unsigned long request, ...) noexcept {
  va_list list;
  va_start(list, request);
  void* arg = va_arg(list, void*);
  va_end(list);
  // The subtitles are written into the pictures; FFmpeg only asks to read them.
  if (request == VIDIOC_EXPBUF) static_cast<v4l2_exportbuffer*>(arg)->flags |= O_RDWR;
  if (request == VIDIOC_REQBUFS) {
    auto& r = *static_cast<v4l2_requestbuffers*>(arg);
    if (r.count > 0 && (r.type == V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE || r.type == V4L2_BUF_TYPE_VIDEO_CAPTURE)) return pictures(fd, r);
  }
  return ask(fd, request, arg);
}

}  // namespace APP_NAMESPACE::player
