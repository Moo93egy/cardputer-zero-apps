#include <cstring>

#include "tv/window.h"

namespace zerostream::tv {

bool Frames::make(int width, int height, bool share, bool plain, int spare) {
  drop();
  while (glGetError()) {}
  w = width, h = height, shared = share;
  for (Frame& f : all) {
    if (share) {
      if (!make_shared(f.shared, w, h, plain)) break;
    } else {
      glGenTextures(1, &f.shared.texture);
      glBindTexture(GL_TEXTURE_2D, f.shared.texture);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glGenFramebuffers(1, &f.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, f.shared.texture, 0);
    if (glCheckFramebufferStatus(GL_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) break;
    if (&f != &all.back()) continue;
    if (glGetError() || !room_left(spare)) break;
    // Mesa can hand over the bytes in the order of the screen.
    const char* extensions = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    blue_first_ = extensions && std::strstr(extensions, "GL_EXT_read_format_bgra");
    return true;
  }
  drop();
  return false;
}

void Frames::make_plain(int width, int height) {
  drop();
  w = width, h = height, shared = false;
}

void Frames::drop() {
  for (Frame& f : all) {
    if (f.fbo) glDeleteFramebuffers(1, &f.fbo);
    drop_shared(f.shared);
    f = {};
  }
}

void Frames::read(const Frame& f, uint8_t* to, size_t stride) {
  constexpr GLenum kBgra = 0x80E1;
  const size_t row = static_cast<size_t>(w) * 4;
  glBindFramebuffer(GL_FRAMEBUFFER, f.fbo);
  if (blue_first_ && stride == row) {
    glReadPixels(0, 0, w, h, kBgra, GL_UNSIGNED_BYTE, to);
    return;
  }
  rows_.resize(row * static_cast<size_t>(h));
  glReadPixels(0, 0, w, h, blue_first_ ? kBgra : GL_RGBA, GL_UNSIGNED_BYTE, rows_.data());
  for (int y = 0; y < h; ++y) {
    const uint8_t* from = &rows_[row * static_cast<size_t>(y)];
    uint8_t* line = to + stride * static_cast<size_t>(y);
    if (blue_first_) {
      std::memcpy(line, from, row);
      continue;
    }
    for (size_t x = 0; x < row; x += 4) line[x] = from[x + 2], line[x + 1] = from[x + 1], line[x + 2] = from[x], line[x + 3] = 255;
  }
}

}  // namespace zerostream::tv
