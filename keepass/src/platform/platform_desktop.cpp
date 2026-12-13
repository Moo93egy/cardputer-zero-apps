// SPDX-License-Identifier: MIT
// Desktop backends: an SDL window (3x scale) for development, and a headless backend that
// plays a key script and saves screenshots (used for tests and store screenshots).
#include "platform.h"

#if USE_DESKTOP

#include <SDL.h>

#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <sstream>

namespace platform {
namespace {

class FramebufferDisplay {
public:
    FramebufferDisplay() : pixels_(kScreenWidth * kScreenHeight, 0) {
        display_ = lv_display_create(kScreenWidth, kScreenHeight);
        lv_display_set_color_format(display_, LV_COLOR_FORMAT_XRGB8888);
        lv_display_set_buffers(display_, pixels_.data(), nullptr, static_cast<uint32_t>(pixels_.size() * 4),
                               LV_DISPLAY_RENDER_MODE_DIRECT);
        lv_display_set_user_data(display_, this);
        lv_display_set_flush_cb(display_, flush_cb);
    }
    virtual ~FramebufferDisplay() = default;
    lv_display_t* lv() const { return display_; }
    const uint32_t* pixels() const { return pixels_.data(); }
    virtual void present() {}

private:
    static void flush_cb(lv_display_t* d, const lv_area_t*, uint8_t*) {
        auto* self = static_cast<FramebufferDisplay*>(lv_display_get_user_data(d));
        if (lv_display_flush_is_last(d)) self->present();
        lv_display_flush_ready(d);
    }
    lv_display_t* display_ = nullptr;
    std::vector<uint32_t> pixels_;
};

class SdlPlatform : public Platform, FramebufferDisplay {
public:
    SdlPlatform() {
        SDL_Init(SDL_INIT_VIDEO);
        const int scale = std::getenv("KEEZERO_SCALE") ? std::atoi(std::getenv("KEEZERO_SCALE")) : 3;
        window_ = SDL_CreateWindow("KeeZero (simulator)", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                   kScreenWidth * scale, kScreenHeight * scale, 0);
        renderer_ = SDL_CreateRenderer(window_, -1, 0);
        SDL_RenderSetLogicalSize(renderer_, kScreenWidth, kScreenHeight);
        texture_ = SDL_CreateTexture(renderer_, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING, kScreenWidth,
                                     kScreenHeight);
        SDL_StartTextInput();
    }
    ~SdlPlatform() override {
        SDL_DestroyTexture(texture_);
        SDL_DestroyRenderer(renderer_);
        SDL_DestroyWindow(window_);
        SDL_Quit();
    }
    lv_display_t* display() override { return lv(); }
    void present() override {
        SDL_UpdateTexture(texture_, nullptr, pixels(), kScreenWidth * 4);
        SDL_RenderClear(renderer_);
        SDL_RenderCopy(renderer_, texture_, nullptr, nullptr);
        SDL_RenderPresent(renderer_);
    }
    bool poll(std::vector<KeyEvent>& out) override {
        SDL_Event e;
        while (SDL_PollEvent(&e)) {
            if (e.type == SDL_QUIT) return false;
            if (e.type == SDL_KEYDOWN) {
                KeyEvent k;
                switch (e.key.keysym.sym) {
                    case SDLK_UP: k.key = Key::Up; break;
                    case SDLK_DOWN: k.key = Key::Down; break;
                    case SDLK_LEFT: k.key = Key::Left; break;
                    case SDLK_RIGHT: k.key = Key::Right; break;
                    case SDLK_RETURN:
                    case SDLK_KP_ENTER: k.key = Key::Enter; break;
                    case SDLK_ESCAPE: k.key = Key::Esc; break;
                    case SDLK_TAB: k.key = Key::Tab; break;
                    case SDLK_BACKSPACE: k.key = Key::Backspace; break;
                    case SDLK_DELETE: k.key = Key::Delete; break;
                    case SDLK_HOME: k.key = Key::Home; break;
                    case SDLK_END: k.key = Key::End; break;
                    case SDLK_PAGEUP: k.key = Key::PageUp; break;
                    case SDLK_PAGEDOWN: k.key = Key::PageDown; break;
                    default: break;
                }
                if (k.key != Key::None) {
                    k.repeat = e.key.repeat != 0;
                    out.push_back(k);
                }
            } else if (e.type == SDL_TEXTINPUT) {
                for (const char* p = e.text.text; *p; ++p) {
                    if (static_cast<unsigned char>(*p) >= 32 && static_cast<unsigned char>(*p) < 127)
                        out.push_back(KeyEvent{Key::Char, *p, false});
                }
            }
        }
        return true;
    }

private:
    SDL_Window* window_ = nullptr;
    SDL_Renderer* renderer_ = nullptr;
    SDL_Texture* texture_ = nullptr;
};

// KEEZERO_SCRIPT="type:cardputer enter wait:2000 shot:out.png down enter quit"
// Tokens: type:<text> (no spaces; use ~ for a space), up down left right enter esc tab bs del
// home end pgup pgdn, char:<c>, wait:<ms>, shot:<path>, quit.
class HeadlessPlatform : public Platform, FramebufferDisplay {
public:
    explicit HeadlessPlatform(const char* script) {
        std::istringstream in(script);
        std::string tok;
        while (in >> tok) tokens_.push_back(tok);
        next_at_ = now_ms() + 300;
    }
    lv_display_t* display() override { return lv(); }
    bool screenshot(const std::string& path) override {
        lv_refr_now(lv());
        return write_png(path, pixels(), kScreenWidth, kScreenHeight, kScreenWidth);
    }
    bool poll(std::vector<KeyEvent>& out) override {
        const long long t = now_ms();
        while (!tokens_.empty() && t >= next_at_) {
            const std::string tok = tokens_.front();
            tokens_.pop_front();
            next_at_ = t + 120;  // let the UI settle between keys
            if (tok == "quit") return false;
            if (tok.rfind("wait:", 0) == 0) {
                next_at_ = t + std::atoll(tok.c_str() + 5);
                return true;
            }
            if (tok.rfind("shot:", 0) == 0) {
                const bool ok = screenshot(tok.substr(5));
                std::fprintf(stderr, "screenshot %s: %s\n", tok.c_str() + 5, ok ? "ok" : "failed");
                continue;
            }
            if (tok.rfind("type:", 0) == 0) {
                for (char c : tok.substr(5)) out.push_back(KeyEvent{Key::Char, c == '~' ? ' ' : c, false});
                return true;
            }
            if (tok.rfind("char:", 0) == 0 && tok.size() > 5) {
                out.push_back(KeyEvent{Key::Char, tok[5], false});
                return true;
            }
            static const struct { const char* name; Key key; } names[] = {
                {"up", Key::Up}, {"down", Key::Down}, {"left", Key::Left}, {"right", Key::Right},
                {"enter", Key::Enter}, {"esc", Key::Esc}, {"tab", Key::Tab}, {"bs", Key::Backspace},
                {"del", Key::Delete}, {"home", Key::Home}, {"end", Key::End}, {"pgup", Key::PageUp},
                {"pgdn", Key::PageDown},
            };
            for (const auto& n : names)
                if (tok == n.name) out.push_back(KeyEvent{n.key, 0, false});
            return true;
        }
        return !tokens_.empty() || t < next_at_ + 200;
    }

private:
    static long long now_ms() {
        return std::chrono::duration_cast<std::chrono::milliseconds>(
                   std::chrono::steady_clock::now().time_since_epoch()).count();
    }
    std::deque<std::string> tokens_;
    long long next_at_ = 0;
};

}  // namespace

std::unique_ptr<Platform> create_platform() {
    if (const char* script = std::getenv("KEEZERO_SCRIPT")) return std::make_unique<HeadlessPlatform>(script);
    return std::make_unique<SdlPlatform>();
}

}  // namespace platform

#endif
