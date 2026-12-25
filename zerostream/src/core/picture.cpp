#include "core/picture.h"

#include <algorithm>

// stb_image: only the decoders we need, no stdio, no SIMD surprises on old toolchains.
#define STBI_ONLY_JPEG
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_MAX_DIMENSIONS 4096
#define STB_IMAGE_IMPLEMENTATION
#define STB_IMAGE_STATIC
#if defined(__GNUC__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wunused-function"
#pragma GCC diagnostic ignored "-Wsign-compare"
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"
#pragma GCC diagnostic ignored "-Wimplicit-fallthrough"
#endif
#include "stb_image.h"
#define STBI_WRITE_NO_STDIO
#define STB_IMAGE_WRITE_IMPLEMENTATION
#define STB_IMAGE_WRITE_STATIC
#include "stb_image_write.h"
#if defined(__GNUC__)
#pragma GCC diagnostic pop
#endif

namespace zerostream::picture {

bool decode_fit(const std::string& data, int w, int h, std::vector<uint16_t>& out) {
  return decode(data, w, h, false, 0, out);
}

bool decode(const std::string& data, int w, int h, bool contain, uint32_t bg, std::vector<uint16_t>& out) {
  if (w <= 0 || h <= 0 || w > 2048 || h > 2048) return false;
  if (data.size() < 8 || data.size() > 8u * 1024 * 1024) return false;
  const auto* bytes = reinterpret_cast<const stbi_uc*>(data.data());
  const int len = static_cast<int>(data.size());
  int sw = 0, sh = 0, comp = 0;
  if (!stbi_info_from_memory(bytes, len, &sw, &sh, &comp)) return false;
  if (sw <= 0 || sh <= 0 || sw > 4096 || sh > 4096) return false;
  stbi_uc* px = stbi_load_from_memory(bytes, len, &sw, &sh, &comp, 4);
  if (!px) return false;
  const int br = (bg >> 16) & 0xFF, bgg = (bg >> 8) & 0xFF, bb = bg & 0xFF;

  // cover: crop the source to the target's aspect ratio, centred. contain: fit the whole picture
  // inside the target, centred, with the background around it (channel logos).
  int ox = 0, oy = 0, tw = w, th = h;
  double cw = sw, ch = sh;
  const double target = static_cast<double>(w) / h;
  if (contain) {
    if (static_cast<double>(sw) / sh > target) th = std::max(1, static_cast<int>(w / (static_cast<double>(sw) / sh) + 0.5));
    else tw = std::max(1, static_cast<int>(h * (static_cast<double>(sw) / sh) + 0.5));
    tw = std::min(tw, w);
    th = std::min(th, h);
    ox = (w - tw) / 2;
    oy = (h - th) / 2;
  } else {
    if (cw / ch > target) cw = ch * target;
    else ch = cw / target;
  }
  const double cx = (sw - cw) / 2.0, cy = (sh - ch) / 2.0;
  const double fx = cw / tw, fy = ch / th;

  out.assign(static_cast<size_t>(w) * h, rgb565(br, bgg, bb));
  for (int y = 0; y < th; ++y) {
    int y0 = static_cast<int>(cy + y * fy);
    int y1 = std::max(y0 + 1, static_cast<int>(cy + (y + 1) * fy));
    y0 = std::clamp(y0, 0, sh - 1);
    y1 = std::clamp(y1, y0 + 1, sh);
    for (int x = 0; x < tw; ++x) {
      int x0 = static_cast<int>(cx + x * fx);
      int x1 = std::max(x0 + 1, static_cast<int>(cx + (x + 1) * fx));
      x0 = std::clamp(x0, 0, sw - 1);
      x1 = std::clamp(x1, x0 + 1, sw);
      unsigned r = 0, g = 0, b = 0, a = 0, n = 0;
      for (int sy = y0; sy < y1; ++sy) {
        const stbi_uc* p = px + (static_cast<size_t>(sy) * sw + x0) * 4;
        for (int sx = x0; sx < x1; ++sx, p += 4) {
          // Transparent pixels show the background (logos are often PNGs with alpha).
          r += p[0] * p[3] + br * (255 - p[3]);
          g += p[1] * p[3] + bgg * (255 - p[3]);
          b += p[2] * p[3] + bb * (255 - p[3]);
          a += p[3];
          ++n;
        }
      }
      (void)a;
      n *= 255;
      out[static_cast<size_t>(y + oy) * w + x + ox] =
          rgb565(static_cast<int>(r / n), static_cast<int>(g / n), static_cast<int>(b / n));
    }
  }
  stbi_image_free(px);
  return true;
}

std::string encode_jpeg(const std::vector<uint8_t>& rgb, int w, int h, int quality) {
  std::string out;
  if (w <= 0 || h <= 0 || rgb.size() < static_cast<size_t>(w) * h * 3) return out;
  stbi_write_jpg_to_func(
      [](void* ctx, void* data, int size) { static_cast<std::string*>(ctx)->append(static_cast<const char*>(data), size); },
      &out, w, h, 3, rgb.data(), quality);
  return out;
}

}  // namespace zerostream::picture
