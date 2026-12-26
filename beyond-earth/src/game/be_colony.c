// Beyond Earth - colonies: domes on the Moon and Mars, sky isles of the dragon age, far islands of the age of sail. MIT licence.
#include "be_scene.h"
#include <string.h>

#define TW ART_TOWN_W
#define HOR 50
enum { SPACE, ISLE, SEA };

static uint32_t s_ms;
static int s_night, s_kind;
static bool s_mars;

static void settler(int x, int y, int step, int dir, uint32_t stripe, bool mark, bool hop)
{
    int up = hop ? p_max(0, p_sin(step * 32)) / 90 : 0, top = y - 10 - up;
    p_shade(x - 2, y, 6, 1, 0, 100);
    if (s_kind == SPACE) {
        p_rect(x - 1, top, 4, 4, 0xffffff); p_rect(x + (dir > 0), top + 1, 2, 2, 0xe0a030); px(x + (dir > 0), top + 1, 0xfff4c8);
        p_rect(x - 1, top + 4, 4, 4, 0xf0f2f6); p_rect(x + 2, top + 4, 1, 4, 0xb8c0cc); p_rect(x - 1, top + 5, 4, 1, stripe); p_rect(dir > 0 ? x - 2 : x + 3, top + 4, 1, 3, 0xa0a8b4);
        px(x - 1 + (step & 2) / 2, y - up - 2, 0xd8dce4); px(x - 1 + (step & 2) / 2, y - up - 1, 0x8a929e); px(x + 2 - (step & 2) / 2, y - up - 2, 0xd8dce4); px(x + 2 - (step & 2) / 2, y - up - 1, 0x8a929e);
        if (s_night > 100) { px(x + (dir > 0 ? 3 : -2), top + 1, SHINE(0xffffff)); p_glow(x + dir * 7, top + 5, 13, 0xe0f0ff, s_night * 2 / 3); }
    } else {
        p_rect(x, top + 1, 3, 3, 0xe0ac69); p_rect(x, top, 3, 1, 0x4a2e1a); p_rect(x - 1, top + 4, 4, 4, stripe); p_rect(x + 2, top + 4, 1, 4, p_dark(stripe, 70));
        p_rect(x - (step & 2) / 2, y - 2, 1, 2, 0x4a3a2e); p_rect(x + 1 + (step & 2) / 2, y - 2, 1, 2, 0x4a3a2e);
        if (s_night > 120) { px(x + 4, top + 6, SHINE(0xffd070)); p_glow(x + 4, top + 6, 18, 0xffb860, s_night * 3 / 4); }
    }
    if (mark) { int b = top - 8 + p_sin((int)(s_ms / 4)) / 120; for (int k = 0; k < 4; k++) p_rect(x - 2 + k, b + k, 7 - k * 2, 1, k ? SHINE(0xffd34d) : SHINE(0xfff2b0)); }
}

