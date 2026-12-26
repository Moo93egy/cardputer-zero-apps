// Beyond Earth - LVGL renderer for the Cardputer Zero (320x170). Original code, MIT licence.
// Map and town: the scene (240x152, one art pixel per screen pixel, 25 frames a second) on the left with a
// news line under it, facts on the right. A camera glides through the town and follows the chosen person.
// Town menus cover the right half. Lists and charts use the full width.
#include "be_ui.h"
#include "be_art.h"
#include "be_picture.h"

#include "lvgl.h"
#include <stdio.h>
#include <string.h>

#define W 320
#define H 170
#define SCENE_W ART_W                   // 240
#define SCENE_H ART_H                   // 152
#define PANEL_W (W - SCENE_W)           // 80
#define MENU_W 164
#define HEAD_H 19
#define HINT_H 30
#define LIST_END (H - HINT_H - 1)
#define ROW_H 17
#define VIS 7
#define PIC_W 124                       // the painting beside a question
#define PIC_H 104
#define FACE_W 80                       // a ruler beside a list
#define SIGN 16                         // the sign of the age
#define RICON 14                        // icons in the rows
#define CHART_W 308
#define CHART_H 100

static const uint32_t k_col[] = {
    0xe8e6df, 0x6fd08c, 0xff6b5e, 0xf2c14e, 0x7d8597, 0x7cc7ff,
    0x4cc9f0, 0xef476f, 0x8ac926, 0xb388eb,
};
#define BG 0x0b1020
#define PANEL 0x161d33
#define SELBG 0x26345c
#define LINE 0x5a6a90
#define DIM 0x9aa3b5                    // lighter than the Passport's grey: small text on a small screen

#define F10 (&lv_font_montserrat_10)
#define F12 (&lv_font_montserrat_12)
#define F14 (&lv_font_montserrat_14)

static lv_color_t col(int c) { return lv_color_hex(c == BEV_C_DIM ? DIM : k_col[c < 0 || c > 9 ? 0 : c]); }

/* scene screens */
static lv_obj_t *s_scene, *s_canvas, *s_strip, *s_war, *s_news;
static lv_obj_t *s_side, *s_date, *s_speed, *s_day, *s_facts, *s_info[3];
static lv_obj_t *s_stat_icon[3], *s_stat_val[3], *s_stat_rank[3];
static lv_obj_t *s_face;                // the portrait, kept in view beside a menu
/* lists */
static lv_obj_t *s_head, *s_ldate, *s_lspeed, *s_title, *s_body, *s_hint;
static lv_obj_t *s_menu, *s_mtitle, *s_mhint;
static lv_obj_t *s_row_bg[VIS], *s_row_txt[VIS], *s_row_val[VIS], *s_row_bar[VIS], *s_scroll;
/* overlays */
static lv_obj_t *s_toast, *s_toast_lbl, *s_report, *s_report_lbl, *s_help, *s_help_lbl, *s_blank;
static uint32_t s_toast_until;

static uint16_t s_art[ART_W * ART_H];
#define ICON_W 7
static uint16_t s_title_buf[TITLE_W * TITLE_H];
static lv_obj_t *s_title_pic;
static uint16_t s_chart_buf[CHART_W * CHART_H];
static lv_obj_t *s_chart, *s_chart_top, *s_chart_from, *s_chart_to, *s_chart_name[BE_NATIONS];
static uint16_t s_stat_buf[STAT_W * STAT_H], s_icon_buf[3][ICON_W * STAT_H];
static uint16_t s_face_buf[ART_FACE * ART_FACE];
static uint16_t s_pic_buf[ART_PIC_MAX_W * ART_PIC_MAX_H];
static lv_obj_t *s_pic, *s_age, *s_row_icon[VIS];
static uint8_t s_age_buf[SIGN * SIGN], s_ricon_buf[ART_I_COUNT][RICON * RICON];

// where the followed person stands in the scene (town pixels), filled in by art_town
static int s_focus = -1, s_focus_x;
static void on_person(int citizen, int x, int y)
{
    (void)y;
    if (citizen == s_focus) s_focus_x = x;
}

