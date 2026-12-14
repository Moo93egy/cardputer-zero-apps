// SPDX-License-Identifier: MIT
#include "theme.h"

#include <cstdlib>
#include <ctime>
#include <filesystem>

#ifndef APP_SOURCE_ASSETS_ROOT
#define APP_SOURCE_ASSETS_ROOT ""
#endif

namespace ui {
namespace {

Fonts g_fonts;
lv_obj_t* g_toast = nullptr;
lv_timer_t* g_toast_timer = nullptr;

const lv_font_t* load(const char* file, uint32_t size, const lv_font_t* fallback) {
#if LV_USE_FREETYPE
    const std::string path = asset_path(std::string("fonts/") + file);
    if (!path.empty()) {
        lv_font_t* f = lv_freetype_font_create(path.c_str(), LV_FREETYPE_FONT_RENDER_MODE_BITMAP, size,
                                               LV_FREETYPE_FONT_STYLE_NORMAL);
        if (f) {
            f->fallback = &lv_font_montserrat_14;  // for LV_SYMBOL_* icons
            return f;
        }
    }
#endif
    return fallback;
}

}  // namespace

std::string asset_path(const std::string& relative) {
    namespace fs = std::filesystem;
    std::error_code ec;
    const char* roots[] = {std::getenv("KEEZERO_ASSETS"), APP_SOURCE_ASSETS_ROOT, "/usr/share/keezero"};
    for (const char* root : roots) {
        if (!root || !*root) continue;
        fs::path p = fs::path(root) / relative;
        if (fs::exists(p, ec)) return p.string();
    }
    return {};
}

void init(lv_display_t* display) {
    g_fonts.icons = &lv_font_montserrat_14;
    g_fonts.body = load("DejaVuSans.ttf", 13, &lv_font_montserrat_14);
    g_fonts.bold = load("DejaVuSans-Bold.ttf", 14, &lv_font_montserrat_14);
    g_fonts.small = load("DejaVuSans.ttf", 11, &lv_font_montserrat_12);
    g_fonts.mono = load("DejaVuSansMono.ttf", 13, &lv_font_montserrat_14);
    g_fonts.mono_big = load("DejaVuSansMono.ttf", 20, &lv_font_montserrat_20);
    g_fonts.huge = load("DejaVuSansMono.ttf", 34, &lv_font_montserrat_28);
    lv_theme_t* th = lv_theme_default_init(display, color::accent(), color::warn(), true, g_fonts.body);
    lv_display_set_theme(display, th);
}

const Fonts& fonts() { return g_fonts; }

lv_obj_t* make_label(lv_obj_t* parent, const lv_font_t* font, lv_color_t c, const std::string& text) {
    lv_obj_t* l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, font, 0);
    lv_obj_set_style_text_color(l, c, 0);
    lv_label_set_text(l, text.c_str());
    return l;
}

static void plain(lv_obj_t* o) {
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
}