static void dome(int x, int y, int r, bool green, int seed)      // x,y = middle of the foot
{
    if (s_kind != SPACE) {                                       // round huts with straw roofs, or gardens
        p_shade(x - r + 3, y - 1, r * 2 + 4, 2, 0, 80);
        if (green) { for (int i = -r; i <= r; i += 3) for (int k = 0; k < 2; k++) { int sw = p_sin((int)(s_ms / 12) + i * 9) > 100; p_rect(x + i, y - 5 + k * 4, 1, 4, 0x4a8a3a); px(x + i + sw, y - 6 + k * 4, (i + seed) & 1 ? 0xf2a03a : 0x7ac84a); } p_rect(x - r - 1, y + 3, r * 2 + 3, 1, 0x8a6a44); return; }
        p_rect(x - r + 2, y - 9, r * 2 - 3, 9, 0xd8b888); p_rect(x + r - 4, y - 9, 3, 9, 0xa88a60); p_rect(x - 2, y - 7, 4, 7, 0x4a2e1a);
        for (int j = 0; j < 10; j++) { int w = r + 1 - j * r / 11; for (int i = -w; i <= w; i++) px(x + i, y - 9 - j, (i * 3 + j) % 4 == 0 ? 0xa87a3a : i > w / 2 ? 0xb88a48 : 0xdcb060); }
        if (s_night > 60) { p_rect(x - 1, y - 6, 2, 5, SHINE(0xffc060)); p_glow(x, y - 3, 22, 0xffb050, s_night * 3 / 4); }
        return;
    }
    p_ellipse(x + 5, y, r + 2, 3, 0, 90);
    uint32_t in = green ? 0x3a6a4a : 0x4a5a70;
    if (s_night > 60) in = SHINE(p_mix(in, green ? 0xc8a0ff : 0xffd890, 90));
    for (int j = 0; j <= r; j++) {
        int w = 0; while ((w + 1) * (w + 1) + j * j <= r * r) w++;
        for (int i = -w; i <= w; i++) px_mix(x + i, y - j, in, 215);
    }
    if (green) for (int i = -r + 3; i <= r - 3; i += 3) for (int k = 0; k < 2; k++) { int h = 3 + (int)(p_hash((uint32_t)i, (uint32_t)(k + seed), 3) % 4); if (i * i + (h + k * 5) * (h + k * 5) > r * r - 12) continue; p_rect(x + i, y - 1 - k * 5 - h, 1, h, 0x5ac04a); px(x + i - 1, y - 1 - k * 5 - h + 1, 0x3a9a3a); px(x + i + 1, y - k * 5 - h, (seed + i) & 1 ? 0xff6a4a : 0x7ae060); }
    else {
        p_rect(x - r + 3, y - r / 2, r * 2 - 5, 1, 0xb8c4d4);
        for (int i = -r + 4; i < r - 2; i += 4) { bool lit = p_hash((uint32_t)i, (uint32_t)seed, s_ms / 9000) & 1; p_rect(x + i, y - r / 2 - 3, 2, 2, lit ? SHINE(0xffe090) : 0x7a90ac); if (i * i < r * r / 3) p_rect(x + i, y - r / 2 + 2, 2, 3, 0x2a3444); }
    }
    for (int a = 128; a <= 256; a++) { int ex = x + p_cos(a) * r / 256, ey = y + p_sin(a) * r / 256; px_mix(ex, ey, 0xe8f4ff, 220); px_mix(ex + (a < 192), ey + 1, 0xa8c8e8, 110); }
    for (int k = -1; k <= 1; k++) for (int j = 0; j < r; j++) { int e = k * r / 2 * p_cos(j * 64 / r) / 256; px_mix(x + e, y - j, 0xe0eefc, 70); }
    for (int j = 0; j < r / 2; j++) px_mix(x - r / 2 - j / 3, y - r / 2 - r / 5 + j - 2, 0xffffff, 190 - j * 12);       // the sky mirrored in the glass
    p_rect(x - r - 1, y - 1, r * 2 + 3, 3, 0xc8ced8); p_rect(x - r - 1, y + 1, r * 2 + 3, 1, 0x7a828e); p_rect(x - 2, y - 4, 5, 6, 0xe8ecf2); p_rect(x - 1, y - 3, 3, 4, 0x4a5a6a);
    if (s_night > 40) p_glow(x, y - r / 2, r * 3, green ? 0xc890ff : 0xffd890, s_night * 2 / 3);
}

static void tube(int x0, int y0, int x1, int y1)
{
    int n = p_max(x1 > x0 ? x1 - x0 : x0 - x1, y1 > y0 ? y1 - y0 : y0 - y1);
    for (int i = 0; i <= n; i++) {
        int x = x0 + (x1 - x0) * i / p_max(n, 1), y = y0 + (y1 - y0) * i / p_max(n, 1);
        if (s_kind != SPACE) { px_mix(x, y, 0xc8a870, 170); px_mix(x, y + 1, 0xc8a870, 170); px_mix(x, y - 1, 0xc8a870, 120); continue; }
        px(x, y - 2, 0xeef2f6); px(x, y - 1, 0xd0d6de); px(x, y, 0xb0b8c4); px(x, y + 1, 0x7a828e); if (i % 7 == 3) { p_rect(x, y - 2, 1, 4, 0x8a929e); }
        if (i % 14 == 6 && s_night > 60) px(x, y - 1, SHINE(0xffe090));
    }
}

