#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace finch::picture {

// Decodes a JPEG or PNG and fits it to exactly w x h RGB565 pixels: centre-cropped to the target
// aspect ratio, then box-filtered down (or stretched up). Returns false for anything that is not a
// picture, is bigger than 4096 px on a side, or does not decode. Thread safe; never throws.
bool decode_fit(const std::string& data, int w, int h, std::vector<uint16_t>& out);

// Encodes RGB888 pixels as a JPEG (the demo server's artwork and the tests).
std::string encode_jpeg(const std::vector<uint8_t>& rgb, int w, int h, int quality = 85);

// Packs 8-bit RGB into RGB565.
inline uint16_t rgb565(int r, int g, int b) {
  return static_cast<uint16_t>(((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3));
}

}  // namespace finch::picture
