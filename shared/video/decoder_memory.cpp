// Stands between FFmpeg and the driver of the hardware decoder, for two things FFmpeg does not do. This program's ioctl()
// comes first in the search order of the dynamic linker.
#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <stdarg.h>
#include <sys/ioctl.h>
#include <sys/syscall.h>
#include <unistd.h>

#include <atomic>

#include "video/player.h"

namespace APP_NAMESPACE::player {
namespace {

std::atomic<bool> g_short{false};

int ask(int fd, unsigned long request, void* arg) { return static_cast<int>(syscall(SYS_ioctl, fd, request, arg)); }

// The pictures need stretches of graphics memory that the kernel lends out for other things in the meantime. When it does
// not get one back at that moment, it says "busy", the driver returns fewer pictures than asked, and FFmpeg goes on with
// them: with two or three the decoder hangs (seen on the Zero). A moment later the same request mostly succeeds.
int pictures(int fd, v4l2_requestbuffers& r) {
  const v4l2_requestbuffers wanted = r;
  for (int tries = 1;; ++tries) {
    const int rc = ask(fd, VIDIOC_REQBUFS, &r);
    const unsigned got = rc == 0 ? r.count : 0;
    if (rc != 0 && errno != ENOMEM) return rc;
    if (got >= wanted.count) {
      if (tries > 1) log::info("player: got the graphics memory at attempt %d", tries);
      return rc;
    }
    if (tries == 12) {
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