static void sky_space(const be_game_t *g)
{
    int day = 256 - s_night;
    if (s_mars) {
        for (int y = 0; y < HOR + 6; y++) {
            uint32_t c = p_mix(p_mix(0x0c0a18, 0x2a1a2a, y * 5), p_mix(0xb8805a, 0xf0c090, y * 5), day);
            int sunset = s_night > 0 && s_night < 256 ? p_min(s_night, 256 - s_night) : 0;
            c = p_mix(c, 0x6a90c0, sunset * y / 80);             // sunsets on Mars are blue
            for (int x = 0; x < ART_W; x++) P[y * ART_W + x] = SHINE(c);
        }
    } else for (int y = 0; y < HOR + 6; y++) for (int x = 0; x < ART_W; x++) P[y * ART_W + x] = SHINE(p_mix(0x04060e, 0x0c1222, y * 4));
    int stars = s_mars ? s_night : 256;
    for (int i = 0; i < 110 && stars > 40; i++) {
        uint32_t h = p_hash((uint32_t)i, 17, 5);
        px_mix((int)(h % ART_W), (int)(h >> 9) % HOR, SHINE((h >> 20) & 3 ? 0xffffff : 0xa8c8ff), stars * ((h >> 22) & 3 ? 110 : 230) / 256 * (200 + p_sin((int)(s_ms / 9) + (int)(h & 255)) / 5) / 256);
    }
    for (int i = 0; i < 260 && !s_mars; i++) { uint32_t h = p_hash((uint32_t)i, 3, 5); int x = (int)(h % ART_W); px_mix(x, 34 - x / 9 + (int)((h >> 9) % 14) - 7, SHINE(0x8a9ac8), 40); }   // the Milky Way
    if (!s_mars) {                                               // Earth hangs over the horizon and turns
        int ex = 186, ey = 20, r = 13;
        for (int k = 5; k > 0; k--) p_ellipse(ex + p_ox, ey, r + k, r + k, SHINE(0x5aa0ff), 14);
        for (int j = -r; j <= r; j++) for (int i = -r; i <= r; i++) {
            if (i * i + j * j > r * r) continue;
            int u = i * 64 / (r + 6) + (int)(s_ms / 700), land = p_noise(u, j * 3 + 40), cl = p_noise(u * 2 + (int)(s_ms / 1300), j * 5 + 9);
            uint32_t c = land > 150 ? (j * j > 90 ? 0xf0f4f8 : land > 190 ? 0xb8a060 : 0x4a9a50) : 0x2a6ac0;
            if (cl > 168) c = p_mix(c, 0xffffff, 190);
            int sh = (i + j) * 11 + 20; c = sh > 0 ? p_dark(c, p_min(sh, 225)) : c;
            px(ex + i + p_ox, ey + j, SHINE(c));
            if (sh > 150 && land > 165 && (i * 7 + j * 3) % 5 == 0) px(ex + i + p_ox, ey + j, SHINE(0xffd070));     // cities on the night side
        }
    } else {
        int m = (int)(s_ms / 260 % 300) - 20; p_disc(m + p_ox, 12, 3, SHINE(0xc8b0a0)); px(m - 1 + p_ox, 11, SHINE(0x9a8478)); p_disc(210 - m / 3 + p_ox, 20, 1, SHINE(0xe0d0c0));     // Phobos and Deimos
        if (s_night > 160) { px(70 + p_ox, 9, SHINE(0x8ac0ff)); px(71 + p_ox, 9, SHINE(0xd8ecff)); }          // home, a blue star
        else if (day > 40) { for (int r = 9; r > 2; r -= 2) p_ellipse(150 + p_ox, 26 - day / 14, r, r, SHINE(0xfff0d8), 40); p_disc(150 + p_ox, 26 - day / 14, 2, SHINE(0xfffaf0)); }
    }
    (void)g;
    // ranges in the distance
    for (int l = 0; l < 2; l++) {
        uint32_t c = s_mars ? (l ? 0xa8583a : 0xc88060) : (l ? 0x6a6c74 : 0x4a4c56);
        if (!s_mars) c = p_mix(c, 0x04060e, l ? 0 : 60);
        for (int x = 0; x < ART_W; x++) {
            int w = x + p_ox * (l ? 2 : 1) / 5 + l * 90, h = 5 + 15 * p_noise(w * 2 / 3, l * 21 + 3) / 256 + 4 * p_noise(w * 3, 50) / 256 - l * 3;
            if (s_mars && !l && (w / 40) % 3 == 1) h = p_max(h, 14 + p_noise(w * 4, 2) / 90);                        // mesas
            for (int y = HOR + 6 - h; y < HOR + 6; y++) P[y * ART_W + x] = p_noise(w * 2 + 9, y * 4) > 140 ? p_lite(c, 26) : p_dark(c, 20);
            P[(HOR + 6 - h) * ART_W + x] = p_lite(c, 60);
        }
    }
}