Frame make_frame(const std::string& title, const std::string& hints) {
    Frame f;
    f.screen = lv_obj_create(nullptr);
    plain(f.screen);
    lv_obj_set_style_bg_color(f.screen, color::bg(), 0);
    lv_obj_set_style_bg_opa(f.screen, LV_OPA_COVER, 0);

    lv_obj_t* head = lv_obj_create(f.screen);
    plain(head);
    lv_obj_set_size(head, 320, kHeaderH);
    lv_obj_set_style_bg_color(head, color::header(), 0);
    lv_obj_set_style_bg_opa(head, LV_OPA_COVER, 0);
    f.title = make_label(head, g_fonts.bold, color::text(), title);
    lv_label_set_long_mode(f.title, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_width(f.title, 262);
    lv_obj_align(f.title, LV_ALIGN_LEFT_MID, 6, 0);
    f.clock = make_label(head, g_fonts.small, color::dim());
    lv_obj_align(f.clock, LV_ALIGN_RIGHT_MID, -5, 0);
    update_clock(f.clock);

    f.body = lv_obj_create(f.screen);
    plain(f.body);
    lv_obj_set_pos(f.body, 0, kHeaderH);
    lv_obj_set_size(f.body, 320, kBodyH);

    lv_obj_t* foot = lv_obj_create(f.screen);
    plain(foot);
    lv_obj_set_size(foot, 320, kFooterH);
    lv_obj_set_pos(foot, 0, 170 - kFooterH);
    lv_obj_set_style_bg_color(foot, color::header(), 0);
    lv_obj_set_style_bg_opa(foot, LV_OPA_COVER, 0);
    f.footer = make_label(foot, g_fonts.small, color::dim(), hints);
    lv_label_set_long_mode(f.footer, LV_LABEL_LONG_MODE_CLIP);
    lv_obj_set_width(f.footer, 312);
    lv_obj_align(f.footer, LV_ALIGN_LEFT_MID, 5, 0);
    return f;
}

void update_clock(lv_obj_t* label) {
    if (!label) return;
    std::time_t now = std::time(nullptr);
    std::tm tm{};
    localtime_r(&now, &tm);
    char buf[8];
    std::strftime(buf, sizeof(buf), "%H:%M", &tm);
    if (std::string(lv_label_get_text(label)) != buf) lv_label_set_text(label, buf);
}

void set_badge(const std::string& text, lv_color_t c) {
    static lv_obj_t* badge = nullptr;
    if (!badge) {
        badge = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(badge, g_fonts.small, 0);
        lv_obj_set_style_bg_opa(badge, LV_OPA_COVER, 0);
        lv_obj_set_style_pad_hor(badge, 4, 0);
        lv_obj_set_style_pad_ver(badge, 1, 0);
        lv_obj_set_style_radius(badge, 3, 0);
        lv_obj_set_style_text_color(badge, color::bg(), 0);
    }
    if (text.empty()) {
        lv_obj_add_flag(badge, LV_OBJ_FLAG_HIDDEN);
        return;
    }
    lv_obj_set_style_bg_color(badge, c, 0);
    lv_label_set_text(badge, text.c_str());
    lv_obj_align(badge, LV_ALIGN_TOP_RIGHT, -44, 3);
    lv_obj_remove_flag(badge, LV_OBJ_FLAG_HIDDEN);
}

void toast(const std::string& text, lv_color_t c, uint32_t ms) {
    if (!g_toast) {
        g_toast = lv_label_create(lv_layer_top());
        lv_obj_set_style_text_font(g_toast, g_fonts.body, 0);
        lv_obj_set_style_bg_opa(g_toast, LV_OPA_90, 0);
        lv_obj_set_style_bg_color(g_toast, lv_color_hex(0x000000), 0);
        lv_obj_set_style_pad_hor(g_toast, 8, 0);
        lv_obj_set_style_pad_ver(g_toast, 4, 0);
        lv_obj_set_style_radius(g_toast, 4, 0);
        lv_obj_set_style_border_width(g_toast, 1, 0);
        lv_label_set_long_mode(g_toast, LV_LABEL_LONG_MODE_WRAP);
        lv_obj_set_style_max_width(g_toast, 300, 0);
    }
    lv_obj_set_style_text_color(g_toast, c, 0);
    lv_obj_set_style_border_color(g_toast, c, 0);
    lv_label_set_text(g_toast, text.c_str());
    lv_obj_align(g_toast, LV_ALIGN_BOTTOM_MID, 0, -20);
    lv_obj_remove_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
    if (g_toast_timer) lv_timer_delete(g_toast_timer);
    g_toast_timer = lv_timer_create([](lv_timer_t*) {
        lv_obj_add_flag(g_toast, LV_OBJ_FLAG_HIDDEN);
        g_toast_timer = nullptr;
    }, ms, nullptr);
    lv_timer_set_repeat_count(g_toast_timer, 1);
}

}  // namespace ui