/* ---------------- helpers ---------------- */
static lv_obj_t *label(lv_obj_t *parent, const lv_font_t *f, uint32_t color, int x, int y, int w)
{
    lv_obj_t *l = lv_label_create(parent);
    lv_obj_set_style_text_font(l, f, 0);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_pos(l, x, y);
    if (w > 0) lv_obj_set_width(l, w);
    lv_label_set_text(l, "");
    return l;
}
static lv_obj_t *box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg, int radius)
{
    lv_obj_t *o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_set_pos(o, x, y);
    lv_obj_set_size(o, w, h);
    lv_obj_set_style_bg_color(o, lv_color_hex(bg), 0);
    lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
    lv_obj_set_style_radius(o, radius, 0);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
    return o;
}
static lv_obj_t *frame_box(lv_obj_t *parent, int x, int y, int w, int h, uint32_t bg, uint32_t edge)
{
    lv_obj_t *o = box(parent, x, y, w, h, bg, 8);
    lv_obj_set_style_border_width(o, 2, 0);
    lv_obj_set_style_border_color(o, lv_color_hex(edge), 0);
    return o;
}
static lv_obj_t *pixels(lv_obj_t *parent, uint16_t *buf, int w, int h, int x, int y, int zoom)
{
    lv_obj_t *c = lv_canvas_create(parent);
    lv_canvas_set_buffer(c, buf, w, h, LV_COLOR_FORMAT_RGB565);
    lv_obj_set_pos(c, x, y);
    if (zoom > 1) {
        lv_obj_set_size(c, w * zoom, h * zoom);
        lv_image_set_inner_align(c, LV_IMAGE_ALIGN_STRETCH);
        lv_image_set_antialias(c, false);
    }
    return c;
}
// a picture that only says how much of each point is covered; its colour comes from the style
static lv_obj_t *stencil(lv_obj_t *parent, uint8_t *buf, int size, uint32_t color)
{
    lv_obj_t *c = lv_canvas_create(parent);
    lv_canvas_set_buffer(c, buf, size, size, LV_COLOR_FORMAT_A8);
    lv_obj_set_style_image_recolor(c, lv_color_hex(color), 0);
    lv_obj_set_style_image_recolor_opa(c, LV_OPA_COVER, 0);
    return c;
}
static void show(lv_obj_t *o, bool on)
{
    if (on == !lv_obj_has_flag(o, LV_OBJ_FLAG_HIDDEN)) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}
static void set_text(lv_obj_t *l, const char *t)
{
    const char *cur = lv_label_get_text(l);
    if (!cur || strcmp(cur, t)) lv_label_set_text(l, t);
}
static int text_h(const char *t, const lv_font_t *f, int w)
{
    lv_point_t p;
    lv_text_get_size(&p, t, f, 0, 0, w, LV_TEXT_FLAG_NONE);
    return p.y;
}