static void sky_air(void)
{
    uint32_t top = p_mix(0x3f86d8, 0x0a1030, s_night), low = p_mix(s_kind == ISLE ? 0xc8e4fa : 0xd8f0f4, 0x2a2a5a, s_night);
    int dusk = s_night > 0 && s_night < 256 ? p_min(s_night, 256 - s_night) : 0;
    low = p_mix(low, 0xff9a60, dusk * 3 / 2 > 200 ? 200 : dusk * 3 / 2);
    for (int y = 0; y < ART_H; y++) for (int x = 0; x < ART_W; x++) P[y * ART_W + x] = SHINE(p_mix(top, low, y * 256 / (s_kind == ISLE ? ART_H : HOR + 6) > 256 ? 256 : y * 256 / (s_kind == ISLE ? ART_H : HOR + 6)));
    for (int i = 0; i < 70 && s_night > 90; i++) { uint32_t h = p_hash((uint32_t)i, 17, 5); px_mix((int)(h % ART_W) + p_ox, (int)(h >> 9) % HOR, SHINE(0xffffff), s_night * 3 / 5); }
    for (int i = 0; i < 6; i++) {
        uint32_t h = p_hash((uint32_t)i, 4, 8); int x = (int)((h % 330 + s_ms / (150 + (uint32_t)i * 30)) % 330) - 45, y = 6 + (int)(h >> 9) % 26;
        for (int j = 0; j < 6; j++) { uint32_t q = p_hash(h, (uint32_t)j, 2); p_puff(x + (j - 3) * 6 + p_ox, y + (int)(q >> 4) % 4 - (j == 3 ? 3 : 0), 4 + (int)(q >> 8) % 3, SHINE(p_mix(0xffffff, low, 60 + s_night / 2)), 150); }
    }
    if (s_kind == ISLE) for (int i = 0; i < 3; i++) {            // other isles drift far away
        int x = 30 + i * 90 - p_ox / 5, y = 22 + i * 7 + p_sin((int)(s_ms / 40) + i * 80) / 128; uint32_t r = p_mix(0x8a7a68, low, 120);
        for (int j = 0; j < 7; j++) p_rect(x + j + p_ox, y + j, 20 - j * 2, 1, p_dark(r, j * 8));
        p_rect(x - 1 + p_ox, y - 1, 22, 2, p_mix(0x5aa84a, low, 100));
        for (int j = 0; j < 14; j++) px_mix(x + 4 + p_ox, y + 5 + j, 0xe0f4ff, 120 - j * 8);
    }
    else {
        for (int y = HOR - 6; y < ART_H; y++) for (int x = 0; x < ART_W; x++) { uint32_t w = p_mix(0x3aa0b8, 0x1f6a9a, p_clamp(256 - (y - HOR) * 4, 0, 256)); int v = p_noise((x + p_ox) * 2 + (int)(s_ms / 70), y * 6 + (int)(s_ms / 220)); P[y * ART_W + x] = v > 185 ? p_lite(w, 70) : w; }
    }
}

// is there ground at this place? edge: 0..256 how close to the rim
static int ground_edge(int x, int y)
{
    if (s_kind == SPACE) return y >= HOR + 6 ? 256 : 0;
    int dx = (x - TW / 2) * 256 / (TW / 2 + 4), dy = (y - 100) * 256 / 50, d = (dx * dx + dy * dy) / 256 + (p_noise(x * 2, y * 2) - 128) / 4;
    return p_clamp((250 - d) * 5, 0, 256);
}

