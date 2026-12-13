// Desktop simulator: the 320x170 display in an SDL window (3x zoom). Keys: arrows, Enter, Esc, Tab,
// letters. LABDASH_HEADLESS=1 uses SDL's dummy video driver (CI, screenshots).
#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <vector>

#include "app/platform.h"

namespace labdash::app {
namespace {

constexpr int kZoom = 3;

class SdlPlatform : public Platform {
 public:
  SdlPlatform() {
    if (std::getenv("LABDASH_HEADLESS")) setenv("SDL_VIDEODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
      std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
      return;
    }
    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "0");
    window_ = SDL_CreateWindow("LabDash simulator", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED, kScreenW * kZoom,
                               kScreenH * kZoom, SDL_WINDOW_SHOWN);
    if (window_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (renderer_) {
      SDL_RenderSetLogicalSize(renderer_, kScreenW, kScreenH);
      texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, kScreenW, kScreenH);
    }
    frame_.assign(static_cast<size_t>(kScreenW) * kScreenH, 0);
    buffer_.resize(static_cast<size_t>(kScreenW) * kScreenH * 2);
    disp_ = lv_display_create(kScreenW, kScreenH);
    lv_display_set_color_format(disp_, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp_, buffer_.data(), nullptr, static_cast<uint32_t>(buffer_.size()),
                           LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_user_data(disp_, this);
    lv_display_set_flush_cb(disp_, &SdlPlatform::flush);
    SDL_StartTextInput();
  }

  ~SdlPlatform() override {
    if (texture_) SDL_DestroyTexture(texture_);
    if (renderer_) SDL_DestroyRenderer(renderer_);
    if (window_) SDL_DestroyWindow(window_);
    SDL_Quit();
  }

  lv_display_t* display() override { return disp_; }

  bool poll(std::vector<KeyEvent>& out) override {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) return false;
      if (e.type == SDL_KEYDOWN) {
        Key k = Key::None;
        switch (e.key.keysym.sym) {
          case SDLK_UP: k = Key::Up; break;
          case SDLK_DOWN: k = Key::Down; break;
          case SDLK_LEFT: k = Key::Left; break;
          case SDLK_RIGHT: k = Key::Right; break;
          case SDLK_RETURN: case SDLK_KP_ENTER: k = Key::Enter; break;
          case SDLK_ESCAPE: k = Key::Esc; break;
          case SDLK_TAB: k = Key::Tab; break;
          case SDLK_BACKSPACE: k = Key::Backspace; break;
          case SDLK_PAGEUP: k = Key::PageUp; break;
          case SDLK_PAGEDOWN: k = Key::PageDown; break;
          case SDLK_HOME: k = Key::Home; break;
          case SDLK_END: k = Key::End; break;
          default: break;
        }
        if (k != Key::None) out.push_back(KeyEvent{k, 0, e.key.repeat != 0});
      } else if (e.type == SDL_TEXTINPUT) {
        for (const char* p = e.text.text; *p; ++p) {
          if (*p >= 32 && *p <= 126) out.push_back(KeyEvent{Key::Char, *p, false});
        }
      }
    }
    return true;
  }

 private:
  static void flush(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    auto* self = static_cast<SdlPlatform*>(lv_display_get_user_data(disp));
    const int w = lv_area_get_width(area);
    const int h = lv_area_get_height(area);
    const auto* src = reinterpret_cast<const uint16_t*>(px_map);
    for (int y = 0; y < h; ++y) {
      uint16_t* dst = &self->frame_[static_cast<size_t>(area->y1 + y) * kScreenW + static_cast<size_t>(area->x1)];
      for (int x = 0; x < w; ++x) dst[x] = src[y * w + x];
    }
    if (lv_display_flush_is_last(disp) && self->texture_) {
      SDL_UpdateTexture(self->texture_, nullptr, self->frame_.data(), kScreenW * 2);
      SDL_RenderClear(self->renderer_);
      SDL_RenderCopy(self->renderer_, self->texture_, nullptr, nullptr);
      SDL_RenderPresent(self->renderer_);
    }
    lv_display_flush_ready(disp);
  }

  SDL_Window* window_ = nullptr;
  SDL_Renderer* renderer_ = nullptr;
  SDL_Texture* texture_ = nullptr;
  lv_display_t* disp_ = nullptr;
  std::vector<uint16_t> frame_;
  std::vector<uint8_t> buffer_;
};

}  // namespace

std::unique_ptr<Platform> create_platform() { return std::make_unique<SdlPlatform>(); }

}  // namespace labdash::app