/* ---------------- create ---------------- */
void be_ui_create(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_clean(scr);
    s_title_pic = NULL;
    lv_obj_set_style_bg_color(scr, lv_color_hex(BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    art_person_hook = on_person;

    // the scene and its news line
    s_scene = box(scr, 0, 0, W, H, BG, 0);
    s_canvas = pixels(s_scene, s_art, ART_W, ART_H, 0, 0, 1);
    s_strip = box(s_scene, 0, SCENE_H, SCENE_W, H - SCENE_H, BG, 0);
    s_war = box(s_strip, 2, 2, 34, 14, 0xc23a30, 4);
    lv_obj_t *wl = label(s_war, F10, 0xffffff, 0, 0, 0);
    lv_label_set_text(wl, "WAR");
    lv_obj_center(wl);
    s_news = label(s_strip, F12, k_col[0], 4, 1, SCENE_W - 8);
    lv_obj_set_height(s_news, 15);
    lv_label_set_long_mode(s_news, LV_LABEL_LONG_SCROLL_CIRCULAR);

    // facts on the right
    s_side = box(s_scene, SCENE_W, 0, PANEL_W, H, PANEL, 0);
    s_date = label(s_side, F10, DIM, 3, 3, 0);
    s_speed = label(s_side, F10, k_col[3], 0, 3, 0);
    lv_obj_set_style_text_letter_space(s_speed, -3, 0);   // three arrows fit beside "Mar 2067"
    s_day = label(s_side, F10, DIM, 4, 16, 0);
    static const int icon_y = 17;
    for (int k = 0; k < 3; k++) {
        s_stat_icon[k] = pixels(s_side, s_icon_buf[k], ICON_W, STAT_H, 4, icon_y + k * 15 - 2, 2);
        s_stat_val[k] = label(s_side, F12, k_col[0], 20, icon_y + k * 15, 0);
        s_stat_rank[k] = label(s_side, F10, DIM, 0, icon_y + k * 15 + 1, 0);
    }
    s_facts = box(s_side, 1, 64, PANEL_W - 2, H - 65, PANEL, 5);
    for (int i = 0; i < 3; i++) {
        s_info[i] = label(s_facts, F12, k_col[0], 3, 0, PANEL_W - 8);
        lv_label_set_long_mode(s_info[i], LV_LABEL_LONG_WRAP);
        lv_obj_set_style_text_line_space(s_info[i], -1, 0);
    }

    // full width list
    s_head = box(scr, 0, 0, W, HEAD_H - 1, PANEL, 0);
    s_ldate = label(s_head, F10, DIM, 6, 3, 0);
    s_lspeed = label(s_head, F10, k_col[3], 0, 3, 0);
    s_title = label(s_head, F14, k_col[3], 62, 1, W - 124);
    lv_obj_set_height(s_title, 17);
    lv_obj_set_style_text_align(s_title, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_title, LV_LABEL_LONG_DOT);
    s_body = label(scr, F12, k_col[0], 8, HEAD_H + 1, W - 16);
    lv_label_set_long_mode(s_body, LV_LABEL_LONG_WRAP);
    s_hint = label(scr, F12, k_col[5], 8, H - HINT_H, W - 16);
    lv_obj_set_height(s_hint, HINT_H);
    lv_label_set_long_mode(s_hint, LV_LABEL_LONG_WRAP);
    lv_obj_set_style_text_align(s_hint, LV_TEXT_ALIGN_CENTER, 0);
    lv_obj_set_style_text_line_space(s_hint, 0, 0);

    // menu over the right half of a town
    s_menu = box(scr, W - MENU_W, 0, MENU_W, H, PANEL, 0);
    s_mtitle = label(s_menu, F14, k_col[3], 8, 3, MENU_W - 16);
    lv_obj_set_height(s_mtitle, 17);
    lv_label_set_long_mode(s_mtitle, LV_LABEL_LONG_DOT);
    s_mhint = label(s_menu, F12, k_col[5], 8, 100, MENU_W - 16);
    lv_label_set_long_mode(s_mhint, LV_LABEL_LONG_WRAP);
    s_age = box(s_scene, 3, 3, SIGN + 4, SIGN + 4, PANEL, 5);
    lv_obj_set_style_bg_opa(s_age, LV_OPA_70, 0);
    lv_obj_set_pos(stencil(s_age, s_age_buf, SIGN, k_col[3]), 2, 2);
    s_pic = pixels(scr, s_pic_buf, PIC_W, PIC_H, 6, HEAD_H + 2, 1);
    for (int i = 1; i < ART_I_COUNT; i++) art_icon(s_ricon_buf[i], RICON, i);
    s_face = pixels(scr, s_face_buf, ART_FACE, ART_FACE, 4, 4, 1);

    s_chart = pixels(scr, s_chart_buf, CHART_W, CHART_H, 6, HEAD_H + 2, 1);
    s_chart_top = label(s_chart, F10, DIM, 3, 1, 0);
    s_chart_from = label(s_chart, F10, DIM, 3, CHART_H - 14, 0);
    s_chart_to = label(s_chart, F10, DIM, 0, 0, 0);
    for (int n = 0; n < BE_NATIONS; n++) s_chart_name[n] = label(scr, F10, art_nation_color[n], 0, 0, 0);

    for (int i = 0; i < VIS; i++) {
        s_row_bg[i] = box(scr, 4, 0, W - 8, ROW_H, BG, 4);
        s_row_txt[i] = label(s_row_bg[i], F14, k_col[0], 6, 0, 120);
        lv_obj_set_height(s_row_txt[i], 17);
        s_row_icon[i] = stencil(s_row_bg[i], s_ricon_buf[ART_I_COIN], RICON, k_col[3]);
        lv_obj_set_pos(s_row_icon[i], 4, 1);
        s_row_val[i] = label(s_row_bg[i], F12, DIM, 0, 1, 92);
        lv_obj_set_height(s_row_val[i], 15);
        lv_obj_set_style_text_align(s_row_val[i], LV_TEXT_ALIGN_RIGHT, 0);
        lv_label_set_long_mode(s_row_val[i], LV_LABEL_LONG_DOT);
        s_row_bar[i] = lv_bar_create(s_row_bg[i]);
        lv_obj_set_size(s_row_bar[i], 100, 8);
        lv_obj_align(s_row_bar[i], LV_ALIGN_RIGHT_MID, -42, 0);
        lv_obj_set_style_bg_color(s_row_bar[i], lv_color_hex(0x2a3350), 0);
        lv_obj_set_style_bg_opa(s_row_bar[i], LV_OPA_COVER, 0);
        lv_obj_set_style_bg_opa(s_row_bar[i], LV_OPA_COVER, LV_PART_INDICATOR);
        lv_obj_set_style_radius(s_row_bar[i], 3, 0);
        lv_obj_set_style_radius(s_row_bar[i], 3, LV_PART_INDICATOR);
        lv_bar_set_range(s_row_bar[i], 0, 100);
    }

    s_scroll = box(scr, W - 3, 0, 2, 10, LINE, 1);      // how far down a long list you are

    // overlays, bottom to top: toast, help, report, sleep
    s_toast = box(scr, 30, 122, 260, 24, 0x202a48, 8);
    lv_obj_set_style_border_width(s_toast, 1, 0);
    lv_obj_set_style_border_color(s_toast, lv_color_hex(k_col[3]), 0);
    s_toast_lbl = label(s_toast, F12, k_col[0], 0, 0, 250);
    lv_obj_set_style_text_align(s_toast_lbl, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_toast_lbl, LV_LABEL_LONG_DOT);
    lv_obj_set_height(s_toast_lbl, 15);
    lv_obj_center(s_toast_lbl);
    show(s_toast, false);
    s_help = frame_box(scr, 6, 4, W - 12, H - 8, 0x101830, k_col[5]);
    s_help_lbl = label(s_help, F12, k_col[0], 10, 6, W - 36);
    lv_label_set_long_mode(s_help_lbl, LV_LABEL_LONG_WRAP);
    show(s_help, false);
    s_report = frame_box(scr, 6, 4, W - 12, H - 8, PANEL, k_col[5]);
    s_report_lbl = label(s_report, F12, k_col[0], 10, 6, W - 36);
    lv_label_set_long_mode(s_report_lbl, LV_LABEL_LONG_WRAP);
    lv_obj_set_height(s_report_lbl, H - 24);
    show(s_report, false);
    s_blank = box(scr, 0, 0, W, H, 0x000000, 0);
    show(s_blank, false);
}

void be_ui_splash_frame(uint32_t ms)
{
    art_title(s_title_buf, ms);
    if (s_title_pic) lv_obj_invalidate(s_title_pic);
}

void be_ui_splash(void)
{
    lv_obj_t *scr = lv_screen_active();
    lv_obj_set_style_bg_color(scr, lv_color_hex(BG), 0);
    lv_obj_set_style_bg_opa(scr, LV_OPA_COVER, 0);
    lv_obj_remove_flag(scr, LV_OBJ_FLAG_SCROLLABLE);
    be_ui_splash_frame(0);
    s_title_pic = pixels(scr, s_title_buf, TITLE_W, TITLE_H, 0, 0, 1);
    lv_obj_t *t = label(scr, &lv_font_montserrat_20, k_col[3], 144, 66, 172);
    lv_obj_set_style_text_align(t, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(t, "BEYOND EARTH");
    lv_obj_t *s = label(scr, F12, 0xc6cfe0, 150, 94, 160);
    lv_obj_set_style_text_align(s, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_text(s, "From one family to a world on Mars");
}

/* ---------------- render ---------------- */
static void render_clock(const be_game_t *g, int speed, lv_obj_t *date, lv_obj_t *sp, int right)
{
    static const char *const k_sp[4] = { LV_SYMBOL_PAUSE, LV_SYMBOL_PLAY, LV_SYMBOL_PLAY LV_SYMBOL_PLAY,
                                         LV_SYMBOL_PLAY LV_SYMBOL_PLAY LV_SYMBOL_PLAY };
    char b[32];
    snprintf(b, sizeof(b), "%s %d", be_month_name(g->month), g->year);
    set_text(date, b);
    set_text(sp, k_sp[speed & 3]);
    lv_obj_align(sp, LV_ALIGN_TOP_RIGHT, -right, 3);
}

// "Pop 900  Mood 60  Families 3" becomes one fact per line in the narrow panel
static void one_per_line(char *out, size_t cap, const char *in)
{
    size_t n = 0;
    while (*in && n + 1 < cap) {
        if (in[0] == ' ' && in[1] == ' ') {
            while (*in == ' ') in++;
            out[n++] = '\n';
        } else out[n++] = *in++;
    }
    out[n] = 0;
}

static void render_facts(const bev_view_t *v, int top, bool selected)
{
    int h = H - top - 1;
    lv_obj_set_pos(s_facts, 1, top);
    lv_obj_set_height(s_facts, h);
    lv_obj_set_style_border_width(s_facts, 1, 0);
    lv_obj_set_style_border_color(s_facts, lv_color_hex(selected ? k_col[3] : PANEL), 0);
    lv_obj_set_style_bg_color(s_facts, lv_color_hex(selected ? SELBG : PANEL), 0);
    char t[3][64];
    snprintf(t[0], sizeof(t[0]), "%s", v->info[0]);
    snprintf(t[1], sizeof(t[1]), "%s", v->info[1]);
    one_per_line(t[2], sizeof(t[2]), v->info[2]);
    // 12 px text; when a long name or job needs more room, the lines under the name use 10 px
    const lv_font_t *small = F12;
    int w = PANEL_W - 8, need = 4;
    for (int i = 0; i < 3; i++) if (t[i][0]) need += text_h(t[i], F12, w) + 3;
    if (need > h) small = F10;
    int y = 2;
    for (int i = 0; i < 3; i++) {
        show(s_info[i], t[i][0] != 0);
        if (!t[i][0]) continue;
        lv_obj_set_style_text_font(s_info[i], i ? small : F12, 0);
        lv_obj_set_style_text_color(s_info[i], col(v->info_color[i]), 0);
        set_text(s_info[i], t[i]);
        lv_obj_set_y(s_info[i], y);
        y += text_h(t[i], i ? small : F12, w) + 3;
    }
}

static void render_stats(const be_game_t *g)
{
    art_stats(s_stat_buf, g);
    int alive = 0;
    for (int n = 0; n < BE_NATIONS; n++) alive += g->nation[n].alive;
    for (int k = 0; k < 3; k++) {
        for (int y = 0; y < STAT_H; y++)
            for (int x = 0; x < ICON_W; x++) {
                uint16_t c = s_stat_buf[y * STAT_W + STAT_CELL * k + x];
                s_icon_buf[k][y * ICON_W + x] = c == s_stat_buf[0] ? lv_color_to_u16(lv_color_hex(PANEL)) : c;
            }
        lv_obj_invalidate(s_stat_icon[k]);
        int32_t val;
        int rank = art_stat_rank(g, k, &val);
        char b[16];
        art_fmt_num(b, sizeof(b), val);
        set_text(s_stat_val[k], b);
        snprintf(b, sizeof(b), "#%d", rank);
        set_text(s_stat_rank[k], b);
        lv_obj_set_style_text_color(s_stat_rank[k], col(rank == 1 ? BEV_C_GOOD : rank == alive ? BEV_C_BAD : BEV_C_ACCENT), 0);
        lv_obj_align(s_stat_rank[k], LV_ALIGN_TOP_RIGHT, -5, 18 + k * 15);
    }
}

// The camera: glides to the person, or slowly through the whole town.
static int s_cam_city = -1;
static float s_cam;
static uint32_t s_cam_at;
static int camera(const bev_view_t *v, uint32_t now)
{
    int free_w = v->scene_menu ? W - MENU_W : SCENE_W, end = ART_TOWN_W - free_w;
    float to = v->focus >= 0 ? (float)(s_focus_x - free_w / 2)
             : v->scene_menu ? (float)end / 2
             : (float)end * (float)LV_ABS((int)(now % 64000) - 32000) / 32000.0f;
    to = LV_CLAMP(0.0f, to, (float)end);
    uint32_t dt = now - s_cam_at;
    s_cam_at = now;
    if (v->scene_city != s_cam_city || dt > 1000) s_cam = to;      // a new town: be there at once
    else s_cam += (to - s_cam) * (dt > 350 ? 1.0f : (float)dt / 350.0f);
    s_cam_city = v->scene_city;
    return (int)(s_cam + 0.5f);
}

// One frame of the moving picture; the texts around it change less often.
void be_ui_animate(const be_game_t *g, const bev_view_t *v)
{
    uint32_t now = lv_tick_get();
    art_victory = v->ending != 0;
    if (v->is_map) {
        int sel = -1;
        for (int i = 0; i < BE_CITIES && v->cur_kind == 0; i++)
            if (g->city[i].used && g->city[i].site == BE_SITE_EARTH &&
                g->city[i].x * BEV_TILE + BEV_TILE / 2 == v->cur_x && g->city[i].y * BEV_TILE + BEV_TILE / 2 == v->cur_y) sel = i;
        art_world(s_art, g, sel, v->cur_kind, now);
        s_cam_city = -1;
    } else if (v->is_scene) {
        if (s_focus != v->focus) { s_focus = v->focus; s_focus_x = -1; }
        if (s_focus >= 0 && s_focus_x < 0) art_town(s_art, g, v->scene_city, s_focus, now, 0);     // find them first
        art_town(s_art, g, v->scene_city, s_focus, now, camera(v, now));
    } else return;
    lv_obj_invalidate(s_canvas);
}

// Paint the picture of this screen, once. Returns its width, 0 = none.
static int render_picture(const be_game_t *g, const bev_view_t *v, int *height)
{
    static uint32_t key;
    int w = v->ending ? W - MENU_W : v->ruler && !v->question ? FACE_W : PIC_W, h = v->ending ? SCENE_H : v->ruler ? w * 9 / 8 : PIC_H;
    bool on = v->picture || v->ruler;
    show(s_pic, on);
    if (!on) return 0;
    if (v->ruler && v->question) { w = 92; h = w * 9 / 8; }
    uint32_t k = v->ruler ? g->map_seed * 31u + (uint32_t)(v->ruler << 24 | w << 16) + g->nation[v->ruler].leader_age * 8u + g->nation[v->ruler].leader_trait
                          : (uint32_t)(v->picture << 16 | g->era << 12 | w) | 1u << 31;
    if (v->ruler) for (const char *c = g->nation[v->ruler].leader; *c; c++) k = k * 33u + (uint8_t)*c;
    if (k != key) {
        key = k;
        if (v->ruler) art_ruler(s_pic_buf, w, g, v->ruler);
        else art_picture(s_pic_buf, w, w, h, v->picture, g->era);
        lv_canvas_set_buffer(s_pic, s_pic_buf, w, h, LV_COLOR_FORMAT_RGB565);
        lv_obj_set_size(s_pic, w, h);
        lv_obj_invalidate(s_pic);
    }
    lv_obj_set_pos(s_pic, v->ending ? 0 : 6, v->ending ? 0 : HEAD_H + 2);
    *height = h;
    return w;
}

static void render_scene(const be_game_t *g, const bev_view_t *v, int speed)
{
    if (v->is_map) render_stats(g);
    be_ui_animate(g, v);
    static int age;
    int now_age = v->is_map || v->is_scene ? g->ext4.age : 0;
    if (now_age && now_age != age) { art_age_sign(s_age_buf, SIGN, now_age); lv_obj_invalidate(s_age); }
    age = now_age ? now_age : age;
    bool face = v->is_scene && v->focus >= 0;
    show(s_age, now_age && !v->ending && !(face && v->scene_menu));
    show(s_face, face);
    if (face) {
        art_face(s_face_buf, g, v->focus, lv_tick_get());
        lv_obj_set_x(s_face, v->scene_menu ? 4 : SCENE_W - ART_FACE - 4);
        lv_obj_invalidate(s_face);
    }

    render_clock(g, speed, s_date, s_speed, 2);
    show(s_day, !v->is_map);
    set_text(s_day, v->is_map ? "" : art_daytime_name(g, v->scene_city, lv_tick_get()));
    for (int k = 0; k < 3; k++) { show(s_stat_icon[k], v->is_map); show(s_stat_val[k], v->is_map); show(s_stat_rank[k], v->is_map); }
    render_facts(v, v->is_map ? 63 : 32, v->is_map && v->cur_kind == 1);

    bool war = g->nation[0].war != 0;
    show(s_war, war);
    int nx = war ? 40 : 4, nw = (v->scene_menu ? W - MENU_W : SCENE_W) - nx - 4;
    lv_obj_set_x(s_news, nx);
    lv_obj_set_width(s_news, nw);
    set_text(s_news, v->info[3]);
    lv_obj_set_style_text_color(s_news, col(v->info_color[3]), 0);
}

static void render_list(const bev_view_t *v, int x, int y, int w, int list_end, uint32_t bg)
{
    int vis = (list_end - y) / ROW_H;
    if (vis > VIS) vis = VIS;
    if (vis < 1) vis = 1;
    int first = 0;
    if (v->sel >= 0) {
        int fs = -1, ls = -1;
        for (int i = 0; i < v->n_rows; i++) if (v->rows[i].kind == BEV_ROW_ACTION) { if (fs < 0) fs = i; ls = i; }
        first = v->sel - vis / 2;
        if (v->sel == ls) first = v->n_rows - vis;      // last choice: also show the rows below it
        if (v->sel == fs) first = 0;                    // first choice: also show the rows above it
        if (v->sel < first) first = v->sel;
        if (v->sel >= first + vis) first = v->sel - vis + 1;
    }
    if (first > v->n_rows - vis) first = v->n_rows - vis;
    if (first < 0) first = 0;
    bool more = v->n_rows > vis;
    show(s_scroll, more);
    if (more) {
        int track = vis * ROW_H, len = track * vis / v->n_rows;
        if (len < 8) len = 8;
        lv_obj_set_height(s_scroll, len);
        lv_obj_set_y(s_scroll, y + (track - len) * first / (v->n_rows - vis));
    }
    for (int i = 0; i < VIS; i++) {
        int ri = first + i;
        if (i >= vis || ri >= v->n_rows) { show(s_row_bg[i], false); continue; }
        const bev_row_t *r = &v->rows[ri];
        bool sel = ri == v->sel, head = r->kind == BEV_ROW_HEAD;
        show(s_row_bg[i], true);
        lv_obj_set_pos(s_row_bg[i], x, y + i * ROW_H);
        lv_obj_set_width(s_row_bg[i], w);
        lv_obj_set_style_bg_color(s_row_bg[i], lv_color_hex(sel ? SELBG : bg), 0);
        lv_obj_set_style_outline_width(s_row_bg[i], sel ? 1 : 0, 0);
        lv_obj_set_style_outline_color(s_row_bg[i], lv_color_hex(k_col[3]), 0);
        if (sel) lv_obj_move_foreground(s_row_bg[i]);
        int ix = r->icon && r->icon < ART_I_COUNT ? RICON + 5 : 0;             // room for the icon
        show(s_row_icon[i], ix > 0);
        if (ix && lv_canvas_get_buf(s_row_icon[i]) != s_ricon_buf[r->icon])
            lv_canvas_set_buffer(s_row_icon[i], s_ricon_buf[r->icon], RICON, RICON, LV_COLOR_FORMAT_A8);
        lv_obj_set_x(s_row_txt[i], 6 + ix);
        int inner = w - 12 - ix;
        int vw = r->bar >= 0 ? 144 : r->value[0] ? (w > 200 ? 110 : 56) : 0;   // room for the value or the bar
        if (r->bar < 0 && r->value[0]) {                                       // no more than the value needs
            lv_point_t p;
            lv_text_get_size(&p, r->value, F12, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
            vw = p.x + 2 > inner / 2 ? inner / 2 : p.x + 2;
        }
        int tw = inner - vw - (vw ? 6 : 0);
        lv_obj_set_style_text_font(s_row_txt[i], head ? F12 : F14, 0);
        lv_obj_set_style_text_color(s_row_txt[i], col(r->color), 0);
        lv_obj_set_width(s_row_txt[i], tw);
        lv_label_set_long_mode(s_row_txt[i], sel ? LV_LABEL_LONG_SCROLL_CIRCULAR : LV_LABEL_LONG_DOT);
        set_text(s_row_txt[i], r->text);
        lv_obj_set_y(s_row_txt[i], head ? 1 : 0);
        show(s_row_val[i], vw > 0);
        set_text(s_row_val[i], r->value);
        lv_obj_set_width(s_row_val[i], r->bar >= 0 ? 30 : vw);
        lv_obj_align(s_row_val[i], LV_ALIGN_TOP_RIGHT, -6, 1);
        lv_obj_set_style_text_color(s_row_val[i], col(r->vcolor ? r->vcolor : (r->kind == BEV_ROW_STAT ? BEV_C_TEXT : BEV_C_DIM)), 0);
        show(s_row_bar[i], r->bar >= 0);
        if (r->bar >= 0) {
            lv_bar_set_value(s_row_bar[i], r->bar, LV_ANIM_OFF);
            lv_obj_set_style_bg_color(s_row_bar[i], col(r->vcolor), LV_PART_INDICATOR);
        }
    }
}

static void render_chart(const be_game_t *g, int what)
{
    char b[24];
    int32_t top = art_chart(s_chart_buf, CHART_W, CHART_H, g, what);
    lv_obj_invalidate(s_chart);
    art_fmt_num(b, sizeof(b), top);
    set_text(s_chart_top, b);
    snprintf(b, sizeof(b), "%d", g->ext3.hist_year0);
    set_text(s_chart_from, b);
    snprintf(b, sizeof(b), "%d", g->ext3.hist_year0 + (g->ext3.hist_n ? g->ext3.hist_n - 1 : 0) * g->ext3.hist_step);
    set_text(s_chart_to, b);
    lv_obj_align(s_chart_to, LV_ALIGN_BOTTOM_RIGHT, -3, -2);
    for (int n = 0; n < BE_NATIONS; n++) {                      // two names on each line, with the latest value
        char num[12], t[40];
        art_fmt_num(num, sizeof(num), be_hist(g, n, what, g->ext3.hist_n - 1));
        snprintf(t, sizeof(t), g->nation[n].alive ? "%s  %s" : "%s  fallen", g->nation[n].name, num);
        set_text(s_chart_name[n], t);
        lv_obj_set_pos(s_chart_name[n], 10 + (n & 1) * 156, HEAD_H + CHART_H + 5 + (n >> 1) * 13);
    }
}

void be_ui_render(const be_game_t *g, const bev_view_t *v, int speed)
{
    bool scene = v->is_map || v->is_scene || v->ending, list = !scene;
    int ph = 0, pw = render_picture(g, v, &ph);
    const char *hint = (v->sel >= 0 && v->sel < v->n_rows) ? v->rows[v->sel].hint : "";
    show(s_scene, scene);
    show(s_menu, v->scene_menu);
    show(s_head, list);
    show(s_body, list && v->body[0]);
    show(s_hint, list);
    show(s_chart, v->chart != 0);
    for (int n = 0; n < BE_NATIONS; n++) show(s_chart_name[n], v->chart != 0);
    if (scene || v->chart) show(s_scroll, false);
    if (scene) render_scene(g, v, speed);
    else show(s_face, false);

    if (v->scene_menu) {
        set_text(s_mtitle, v->title);
        int vis = v->n_rows < 4 ? v->n_rows : 4, top = v->ending ? H - vis * ROW_H - 3 : 23;
        const char *t = v->ending ? v->body : hint;                  // an ending: its story above the choices
        render_list(v, W - MENU_W + 4, top, MENU_W - 8, top + vis * ROW_H, PANEL);
        lv_obj_set_y(s_mhint, v->ending ? 23 : top + vis * ROW_H + 6);
        lv_obj_set_style_text_color(s_mhint, lv_color_hex(k_col[v->ending ? 0 : 5]), 0);
        lv_obj_set_style_text_font(s_mhint, v->ending && text_h(t, F12, MENU_W - 16) > top - 25 ? F10 : F12, 0);
        set_text(s_mhint, t);
    } else if (scene) {
        for (int i = 0; i < VIS; i++) show(s_row_bg[i], false);
    } else {
        render_clock(g, speed, s_ldate, s_lspeed, 6);
        set_text(s_title, v->title);
        lv_point_t tw;
        lv_text_get_size(&tw, v->title, F14, 0, 0, LV_COORD_MAX, LV_TEXT_FLAG_NONE);
        lv_obj_set_style_text_font(s_title, tw.x > W - 124 ? F12 : F14, 0);
        lv_obj_set_y(s_title, tw.x > W - 124 ? 2 : 1);
        int y = HEAD_H + 1;
        lv_obj_set_y(s_hint, v->chart ? H - 17 : H - HINT_H);
        if (v->chart) {
            render_chart(g, v->chart - 1);
            for (int i = 0; i < VIS; i++) show(s_row_bg[i], false);
            set_text(s_hint, hint);
        } else {
        int x = pw ? pw + 12 : 4, w = W - x - 4, end = LIST_END;
        if (v->body[0]) {
            int room = v->question ? PIC_H : pw ? 36 : H;
            const lv_font_t *f = text_h(v->body, F12, w - 8) <= room ? F12 : F10;
            lv_obj_set_pos(s_body, x + 4, HEAD_H + 1);
            lv_obj_set_width(s_body, w - 8);
            lv_obj_set_style_text_font(s_body, f, 0);
            set_text(s_body, v->body);
            y += text_h(v->body, f, w - 8) + 4;
        }
        if (v->question) {                       // the choices use the full width, under the picture
            end = H - 2;
            y = end - v->n_rows * ROW_H;
            x = 4; w = W - 8;
        }
        render_list(v, x, y, w, end, BG);
        set_text(s_hint, v->question ? "" : hint);
        }
    }
    show(s_help, v->help[0] != 0);
    if (v->help[0]) { set_text(s_help_lbl, v->help); lv_obj_move_foreground(s_help); }
    if (!lv_obj_has_flag(s_toast, LV_OBJ_FLAG_HIDDEN)) lv_obj_move_foreground(s_toast);
}

void be_ui_toast(const char *msg)
{
    if (!msg || !msg[0]) return;
    lv_label_set_text(s_toast_lbl, msg);
    show(s_toast, true);
    lv_obj_move_foreground(s_toast);
    s_toast_until = lv_tick_get() + 1800;
}

void be_ui_tick(void)
{
    if (!lv_obj_has_flag(s_toast, LV_OBJ_FLAG_HIDDEN) && (int32_t)(lv_tick_get() - s_toast_until) >= 0)
        show(s_toast, false);
}

void be_ui_show_report(const char *text)
{
    lv_label_set_text(s_report_lbl, text);
    show(s_report, true);
    lv_obj_move_foreground(s_report);
}
void be_ui_hide_report(void) { show(s_report, false); }
bool be_ui_report_open(void) { return s_report && !lv_obj_has_flag(s_report, LV_OBJ_FLAG_HIDDEN); }

void be_ui_blank(bool on)
{
    show(s_blank, on);
    if (on) lv_obj_move_foreground(s_blank);
}