void scene_colony(uint16_t *buf, const be_game_t *g, int ci, int focus, uint32_t ms, int cam)
{
    const be_city_t *c = &g->city[ci];
    s_ms = ms;
    s_mars = c->site == BE_SITE_MARS;
    s_kind = g->era == BE_ERA_DRAGONS ? ISLE : g->era == BE_ERA_SAIL ? SEA : SPACE;
    int phase = scene_phase(ms, 120);
    s_night = p_night(phase);
    p_ox = cam; p_top = 0;
    p_glow_clear();
    if (s_kind == SPACE) sky_space(g); else sky_air();

    static uint32_t s_ground[ART_H * TW], key;
    uint32_t k0 = p_hash((uint32_t)(s_kind * 4 + s_mars), 5, 6) | 1u;
    if (k0 != key) {
        key = k0;
        static const uint32_t base[3][2] = { { 0x8e9098, 0xbe5e36 }, { 0x72b058, 0x62a868 }, { 0xe8d6a0, 0xdec890 } };
        for (int y = 0; y < ART_H; y++)
            for (int x = 0; x < TW; x++) {
                int n = p_noise(x * 3, y * 6), e = ground_edge(x, y);
                uint32_t b = base[s_kind][s_mars], q = p_hash((uint32_t)x, (uint32_t)y, 8);
                if (s_kind == SEA && e == 256) b = p_mix(b, 0x5fae58, 170);
                uint32_t v = n > 128 ? p_lite(b, (n - 128) / 3) : p_dark(b, (128 - n) / 3);
                if (s_kind == SPACE) v = p_dark(v, p_clamp(70 - (y - HOR), 0, 70));
                if (q % 19 == 0) v = p_dark(v, 60); else if (q % 23 == 0) v = p_lite(v, 50);
                if (s_mars && s_kind == SPACE && (p_noise(x, y * 8) + y * 9) % 64 < 5) v = p_dark(v, 30);       // wind ripples
                s_ground[y * TW + x] = e ? v : 0xff000000u;
            }
        if (s_kind == SPACE) for (int i = 0; i < 20; i++) {      // craters and boulders
            uint32_t h = p_hash((uint32_t)i, (uint32_t)s_mars, 99); int x = (int)(h % TW), y = HOR + 12 + (int)(h >> 10) % 84, r = 3 + (int)(h >> 20) % 11, ry = p_max(r / 3, 1);
            for (int j = -ry - 1; j <= ry + 1; j++) for (int k = -r - 1; k <= r + 1; k++) {
                int xx = x + k, yy = y + j, d = k * k * 256 / (r * r) + j * j * 256 / (ry * ry);
                if (xx < 0 || xx >= TW || yy < HOR + 6 || yy >= ART_H || d > 330) continue;
                uint32_t *p = &s_ground[yy * TW + xx]; *p = d > 220 ? (j > 0 ? p_lite(*p, 70) : p_dark(*p, 50)) : p_dark(*p, k + j * 3 < 0 ? 95 : 40);
            }
            x = (int)(h >> 5) % TW; y = HOR + 10 + (int)(h >> 14) % 88;
            for (int j = 0; j < 3 + (i & 3); j++) for (int k = 0; k < 6 + (i & 3) - j; k++) if (x + k < TW && y - j > HOR + 6) s_ground[(y - j) * TW + x + k] = k > 3 ? p_dark(base[0][s_mars], 110) : p_lite(base[0][s_mars], 30);
        }
    }
    for (int y = HOR; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) { uint32_t v = x + cam < TW && x + cam >= 0 ? s_ground[y * TW + x + cam] : 0; if (v != 0xff000000u && (s_kind != SPACE || y >= HOR + 6)) P[y * ART_W + x] = v; }
    if (s_kind != SPACE)                                         // the rim: cliffs of the isle, or surf on the beach
        for (int x = 0; x < ART_W; x++)
            for (int y = HOR + 2; y < ART_H - 1; y++) {
                if (ground_edge(x + cam, y) && !ground_edge(x + cam, y + 1)) {
                    if (s_kind == ISLE) for (int j = 1; j < 12 + p_noise((x + cam) * 4, 3) / 14 && y + j < ART_H; j++) P[(y + j) * ART_W + x] = p_dark(p_noise((x + cam) * 6, j * 9) > 128 ? 0xa08058 : 0x806040, j * 6);
                    else { int s = p_sin((int)(ms / 20) + (x + cam) * 5) / 100 + 2; for (int j = 1; j <= s; j++) if (y + j < ART_H) P[(y + j) * ART_W + x] = p_mix(P[(y + j) * ART_W + x], 0xffffff, 190 - j * 30); }
                    break;
                }
            }

    /* the base */
    static const int16_t spot[12][2] = { { 104, 84 }, { 216, 84 }, { 84, 116 }, { 238, 116 }, { 128, 138 }, { 196, 140 }, { 58, 92 }, { 262, 90 }, { 44, 128 }, { 160, 76 }, { 280, 124 }, { 90, 142 } };
    int hx = 162, hy = 108, nhab = p_min(c->lvl[BE_B_HABITAT], 8), ngh = p_min(c->lvl[BE_B_GREENHOUSE], 12 - nhab), nd = nhab + ngh;
    for (int k = 0; k < nd; k++) tube(hx, hy - 2, spot[k][0], spot[k][1] - 1);
    // solar field on the ridge, turning with the sun
    for (int k = 0; k < p_min(c->lvl[BE_B_SOLAR], 9); k++) {
        int x = 268 + (k % 3) * 20 - (k / 3) * 5, y = 72 + (k / 3) * 9;
        if (s_kind != SPACE) { p_rect(x + 5, y - 12, 2, 12, 0x8a6a44); int a = (int)(ms / 18) + k * 20; for (int q = 0; q < 4; q++) p_line(x + 6, y - 13, x + 6 + p_cos(a + q * 64) * 7 / 256, y - 13 + p_sin(a + q * 64) * 7 / 256, 0xf4ecd8); continue; }
        p_shade(x, y, 16, 2, 0, 70); p_rect(x + 7, y - 3, 2, 4, 0x9aa2ae);
        for (int j = 0; j < 6; j++) for (int i = 0; i < 15; i++) px(x + i + (5 - j) / 2, y - 8 + j, i % 5 == 4 || j == 3 ? 0x8ab0e0 : c->power < 0 ? 0x1e2c44 : 0x2450a0);
        if (s_night < 80) { int gl = (int)(ms / 60 + (uint32_t)k * 11) % 90; if (gl < 15) p_rect(x + gl, y - 7, 1, 4, 0xe8f4ff); }
    }
    // tanks, drills and the mine
    for (int k = 0; k < p_min(c->lvl[BE_B_OXYGEN], 6); k++) {
        int x = 6 + k * 9 - (k / 3) * 23, y = 78 + (k / 3) * 13;
        if (s_kind != SPACE) { p_rect(x, y - 6, 6, 6, 0x8a5a34); p_rect(x, y - 5, 6, 1, 0x4a3a2a); p_rect(x, y - 2, 6, 1, 0x4a3a2a); p_ellipse(x + 3, y - 7, 3, 1, 0x5ab0d8, 256); continue; }
        p_ellipse(x + 4, y, 5, 1, 0, 90); p_rect(x, y - 13, 7, 13, 0xf0f3f7); p_rect(x + 5, y - 13, 2, 13, 0xb0b8c4); p_ellipse(x + 3, y - 13, 3, 2, 0xffffff, 256); p_rect(x, y - 10, 7, 2, 0x3aa8e0);
        if (k == 0 && ms / 200 % 5 < 3) p_puff(x + 3 + (int)(ms / 200 % 5) * 2, y - 17 - (int)(ms / 200 % 5), 2, 0xe8f4ff, 90);
    }
    for (int k = 0; k < p_min(c->lvl[BE_B_ICE], 4); k++) {
        int x = 14 + k * 17, y = 142 - (k & 1) * 5, t = (int)(ms / 30 + (uint32_t)k * 40) % 60, dip = t < 30 ? t / 5 : (60 - t) / 5;
        if (s_kind != SPACE) { p_ellipse(x + 4, y - 1, 6, 3, 0x9a9080, 256); p_ellipse(x + 4, y - 2, 4, 2, 0x2a6a9a, 256); continue; }
        p_line(x, y, x + 5, y - 17, 0xb0b6c0); p_line(x + 10, y, x + 5, y - 17, 0x7a828e); p_rect(x + 5, y - 13 + dip, 1, 13 - dip, 0xe0b030); p_rect(x + 3, y - 14 + dip, 5, 2, 0xe0b030);
        if (dip > 4) for (int q = 0; q < 4; q++) px(x + 5 + p_sin(q * 90 + (int)ms) / 60, y - 1 - (int)(ms / 40 + (uint32_t)q) % 5, 0xa8ecff);
        px(x + 5, y - 18, ms / 500 & 1 ? SHINE(0xff4040) : 0x7a2020); if (ms / 500 & 1) p_glow(x + 5, y - 18, 9, 0xff4040, 170);
    }
    if (c->lvl[BE_B_MINE]) {
        int x = 296, y = 138; p_rect(x, y - 9, 14, 9, 0xa0a6b0); p_rect(x + 11, y - 9, 3, 9, 0x6a727e); p_line(x + 14, y - 8, x + 30, y - 15, 0xe0b030); int t = (int)(ms / 60) % 16; px(x + 14 + t, y - 10 - t * 7 / 16, 0xd8e0e8); px(x + 14 + (t + 8) % 16, y - 10 - ((t + 8) % 16) * 7 / 16, 0xc8a040);
        for (int j = 0; j < 7; j++) p_rect(x + 24 + j, y - j, 16 - j * 2, 1, p_dark(s_mars ? 0xb06040 : 0x9a9ca4, j * 6));
        p_rect(x + 3, y - 6, 4, 3, s_night > 60 ? SHINE(0xffe090) : 0x4a6a88);
    }
    if (c->lvl[BE_B_LAB]) {
        int x = 24, y = 104; if (s_kind == SPACE) { p_rect(x, y - 9, 20, 9, 0xdfe5ec); p_rect(x + 17, y - 9, 3, 9, 0xa8b0bc); p_rect(x + 2, y - 7, 12, 3, s_night > 60 ? SHINE(0xb0e8ff) : 0x4a7a98); p_rect(x + 9, y - 16, 1, 7, 0x8a929e); int a = p_sin((int)(ms / 70)) / 90; p_ellipse(x + 9 + a, y - 18, 6, 3, 0xf0f4f8, 256); p_ellipse(x + 9 + a, y - 19, 4, 2, 0xb8c4d0, 256); }
        else { p_rect(x, y - 10, 18, 10, 0xc8a070); p_tri(x - 2, y - 10, 22, 8, 0x5a4a9a, 0x3e3278); p_rect(x + 7, y - 6, 4, 6, 0x4a2e1a); }
    }
    // the landing pad: a lander comes and goes
    {
        int x = 232, y = 144, cyc = (int)(ms % 46000), alt = cyc < 6000 ? (6000 - cyc) * (6000 - cyc) / 230000 : cyc > 40000 ? (cyc - 40000) * (cyc - 40000) / 230000 : 0;
        if (s_kind == SPACE) {
            p_ellipse(x, y - 2, 22, 5, 0x5a606a, 256); p_ellipse(x, y - 3, 22, 5, 0x9298a4, 256); p_ellipse(x, y - 3, 15, 3, 0xb8bec8, 256); p_rect(x - 3, y - 4, 7, 1, 0xf0c040); p_rect(x, y - 5, 1, 3, 0xf0c040);
            for (int k = 0; k < 6; k++) { int a = k * 43; bool on = (int)(ms / 160) % 6 == k; px(x + p_cos(a) * 20 / 256, y - 3 + p_sin(a) * 4 / 256, on ? SHINE(0x80ffb0) : 0x3a5a48); if (on) p_glow(x + p_cos(a) * 20 / 256, y - 3, 8, 0x80ffb0, 170); }
            if (alt < 150) {
                int b = y - 5 - alt;
                if (alt) { int l = 6 + (int)(p_hash(ms / 40, 1, 1) % 4); for (int j = 0; j < l; j++) p_rect(x - 1, b + j, 3, 1, j < 3 ? SHINE(0xffffff) : SHINE(0x8ac0ff)); p_glow(x, b + 5, 34, 0xa0c8ff, 230); if (alt < 26) for (int k = 0; k < 10; k++) { uint32_t q = p_hash((uint32_t)k, ms / 90, 2); p_puff(x + (int)(q % 44) - 22, y - 2 - (int)(q >> 8) % 5, 3, s_mars ? 0xd89068 : 0xb8bac0, 110); } }
                p_line(x - 5, b - 5, x - 9, b + 1, 0xc8a040); p_line(x + 5, b - 5, x + 9, b + 1, 0x9a7a30); p_rect(x - 10, b + 1, 3, 1, 0xd8dce4); p_rect(x + 8, b + 1, 3, 1, 0xd8dce4);
                p_rect(x - 6, b - 7, 13, 5, 0xe0b040); p_rect(x + 4, b - 7, 3, 5, 0xa88028); p_rect(x - 5, b - 14, 11, 7, 0xf0f3f7); p_rect(x + 3, b - 14, 3, 7, 0xb0b8c4); p_rect(x - 3, b - 12, 3, 3, s_night > 60 ? SHINE(0xffe090) : 0x3a5a78); p_rect(x - 3, b - 16, 7, 2, 0xd8dce4); p_rect(x + 2, b - 19, 1, 3, 0x8a929e); p_rect(x - 5, b - 9, 11, 1, art_nation_color[0]);
            }
        } else if (s_kind == ISLE) scene_dragon(x + alt / 3, y - 6 - alt, 0xc0392b, ms, alt > 0);
        else { p_rect(x - 14, y - 2, 26, 3, 0x8a6238); int sx = x + 34 + alt; p_rect(sx - 12, y - 7, 26, 4, 0x7a4a2a); p_rect(sx - 10, y - 3, 22, 2, 0x5a3420); p_rect(sx, y - 28, 1, 21, 0x5a3a20); for (int j = 0; j < 14; j++) p_rect(sx - 7 + (j > 3 && j < 11), y - 12 - j, 14, 1, j & 1 ? 0xf8f2e0 : 0xe8dcc0); }
    }

    /* domes and people, from back to front */
    int nwalk = c->pop ? p_clamp(c->pop / 5 + 2, 2, 16) : 0;
    typedef struct { int16_t x, y, dir, step; uint8_t mark; uint32_t col; } who_t;
    who_t w[16 + 64];
    int nw = 0;
    static const uint32_t cols[6] = { 0x8ac926, 0xe08a3a, 0x4cc9f0, 0xf2c14e, 0xd64545, 0xb388eb };
    for (int k = 0; k < nwalk && nd; k++) {
        uint32_t h = p_hash((uint32_t)k, (uint32_t)ci, 7); int a = (int)(h % (uint32_t)nd), t = back_forth(ms + h % 60000, 11000 + (int)(h >> 20) % 5000);
        int ex = (h >> 8) & 1 ? 40 + (int)(h >> 9) % 250 : hx, ey = (h >> 8) & 1 ? 90 + (int)(h >> 17) % 54 : hy;
        w[nw++] = (who_t){ (int16_t)(spot[a][0] + (ex - spot[a][0]) * t / 1024), (int16_t)(spot[a][1] + 5 + (ey - spot[a][1]) * t / 1024), (int16_t)(ex > spot[a][0] ? 1 : -1), (int16_t)(ms / 110 + h % 8), 0, cols[h % 6] };
    }
    for (int i = 0; i < BE_CITIZENS && nw < 80; i++) {
        const be_citizen_t *p = &g->cit[i];
        if (!p->used || p->city != ci) continue;
        uint32_t h = p_hash((uint32_t)i, p->family, 3); int a = nd ? (int)(h % (uint32_t)nd) : 9, b = nd ? (int)((h >> 6) % (uint32_t)nd) : 9, t = back_forth(ms + (uint32_t)i * 4100, 12000);
        int x = spot[a][0] + (spot[b][0] - spot[a][0]) * t / 1024 + i % 7, y = spot[a][1] + 6 + (spot[b][1] - spot[a][1]) * t / 1024;
        if (a == b) { x = spot[a][0] + (t - 512) * 24 / 512; y = spot[a][1] + 7 + i % 4; }
        w[nw++] = (who_t){ (int16_t)x, (int16_t)y, (int16_t)(spot[b][0] >= spot[a][0] ? 1 : -1), (int16_t)(ms / 110 + (uint32_t)i), i == focus, cols[p->role < 6 ? p->role : 0] };
        if (art_person_hook) art_person_hook(i, x, y);
    }
    for (int y = HOR; y < ART_H + 4; y++) {
        for (int k = 0; k < nd; k++) if (spot[k][1] == y) dome(spot[k][0], y, k < nhab ? 13 + k % 3 : 12, k >= nhab, k);
        if (y == hy) {                                           // the hub with its mast
            dome(hx, hy, 20, false, 40);
            p_rect(hx, hy - 38, 1, 18, 0xb0b8c4); for (int k = 0; k < 9; k++) p_rect(hx + 1 + k, hy - 38 + (p_sin(k * 28 - (int)(ms / 5)) > 40), 1, 5, art_nation_color[c->owner]);
            if (be_colony_months_of_o2(g, ci) < 6 && ms / 350 & 1) { p_disc(hx, hy - 40, 2, SHINE(0xff3030)); p_glow(hx, hy - 38, 60, 0xff3030, 256); }
        }
        for (int k = 0; k < nw; k++) if (w[k].y == y) settler(w[k].x, y, w[k].step, w[k].dir, w[k].col, w[k].mark, s_kind == SPACE);
        if (y == 128) {                                          // a rover and its dust
            int t = back_forth(ms, 21000), dir = ms % 42000 < 21000 ? 1 : -1, x = 20 + t * 290 / 1024;
            if (s_kind == SPACE) {
                for (int k = 1; k < 7; k++) p_puff(x - dir * (6 + k * 4), y - 1 - k / 2, 1 + k / 2, s_mars ? 0xd89068 : 0xb0b2b8, 120 - k * 17);
                p_shade(x - 8, y + 1, 18, 1, 0, 100); p_rect(x - 8, y - 6, 16, 4, 0xe8ecf0); p_rect(x - 8, y - 3, 16, 1, 0x8a929e); p_rect(dir > 0 ? x + 1 : x - 7, y - 10, 7, 4, 0x4a7a98); p_rect(dir > 0 ? x + 1 : x - 7, y - 11, 7, 1, 0xf0f3f7); p_rect(x - dir * 5, y - 11, 1, 5, 0x9aa2ae);
                for (int k = -1; k <= 1; k++) { p_disc(x + k * 6, y - 1, 2, 0x2a2c34); px(x + k * 6, y - 1, 0x9aa2ae); }
                px(x + dir * 8, y - 5, SHINE(0xffffe0)); if (s_night > 40 || !s_mars) p_glow(x + dir * 18, y - 2, 20, 0xfff4d0, 80 + s_night / 2);
            }
        }
    }
    if (s_kind != SPACE) for (int k = 0; k < 9; k++) {           // palms, or wind-bent pines
        uint32_t h = p_hash((uint32_t)k, 6, 2); int x = 40 + (int)(h % 260), y = 66 + (int)(h >> 9) % 14, sw = p_sin((int)(ms / 16) + k * 40) > 120;
        for (int j = 0; j < 13; j++) p_rect(x + j / 5, y - j, 2, 1, j & 1 ? 0x9a7a4a : 0x7a5e38);
        for (int q = 0; q < 6; q++) { int a = q * 43 + 10; for (int r = 0; r < 8; r++) px(x + 3 + p_cos(a) * r / 256 + sw, y - 14 + p_sin(a) * r / 512 + r * r / 16, r & 1 ? 0x3a8a3a : 0x52a848); }
    }

    /* weather */
    p_ox = 0;
    bool dust = s_mars && s_kind == SPACE && (g->decision == BE_D_DUST_STORM || p_hash(g->months / 2, 1, 2) % 9 == 0);
    if (dust) {
        for (int i = 0; i < ART_W * ART_H; i++) { int v = p_noise((i % ART_W) - (int)(ms / 9), i / ART_W * 2); P[i] = p_mix(P[i] & 0xffffff, 0xd8885a, 70 + v / 3) | (P[i] & 0xff000000u); }
        for (int k = 0; k < 120; k++) { uint32_t h = p_hash((uint32_t)k, 3, 3); int x = (int)((h + ms / 4) % (ART_W + 10)) - 5, y = (int)(h >> 9) % ART_H; p_shade(x, y, 4, 1, 0xf0b080, 130); }
    }
    if (g->celebrate || scene_party_ms(ms) >= 0) scene_fireworks(art_victory ? 78 : ART_W / 2, 26, art_victory ? 62 : 90, 14, ms, (uint32_t)ci);
    p_ox = cam;
    p_finish(buf, phase, s_kind == SPACE && !s_mars ? 150 : 230, 0, 0);
}
