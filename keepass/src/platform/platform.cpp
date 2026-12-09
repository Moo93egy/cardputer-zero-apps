// SPDX-License-Identifier: MIT
#include "platform.h"

#include <png.h>

#include <cstdio>
#include <vector>

namespace platform {

bool write_png(const std::string& path, const uint32_t* pixels, int width, int height, int stride_px) {
    FILE* f = std::fopen(path.c_str(), "wb");
    if (!f) return false;
    png_structp png = png_create_write_struct(PNG_LIBPNG_VER_STRING, nullptr, nullptr, nullptr);
    png_infop info = png ? png_create_info_struct(png) : nullptr;
    if (!png || !info || setjmp(png_jmpbuf(png))) {
        png_destroy_write_struct(&png, &info);
        std::fclose(f);
        return false;
    }
    png_init_io(png, f);
    png_set_IHDR(png, info, static_cast<png_uint_32>(width), static_cast<png_uint_32>(height), 8, PNG_COLOR_TYPE_RGB,
                 PNG_INTERLACE_NONE, PNG_COMPRESSION_TYPE_DEFAULT, PNG_FILTER_TYPE_DEFAULT);
    png_write_info(png, info);
    std::vector<png_byte> row(static_cast<std::size_t>(width) * 3);
    for (int y = 0; y < height; ++y) {
        const uint32_t* src = pixels + static_cast<std::size_t>(y) * static_cast<std::size_t>(stride_px);
        for (int x = 0; x < width; ++x) {
            row[x * 3 + 0] = static_cast<png_byte>((src[x] >> 16) & 0xFF);
            row[x * 3 + 1] = static_cast<png_byte>((src[x] >> 8) & 0xFF);
            row[x * 3 + 2] = static_cast<png_byte>(src[x] & 0xFF);
        }
        png_write_row(png, row.data());
    }
    png_write_end(png, nullptr);
    png_destroy_write_struct(&png, &info);
    std::fclose(f);
    return true;
}

bool Platform::screenshot(const std::string& path) {
    lv_obj_t* screen = lv_screen_active();
    if (!screen) return false;
    lv_refr_now(nullptr);
    lv_draw_buf_t* buf = lv_snapshot_take(screen, LV_COLOR_FORMAT_XRGB8888);
    if (!buf) return false;
    const bool ok = write_png(path, reinterpret_cast<const uint32_t*>(buf->data), buf->header.w, buf->header.h,
                              static_cast<int>(buf->header.stride / 4));
    lv_draw_buf_destroy(buf);
    return ok;
}

}  // namespace platform
