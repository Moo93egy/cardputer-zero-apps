// Desktop simulator: the 320x170 display in an SDL window (3x zoom). ZLC_HEADLESS=1 uses the
// dummy video driver (CI, screenshots).
#include <string>
#include <SDL.h>

#include <cstdio>
#include <cstdlib>
#include <fstream>

#include "platform/platform.h"

namespace zlc::platform {
namespace {

constexpr int kZoom = 3;

class SdlPlatform : public Platform {
 public:
  SdlPlatform() {
    if (std::getenv("ZLC_HEADLESS")) setenv("SDL_VIDEODRIVER", "dummy", 1);
    if (SDL_Init(SDL_INIT_VIDEO) != 0) {
      std::fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
      return;
    }
    window_ = SDL_CreateWindow("ZLC (Cardputer Zero simulator)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                               kScreenW * kZoom, kScreenH * kZoom, SDL_WINDOW_SHOWN);
    if (window_) renderer_ = SDL_CreateRenderer(window_, -1, SDL_RENDERER_SOFTWARE);
    if (renderer_) {
      SDL_RenderSetLogicalSize(renderer_, kScreenW, kScreenH);
      texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, kScreenW, kScreenH);
    }
    shadow_.assign(static_cast<size_t>(kScreenW) * kScreenH, 0);
    draw_buf_.resize(static_cast<size_t>(kScreenW) * kScreenH * 2);
    disp_ = lv_display_create(kScreenW, kScreenH);
    lv_display_set_color_format(disp_, LV_COLOR_FORMAT_RGB565);
    lv_display_set_buffers(disp_, draw_buf_.data(), nullptr, static_cast<uint32_t>(draw_buf_.size()),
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

  bool poll(std::vector<ui::KeyEvent>& out) override {
    SDL_Event e;
    while (SDL_PollEvent(&e)) {
      if (e.type == SDL_QUIT) return false;
      if (e.type == SDL_KEYDOWN && e.key.keysym.sym == SDLK_SPACE &&
          (e.key.keysym.mod & (KMOD_SHIFT | KMOD_CTRL | KMOD_ALT))) {
        if (!e.key.repeat) out.push_back(ui::KeyEvent{ui::Key::SwitchLanguage});
        skip_space_ = (e.key.keysym.mod & KMOD_SHIFT) != 0;  // shift+space also sends a " " text event
      } else if (e.type == SDL_KEYDOWN) {
        const ui::Key k = map(e.key.keysym.sym);
        const auto mod = e.key.keysym.mod;
        ui::KeyEvent ev{k, 0, e.key.repeat != 0, (mod & KMOD_SHIFT) != 0, (mod & KMOD_CTRL) != 0, (mod & KMOD_ALT) != 0};
        if (k != ui::Key::None) out.push_back(ev);
        else if (ev.ctrl && e.key.keysym.sym > 32 && e.key.keysym.sym < 127) {  // no text event comes for these
          ev.key = ui::Key::Char;
          ev.ch = static_cast<char>(e.key.keysym.sym);
          out.push_back(ev);
        }
      } else if (e.type == SDL_TEXTINPUT) {
        const bool skip = skip_space_ && std::string(e.text.text) == " ";
        skip_space_ = false;
        if (skip) continue;
        for (const char* p = e.text.text; *p; ++p) {
          if (*p >= 32 && *p <= 126) out.push_back(ui::KeyEvent{ui::Key::Char, *p, false, (SDL_GetModState() & KMOD_SHIFT) != 0, false, (SDL_GetModState() & KMOD_ALT) != 0});
        }
      }
    }
    return true;
  }

  bool snapshot(const std::string& path) override {
    std::ofstream f(path, std::ios::binary);
    if (!f) return false;
    f << "P6\n" << kScreenW << " " << kScreenH << "\n255\n";
    for (uint16_t p : shadow_) {
      const unsigned char rgb[3] = {static_cast<unsigned char>(((p >> 11) & 0x1f) * 255 / 31),
                                    static_cast<unsigned char>(((p >> 5) & 0x3f) * 255 / 63),
                                    static_cast<unsigned char>((p & 0x1f) * 255 / 31)};
      f.write(reinterpret_cast<const char*>(rgb), 3);
    }
    return static_cast<bool>(f);
  }

 private:
  static ui::Key map(SDL_Keycode sym) {
    switch (sym) {
      case SDLK_UP: return ui::Key::Up;
      case SDLK_DOWN: return ui::Key::Down;
      case SDLK_LEFT: return ui::Key::Left;
      case SDLK_RIGHT: return ui::Key::Right;
      case SDLK_RETURN:
      case SDLK_KP_ENTER: return ui::Key::Enter;
      case SDLK_ESCAPE: return ui::Key::Esc;
      case SDLK_TAB: return ui::Key::Tab;
      case SDLK_BACKSPACE: return ui::Key::Backspace;
      case SDLK_DELETE: return ui::Key::Delete;
      case SDLK_HOME: return ui::Key::Home;
      case SDLK_END: return ui::Key::End;
      case SDLK_PAGEUP: return ui::Key::PageUp;
      case SDLK_PAGEDOWN: return ui::Key::PageDown;
      case SDLK_F1: return ui::Key::PlayPause;  // fn+Q on the device
      case SDLK_F2: return ui::Key::Prev;       // fn+W
      case SDLK_F3: return ui::Key::Next;       // fn+E
      case SDLK_F4: return ui::Key::VolumeDown; // fn+S
      case SDLK_F5: return ui::Key::VolumeUp;   // fn+D
      default: return ui::Key::None;
    }
  }

  static void flush(lv_display_t* disp, const lv_area_t* area, uint8_t* px_map) {
    auto* self = static_cast<SdlPlatform*>(lv_display_get_user_data(disp));
    const int w = lv_area_get_width(area);
    const int h = lv_area_get_height(area);
    const auto* src = reinterpret_cast<const uint16_t*>(px_map);
    for (int y = 0; y < h; ++y) {
      const int sy = area->y1 + y;
      if (sy < 0 || sy >= kScreenH) continue;
      for (int x = 0; x < w; ++x) {
        const int sx = area->x1 + x;
        if (sx < 0 || sx >= kScreenW) continue;
        self->shadow_[static_cast<size_t>(sy) * kScreenW + sx] = src[y * w + x];
      }
    }
    if (lv_display_flush_is_last(disp) && self->texture_) {
      SDL_UpdateTexture(self->texture_, nullptr, self->shadow_.data(), kScreenW * 2);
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
  bool skip_space_ = false;
  std::vector<uint16_t> shadow_;
  std::vector<uint8_t> draw_buf_;
};

}  // namespace

std::unique_ptr<Platform> create_platform() { return std::make_unique<SdlPlatform>(); }

uint32_t tick_ms() { return SDL_GetTicks(); }

}  // namespace zlc::platform
