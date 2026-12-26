// Beyond Earth - a living town: streets, houses, workshops, great works, people, weather and light. MIT licence.
#include "be_scene.h"
#include <string.h>

#define TW ART_TOWN_W
#define HOR 42                  // the horizon
#define ROW1 81                 // feet of the back row of houses
#define ST1 82                  // first street
#define ROW2 123
#define ST2 124
#define ST_H 10
#define FRONT 135               // meadow and fields in front
static const int16_t k_cross[2] = { 107, 221 };     // the streets that lead away from you
#define CROSS_W 10

static const uint32_t k_role[] = { 0x8ac926, 0x9c6b4a, 0x4cc9f0, 0xf2c14e, 0xd64545, 0xf4f4f4 };
static const uint32_t k_skin[] = { 0xf1c27d, 0xe0ac69, 0xc68642, 0x8d5524, 0xffdbac };
static const uint32_t k_hair[] = { 0x2b1d14, 0x5a3825, 0xc8a165, 0x9a3b1e, 0x111111 };

static uint32_t s_ms;
static int s_night, s_phase, s_season, s_ter_kind, s_era;
static bool s_snow;
static uint32_t s_ground[(ART_H - HOR) * TW];

typedef struct { int16_t x, y; } pt_t;

// things that stand on the ground are painted from back to front
enum { I_HOUSE, I_TREE, I_LAB, I_THEATRE, I_WORK, I_REFINERY, I_MINE, I_MARKET, I_HOSPITAL, I_BARRACKS, I_PAD, I_PERSON, I_CART, I_LAMP, I_FIELD, I_DOG, I_BENCH };
typedef struct { int16_t x, y; uint8_t kind, a; int16_t b; uint32_t c, d; } item_t;
static item_t s_item[260];
static int s_items;
static item_t *put(int kind, int x, int y, int a, int b)
{
    item_t *i = &s_item[s_items < (int)(sizeof(s_item) / sizeof(s_item[0])) - 1 ? s_items++ : s_items];
    *i = (item_t){ (int16_t)x, (int16_t)y, (uint8_t)kind, (uint8_t)a, (int16_t)b, 0, 0 };
    return i;
}

/* ---------------- parts of buildings ---------------- */
static void shadow(int x, int y, int w)          // falls to the right by day
{
    if (s_night > 200) { p_shade(x, y, w, 2, 0, 60); return; }
    int len = 3 + (s_phase > 420 ? (s_phase - 420) / 24 : (420 - s_phase) / 60);
    for (int j = 0; j < 4; j++) p_shade(x + j, y - 1 + j / 2, w + len - j, 1, 0x081020, 62);
}
static void window(int x, int y, int w, int h, uint32_t seed)
{
    bool lit = s_night > 40 + (int)(p_hash(seed, (uint32_t)x, (uint32_t)y) % 180) && p_hash(seed, (uint32_t)(x * 7 + y), 5) % 7;
    if (lit) { p_rect(x, y, w, h, SHINE(0xffd87a)); px(x, y, SHINE(0xfff4c0)); if ((x + y) & 1) p_glow(x, y + 1, 9, 0xffb050, s_night / 2); }
    else { p_rect(x, y, w, h, 0x4a6a88); px(x, y, 0xa8c8e0); }
}
static void wall(int x, int y, int w, int h, uint32_t c)        // y = foot
{
    p_rect(x, y - h, w, h, c);
    p_rect(x, y - h, 1, h, p_lite(c, 70));
    p_rect(x + w - 2, y - h, 2, h, p_dark(c, 60));
    p_rect(x, y - 1, w, 1, p_dark(c, 80));
}
static void gable(int x, int y, int w, int h, uint32_t c)       // tiled roof, y = its lower edge
{
    for (int j = 0; j < h; j++) {
        int in = j * (w / 2 - 2) / h;
        for (int i = in; i < w - in; i++) {
            uint32_t t = ((i + (j & 1) * 2) & 3) == 0 || (j & 1) == 0 ? p_dark(c, 28) : c;
            if (s_snow && j > 1) t = p_mix(t, 0xf4f8fc, j == h - 1 ? 256 : 190);
            px(x + i, y - j, i > w - in - 4 ? p_dark(t, 50) : t);
        }
    }
    p_rect(x + w / 2 - 1 - (w / 2 - h > 0 ? 1 : 0), y - h, 4, 1, s_snow ? 0xffffff : p_lite(c, 70));
}
static void smoke(int x, int y, uint32_t seed, uint32_t c, int size)
{
    for (int k = 0; k < 5; k++) {
        int t = (int)((s_ms / 26 + seed * 37 + (uint32_t)k * 26) % 130);
        p_puff(x + t / 9 + p_sin(t * 3 + (int)seed) / 160, y - t / 5 * size, 1 + t * size / 60, c, 150 - t);
    }
}
static void flag(int x, int y, int h, uint32_t c)
{
    p_rect(x, y - h, 1, h, 0x4a4640);
    for (int k = 0; k < 9; k++) p_rect(x + 1 + k, y - h + (p_sin(k * 28 - (int)(s_ms / 5)) > 40), 1, 5, k % 4 == 3 ? p_dark(c, 40) : c);
}

/* ---------------- people ---------------- */
// a: bit 0 walking, bit 1 faces left, bit 2 child, bit 3 soldier, bit 4 suit, bit 5 tool, bit 6 marked, bit 7 lantern
static void person(const item_t *it)
{
    int x = it->x, y = it->y, a = it->a;
    bool walk = a & 1, kid = a & 4, suit = a & 16;
    int step = (int)(s_ms / 110 + (uint32_t)it->b) & 3, dir = a & 2 ? -1 : 1;
    uint32_t shirt = it->c, skin = k_skin[it->b % 5], hair = k_hair[(it->b / 5) % 5], leg = suit ? 0xc8ccd4 : (it->b & 32) ? 0x3a3a5a : 0x4a3a2e;
    int top = y - (kid ? 7 : 10) - (walk && (step & 1));
    p_shade(x - 2, y, 6, 1, 0, 80);
    int lh = kid ? 2 : 3;
    if (walk && step == 0) { p_rect(x - 1, y - lh, 1, lh, leg); p_rect(x + 2, y - lh, 1, lh, p_dark(leg, 60)); }
    else if (walk && step == 2) { p_rect(x, y - lh, 1, lh, leg); p_rect(x + 1, y - lh, 1, lh - 1, p_dark(leg, 60)); }
    else { p_rect(x, y - lh, 1, lh, leg); p_rect(x + 1, y - lh, 1, lh, p_dark(leg, 60)); }
    int bh = kid ? 3 : 4, by = top + 3;
    p_rect(x - 1, by, 4, bh, shirt); p_rect(x + 2, by, 1, bh, p_dark(shirt, 70)); px(x - 1, by, p_lite(shirt, 70));
    int swing = walk ? (step == 0 ? 1 : step == 2 ? -1 : 0) : 0;
    px(x - 2, by + 1 + (swing > 0), shirt); px(x - 2, by + 2, skin); px(x + 3, by + 1 + (swing < 0), p_dark(shirt, 40)); px(x + 3, by + 2, skin);
    if (suit) {
        p_rect(x - 1, top - 1, 4, 4, 0xffffff); p_rect(x + (dir > 0), top, 2, 2, 0xe0a030); px(x + (dir > 0), top, 0xfff0b0);
        p_rect(dir > 0 ? x - 2 : x + 3, by, 1, 3, 0xa8b0bc);
    } else {
        p_rect(x, top, 3, 3, skin); if (dir < 0) px(x - 1 + 1, top + 1, 0x2a1a12); else px(x + 2, top + 1, 0x2a1a12);
        p_rect(x, top - 1, 3, 1, hair); px(dir > 0 ? x : x + 2, top, hair);
        if (it->b & 64) px(dir > 0 ? x - 1 : x + 3, top + 1, hair);
    }
    if (a & 8) { p_rect(x + 4, top - 4, 1, 13, 0x7a5a3a); px(x + 4, top - 5, 0xf0f4ff); p_rect(x, top - 1, 3, 1, 0x8a929e); }
    if (a & 32) { bool up = s_ms / 260 & 1; p_line(x + 3, by + 1, x + 5, by + (up ? -3 : 3), 0x8a6a40); p_rect(x + 5, by + (up ? -4 : 3), 2, 1, 0xb0b8c4); }
    if (a & 128) { px(x + 4, by + 3, SHINE(0xfff0b0)); px(x + 4, by + 4, SHINE(0xffc860)); p_glow(x + 3, by + 3, 24, 0xffc070, 230); }
    if (a & 64) {
        int b = top - 8 + p_sin((int)(s_ms / 4)) / 120;
        for (int k = 0; k < 4; k++) p_rect(x - 2 + k, b + k, 7 - k * 2, 1, k ? SHINE(0xffd34d) : SHINE(0xfff2b0));
    }
}
static void cart(const item_t *it)
{
    int x = it->x, y = it->y, d = it->a & 1 ? -1 : 1;
    p_shade(x - 9, y, 19, 1, 0, 90);
    if (s_era == BE_ERA_SPACE) {
        p_rect(x - 8, y - 5, 17, 4, it->c); p_rect(x - 5, y - 8, 10, 3, p_dark(it->c, 40)); p_rect(x - 8, y - 5, 17, 1, p_lite(it->c, 90));
        p_rect(x - 4, y - 7, 4, 2, 0xa8d0e8); p_rect(x + 1, y - 7, 3, 2, 0xa8d0e8);
        p_disc(x - 5, y - 1, 1, 0x1a1a1e); p_disc(x + 5, y - 1, 1, 0x1a1a1e);
        int f = x + d * 8;
        px(f, y - 4, SHINE(0xfff4c0)); px(x - d * 8, y - 4, SHINE(0xff3030));
        if (s_night > 60) { for (int k = 0; k < 14; k++) p_shade(f + d * k, y - 4 - k / 5, 1, 2 + k / 3, SHINE(0xfff0b0), 5); p_glow(f + d * 9, y - 2, 15, 0xfff0c0, s_night * 3 / 4); }
    } else if (s_era == BE_ERA_FALL) {
        p_rect(x - 8, y - 6, 12, 5, 0x8a5a3a); p_rect(x - 8, y - 6, 12, 1, 0xa87a50); p_rect(x + 4 * d - 2, y - 8, 6, 7, 0x6a6a5a); p_rect(x + 4 * d, y - 7, 2, 2, 0x9ab0b8);
        p_disc(x - 5, y - 1, 1, 0x1a1a1e); p_disc(x + 5, y - 1, 1, 0x1a1a1e); px(x - 3, y - 4, 0x5a3a22); px(x + 1, y - 3, 0x5a3a22);
        for (int k = 0; k < 3; k++) p_puff(x - d * (10 + k * 3), y - 3 - k, 1, 0x9a8a78, 90 - k * 25);
    } else {                                                 // a horse and its cart
        bool st = s_ms / 160 & 1;
        p_rect(x - d * 9 - 4 * (d > 0) + 0, y - 6, 9, 4, 0x8a5a30); p_rect(x - d * 9 - 4 * (d > 0), y - 7, 9, 1, 0xb07a44); p_rect(x - d * 9 - 3 * (d > 0), y - 9, 7, 2, it->c);
        p_disc(x - d * 7, y - 2, 2, 0x4a2e1a); px(x - d * 7, y - 2, 0xc89a60);
        p_rect(x + d * 2 - 3 * (d < 0), y - 7, 7, 3, 0x6a4428); p_rect(x + d * 8, y - 10, 2, 4, 0x6a4428); px(x + d * 10, y - 9, 0x5a3820);
        p_rect(x + d * 3, y - 4, 1, st ? 4 : 3, 0x4a2e1a); p_rect(x + d * 7, y - 4, 1, st ? 3 : 4, 0x4a2e1a); px(x + d * 7, y - 11, 0x2a1a10);
        if (s_night > 60) { px(x - d * 5, y - 10, SHINE(0xffd070)); p_glow(x - d * 5, y - 8, 13, 0xffb050, s_night * 3 / 4); }
    }
}

/* ---------------- plants and small things ---------------- */
static void tree(int x, int y, int seed)
{
    int sway = p_sin((int)(s_ms / 14) + seed * 31) > 170;
    uint32_t h = p_hash((uint32_t)seed, 3, 9);
    if (s_ter_kind == BE_TER_DESERT) {
        if (h & 1) { p_shade(x - 1, y, 6, 1, 0, 80); p_rect(x, y - 11, 3, 11, 0x4f8a3a); p_rect(x + 2, y - 11, 1, 11, 0x38682a); p_rect(x - 3, y - 8, 2, 4, 0x4f8a3a); p_rect(x - 2, y - 5, 2, 2, 0x4f8a3a); p_rect(x + 4, y - 9, 2, 3, 0x4f8a3a); p_rect(x + 3, y - 7, 2, 2, 0x4f8a3a); if (s_season == 0) px(x + 1, y - 12, 0xff7ab0); return; }
        for (int k = 0; k < 13; k++) p_rect(x + k / 5, y - k, 2, 1, k & 1 ? 0x9a7a4a : 0x7a5e38);        // a palm
        for (int k = 0; k < 6; k++) { int a = k * 43 + 10; for (int r = 0; r < 8; r++) px(x + 3 + p_cos(a) * r / 256 + sway, y - 14 + p_sin(a) * r / 512 + r * r / 16, r & 1 ? 0x3a8a3a : 0x52a848); }
        return;
    }
    p_ellipse(x + 3, y, 6, 1, 0x081020, 70);
    bool pine = s_ter_kind == BE_TER_SNOW || (h & 3) == 0;
    if (pine) {
        uint32_t c = 0x2f6444;
        p_rect(x, y - 3, 2, 3, 0x5a3a22);
        for (int l = 0; l < 3; l++)
            for (int j = 0; j < 5; j++) {
                int w = 6 - l - j;
                for (int i = -w; i <= w + 1; i++) px(x + i + (l == 2 ? sway : 0), y - 3 - l * 4 - j, s_snow && (j > 2 || i < -w + 2) ? 0xeef4fa : i > 1 ? p_dark(c, 60) : (i + j) % 3 ? c : p_lite(c, 24));
            }
        return;
    }
    static const uint32_t leaf[4][4] = { { 0x5aa044, 0x4a9040, 0xf2a8c8, 0x6ab04c }, { 0x3a7e38, 0x2f7034, 0x458a3e, 0x346f30 }, { 0xd07a2a, 0xb84a26, 0xdca832, 0xc06030 }, { 0x7a6a5a, 0x6a5c50, 0x7a6a5a, 0x6a5c50 } };
    uint32_t c = leaf[s_season][(h >> 4) & 3];
    p_rect(x, y - 6, 2, 6, 0x6a4628); px(x + 1, y - 5, 0x4a3018);
    if (s_season == 3) {                                     // bare branches
        for (int k = 0; k < 5; k++) p_line(x, y - 5 - k, x + (k & 1 ? 5 - k / 2 : -5 + k / 2), y - 10 - k, c);
        if (s_snow) for (int k = 0; k < 5; k++) px(x + (k & 1 ? 4 - k / 2 : -4 + k / 2), y - 11 - k, 0xffffff);
        return;
    }
    int cy = y - 11;
    p_disc(x + 1, cy, 5, p_dark(c, 70)); p_disc(x + sway, cy - 1, 4, c); p_disc(x - 1 + sway, cy - 3, 2, p_lite(c, 40));
    for (int k = 0; k < 9; k++) { uint32_t q = p_hash(h, (uint32_t)k, 1); px(x - 4 + (int)(q % 10), cy - 4 + (int)(q >> 5) % 9, q & 512 ? p_lite(c, 50) : p_dark(c, 40)); }
    if (s_season == 1 && (h >> 8) % 3 == 0) for (int k = 0; k < 4; k++) px(x - 3 + (int)(h >> (k * 3)) % 8, cy - 2 + (int)(h >> (k * 3 + 5)) % 5, 0xe03a2a);
    if (s_season == 2 || (s_season == 0 && c == 0xf2a8c8)) { int t = (int)((s_ms / 30 + h) % 160); if (t < 90) px(x + p_sin(t * 5) / 60 + t / 12, cy + t / 7, p_lite(c, 30)); }    // falling leaves
}
static void lamp(int x, int y)
{
    uint32_t c = s_era == BE_ERA_SPACE ? 0x5a6270 : 0x4a3a2a;
    p_rect(x, y - 14, 1, 14, c); px(x - 1, y - 1, c); px(x + 1, y - 1, c);
    if (s_night > 30) { p_rect(x - 1, y - 16, 3, 2, SHINE(0xffe8a0)); p_glow(x, y - 8, 26, s_era == BE_ERA_SPACE ? 0xfff0d0 : 0xffb860, s_night * 3 / 4); }
    else p_rect(x - 1, y - 16, 3, 2, 0xd8d8c8);
}
static void field(int x, int y, int seed, bool famine)       // y = lower edge
{
    static const uint32_t crop[4] = { 0x86c850, 0xe0c24e, 0xcf9440, 0x7a6048 };
    uint32_t c = famine ? 0x8a6a4a : crop[s_season];
    p_rect(x, y - 13, 33, 13, 0x6e4e32);
    for (int r = 0; r < 4; r++)
        for (int i = 1; i < 32; i++) {
            int w = p_sin((int)(s_ms / 11) + i * 13 + r * 40 + seed) > 90;
            int hh = s_season == 3 || famine ? 1 : s_season == 0 ? 2 : 3;
            uint32_t k = (i + r) % 3 ? c : p_dark(c, 50);
            for (int j = 0; j < hh; j++) px(x + i + (j == hh - 1 ? w : 0), y - 1 - r * 3 - j, j == hh - 1 ? p_lite(k, 60) : k);
            if (s_snow && (i & 3)) px(x + i, y - 1 - r * 3, 0xf0f4f8);
        }
    for (int i = 0; i <= 33; i += 11) p_rect(x + i, y - 3, 1, 4, 0x8a6a44);
    p_rect(x, y - 2, 34, 1, 0xa88454);
}

/* ---------------- houses ---------------- */
static void house(int x, int y, int seed, int size, uint32_t roof)   // size 0 cottage, 1 two floors, 2 tall
{
    uint32_t h = p_hash((uint32_t)seed, 5, 77);
    static const uint32_t walls[4][4] = { { 0xeadfc8, 0xd8dde4, 0xe8d0b8, 0xf0ece0 }, { 0xe6d8b4, 0xd8c49a, 0xe0cda8, 0xcdb68a }, { 0xf4ecd8, 0xf0d8b8, 0xd8e4e0, 0xf6e6c0 }, { 0xa89c8a, 0x9a8a74, 0xb0a08c, 0x8a8680 } };
    uint32_t w = walls[s_era][h & 3];
    shadow(x, y, 17);
    if (s_era == BE_ERA_SPACE && size == 2) {                // a block of flats
        int hh = 24 + (int)(h >> 4) % 8;
        wall(x, y, 17, hh, p_mix(w, 0xb8c4d4, 120));
        for (int j = 0; j < hh - 6; j += 5) for (int i = 0; i < 4; i++) window(x + 2 + i * 4, y - hh + 3 + j, 2, 3, h + (uint32_t)(i + j));
        p_rect(x - 1, y - hh - 1, 19, 2, s_snow ? 0xf4f8fc : roof); p_rect(x + 3, y - hh - 4, 4, 3, 0x8a929e); p_rect(x + 13, y - hh - 8, 1, 7, 0x6a727e);
        if (s_ms / 700 & 1) px(x + 13, y - hh - 9, SHINE(0xff4040));
        p_rect(x + 7, y - 4, 3, 4, 0x3a4450);
        return;
    }
    int hh = size ? 15 : 9;
    wall(x + 1, y, 15, hh, w);
    if (s_era == BE_ERA_DRAGONS) {                           // timber frames
        p_rect(x + 1, y - hh, 1, hh, 0x6a4428); p_rect(x + 15, y - hh, 1, hh, 0x5a3820); p_rect(x + 1, y - hh + 6, 15, 1, 0x6a4428);
        if (size) p_line(x + 2, y - hh + 5, x + 5, y - hh + 1, 0x6a4428), p_line(x + 14, y - hh + 5, x + 11, y - hh + 1, 0x6a4428);
    }
    if (s_era == BE_ERA_FALL) { p_rect(x + 3, y - 5, 4, 3, 0x7a5a3a); p_rect(x + 11, y - hh, 4, 4, 0x6a7a80); p_line(x + 2, y - hh + 2, x + 8, y - hh + 5, 0x6a6258); }
    for (int f = 0; f <= (size ? 1 : 0); f++) { int wy = y - 7 - f * 7; window(x + 3, wy, 3, 3, h + (uint32_t)f); window(x + 11, wy, 3, 3, h + (uint32_t)f + 9); if (s_era != BE_ERA_FALL) { p_rect(x + 2, wy + 3, 5, 1, p_dark(w, 70)); p_rect(x + 10, wy + 3, 5, 1, p_dark(w, 70)); } }
    if (s_era == BE_ERA_SAIL && size) p_rect(x + 2, y - 8, 13, 1, 0x8a5a34);
    p_rect(x + 7, y - 5, 3, 5, p_dark(roof, 110)); px(x + 9, y - 3, 0xf2c14e);
    if ((h >> 6) & 1) for (int k = 0; k < 3; k++) px(x + 3 + k, y - 4 - 0, k & 1 ? 0xff7a9a : 0x4a8a3a);     // flower box
    p_rect(x + 12, y - hh - 8, 3, 6, 0x8a5a48); p_rect(x + 12, y - hh - 8, 3, 1, 0x5a3a30);
    gable(x - 1, y - hh, 19, s_era == BE_ERA_DRAGONS ? 9 : s_era == BE_ERA_SAIL ? 6 : 7, s_era == BE_ERA_FALL ? p_mix(roof, 0x7a6a5a, 150) : p_mix(roof, h & 256 ? 0xffffff : 0x000000, (int)(h >> 9) % 50));
    if ((h >> 12) % 3 || s_season == 3) smoke(x + 13, y - hh - 9, h & 63, 0xd8d8dc, 1);
}

/* ---------------- public buildings ---------------- */
static void lab(int x, int y, int lvl)
{
    shadow(x, y, 34);
    bool old = s_era == BE_ERA_DRAGONS || s_era == BE_ERA_SAIL;
    uint32_t w = old ? 0xd8cbb0 : s_era == BE_ERA_FALL ? 0xa8a498 : 0xe4eaf2;
    wall(x, y, 34, 12, w);
    if (s_era == BE_ERA_DRAGONS) {                           // a wizard's tower
        wall(x + 11, y, 12, 30, 0xb8b0a4); p_tri(x + 8, y - 30, 18, 14, 0x5a4a9a, 0x3e3278); p_rect(x + 16, y - 47, 2, 3, 0xffd34d);
        window(x + 15, y - 26, 4, 5, 3); window(x + 15, y - 16, 4, 4, 8);
        int s = p_sin((int)(s_ms / 8)); p_glow(x + 17, y - 24, 18, 0x9a80ff, 90 + s / 4);
        for (int k = 0; k < 3; k++) { int a = (int)(s_ms / 12) + k * 85; px(x + 17 + p_cos(a) * 11 / 256, y - 34 + p_sin(a) * 4 / 256, SHINE(0xc8a8ff)); }
    } else {                                                 // an observatory whose dome turns
        p_ellipse(x + 17, y - 12, 9, 9, old ? 0xb87a48 : 0x5aa0d8, 256); p_ellipse(x + 14, y - 15, 4, 4, old ? 0xd89a68 : 0x9fd0f4, 256);
        p_rect(x + 8, y - 12, 19, 5, w); p_rect(x + 8, y - 13, 19, 1, p_dark(w, 70));
        int a = p_sin((int)(s_ms / 90)) / 64;
        p_line(x + 17, y - 16, x + 17 + a, y - 24, 0x30343c); p_line(x + 18, y - 16, x + 18 + a, y - 24, 0x8a929e); if (s_night > 100) px(x + 18 + a, y - 25, SHINE(0xa0e0ff));
    }
    for (int i = 0; i < 4; i++) if (i != 1 || !old) window(x + 3 + i * 8, y - 8, 4, 4, (uint32_t)(i + 40));
    p_rect(x + 15, y - 6, 4, 6, 0x3a4a5a); if (lvl > 3) { wall(x + 27, y, 10, 17, p_dark(w, 20)); window(x + 30, y - 14, 4, 3, 61); window(x + 30, y - 8, 4, 3, 62); p_rect(x + 26, y - 18, 12, 1, 0x7a8a9a); }
    if (lvl > 6 && !old) { p_rect(x + 31, y - 24, 1, 6, 0x8a929e); p_ellipse(x + 31, y - 25, 4, 2, 0xd8dee8, 256); }
}
static void barracks(int x, int y, int lvl, uint32_t nation)
{
    shadow(x, y, 36);
    uint32_t w = s_era == BE_ERA_SPACE ? 0x8a9484 : s_era == BE_ERA_FALL ? 0x7a7068 : 0x9a9690;
    wall(x + 3, y, 30, 12, w);
    for (int i = 0; i < 30; i += 4) p_rect(x + 3 + i, y - 15, 2, 3, w);
    for (int s = 0; s < 2; s++) { int tx = x + s * 28; wall(tx, y, 8, 20 + p_min(lvl, 6), w); for (int i = 0; i < 8; i += 3) p_rect(tx + i, y - 23 - p_min(lvl, 6), 2, 3, w); window(tx + 3, y - 15, 2, 4, (uint32_t)(90 + s)); }
    for (int j = 0; j < 12; j += 4) for (int i = (j & 4) ? 0 : 3; i < 28; i += 6) p_rect(x + 5 + i, y - 11 + j, 3, 1, p_dark(w, 30));
    p_rect(x + 14, y - 8, 8, 8, 0x4a3222); p_rect(x + 17, y - 8, 1, 8, 0x2e1e14); p_rect(x + 15, y - 9, 6, 1, 0x4a3222);
    flag(x + 17, y - 12, 18, nation);
}
static void market(int x, int y, int lvl)
{
    int n = p_min(lvl, 3);
    static const uint32_t aw[3] = { 0xd64545, 0x3a7bd5, 0x3fa860 }, goods[4] = { 0xf2a03a, 0xe04a3a, 0x8ac83a, 0xf2e04e };
    for (int k = 0; k < n; k++) {
        int s = x + k * 11;
        p_shade(s, y, 11, 1, 0, 90);
        p_rect(s, y - 10, 1, 10, 0x7a5a38); p_rect(s + 9, y - 10, 1, 10, 0x7a5a38);
        p_rect(s + 1, y - 5, 8, 5, 0x9a6a3c); p_rect(s + 1, y - 5, 8, 1, 0xc08a54);
        for (int i = 0; i < 4; i++) { px(s + 1 + i * 2, y - 6, goods[(i + k) & 3]); px(s + 2 + i * 2, y - 6, p_dark(goods[(i + k) & 3], 50)); }
        for (int i = -1; i < 11; i++) p_rect(s + i, y - 14, 1, 4 + ((i >> 1) & 1), (i >> 1) & 1 ? 0xf8f4ec : aw[k]);
        p_rect(s - 1, y - 15, 12, 1, s_snow ? 0xffffff : p_dark(aw[k], 60));
        if (s_night > 60) { px(s + 5, y - 9, SHINE(0xffd070)); p_glow(s + 5, y - 6, 14, 0xffb050, s_night * 3 / 4); }
    }
}
static void refinery(int x, int y, int lvl)
{
    shadow(x, y, 32);
    if (s_era == BE_ERA_DRAGONS || s_era == BE_ERA_SAIL) {   // meadows for dragons, or a rope and tar yard: a barn with a wheel
        wall(x + 2, y, 20, 12, 0xa8683c); gable(x, y - 12, 25, 8, 0x7a4a30); p_rect(x + 9, y - 8, 7, 8, 0x4a2e1a);
        int a = (int)(s_ms / 30); for (int k = 0; k < 6; k++) p_line(x + 27, y - 8, x + 27 + p_cos(a + k * 43) * 7 / 256, y - 8 + p_sin(a + k * 43) * 7 / 256, 0x6a4a2a);
        for (int q = 0; q < 40; q++) px(x + 27 + p_cos(q * 6) * 7 / 256, y - 8 + p_sin(q * 6) * 7 / 256, 0x8a6238);
        return;
    }
    for (int k = 0; k < 2; k++) { int tx = x + 7 + k * 13; p_rect(tx - 5, y - 10, 11, 10, 0xc0c4cc); p_ellipse(tx, y - 10, 5, 3, 0xe0e4ea, 256); p_rect(tx + 3, y - 9, 3, 9, 0x8e949e); p_rect(tx - 5, y - 6, 11, 1, 0xd64545); }
    p_rect(x + 27, y - 27, 3, 27, 0x6a6e78); p_rect(x + 29, y - 27, 1, 27, 0x4a4e58); p_line(x + 12, y - 3, x + 26, y - 14, 0x9aa0aa);
    for (int j = 0; j < 27; j += 6) p_rect(x + 26, y - j - 1, 5, 1, 0x9aa0aa);
    int f = (int)(p_hash(s_ms / 70, 1, 2) % 3);
    p_disc(x + 28, y - 30 - f, 2, SHINE(0xff8020)); px(x + 28, y - 31 - f, SHINE(0xffe070)); px(x + 28, y - 33 - f, SHINE(0xffb040)); p_glow(x + 28, y - 28, 24, 0xff8030, 60 + s_night / 2 + f * 14);
    if (lvl > 3) smoke(x + 6, y - 14, 9, 0xb8bcc4, 1);
}
static void mine(int x, int y, int lvl)
{
    uint32_t rock = s_snow ? 0xc8ced6 : 0x8f7858;
    for (int j = 0; j < 24; j++) {
        int in = j * 16 / 24 + (int)(p_hash((uint32_t)j, 4, 4) % 3);
        for (int i = in; i < 42 - in * 11 / 10; i++) px(x + i, y - j, i < 19 - j / 4 ? p_lite(rock, 20 + p_noise(i * 6, j * 6) / 5) : p_dark(rock, 30 + p_noise(i * 6, j * 6) / 4));
    }
    p_rect(x + 14, y - 11, 11, 11, 0x5a3a22); p_rect(x + 16, y - 9, 7, 9, 0x140e0a); p_rect(x + 13, y - 12, 13, 2, 0x7a5232);
    px(x + 19, y - 10, SHINE(0xffd070)); p_glow(x + 19, y - 5, 16, 0xffb050, 60 + s_night / 2);
    p_rect(x + 19, y - 1, 26, 1, 0x6a6a72); for (int i = 0; i < 26; i += 4) px(x + 20 + i, y, 0x5a3a22);
    int t = (int)(s_ms / 40 % 200), c = t < 60 ? t / 3 : t < 100 ? 20 : t < 160 ? (160 - t) / 3 : 0;
    p_rect(x + 20 + c, y - 5, 7, 3, 0x7a7e88); p_rect(x + 20 + c, y - 5, 7, 1, 0xa8acb8); px(x + 21 + c, y - 2, 0x1a1a1a); px(x + 25 + c, y - 2, 0x1a1a1a);
    if (t > 60) for (int i = 0; i < 5; i++) px(x + 21 + c + i, y - 6, i & 1 ? 0x9adcf0 : 0xc8a040);
    if (lvl > 2) { p_line(x + 33, y, x + 37, y - 20, 0x7a5a38); p_line(x + 42, y, x + 37, y - 20, 0x5a4028); int a = (int)(s_ms / 20); p_disc(x + 37, y - 20, 3, 0x4a4e58); px(x + 37 + p_cos(a) * 2 / 256, y - 20 + p_sin(a) * 2 / 256, 0xd8dce4); p_line(x + 37, y - 17, x + 37, y - 2, 0x3a3a3a); }
}
static void hospital(int x, int y)
{
    shadow(x, y, 30);
    uint32_t w = s_era == BE_ERA_FALL ? 0xc8c4b8 : 0xf4f6f8;
    wall(x, y, 30, 16, w); wall(x + 9, y, 12, 23, w);
    p_rect(x - 1, y - 17, 32, 1, 0xb8c4d0); p_rect(x + 8, y - 24, 14, 1, 0xb8c4d0);
    p_rect(x + 14, y - 21, 2, 6, 0xe03a3a); p_rect(x + 12, y - 19, 6, 2, 0xe03a3a);
    for (int j = 0; j < 2; j++) for (int s = 0; s < 2; s++) { window(x + 2 + s * 21, y - 14 + j * 6, 2, 3, (uint32_t)(j + s * 3 + 70)); window(x + 6 + s * 17, y - 14 + j * 6, 2, 3, (uint32_t)(j + s * 3 + 77)); }
    p_rect(x + 12, y - 7, 6, 7, 0x6a8aa0); p_rect(x + 15, y - 7, 1, 7, 0xd8e4ec);
    if (s_night > 60) p_glow(x + 15, y - 4, 16, 0xe0f0ff, s_night / 2);
}
static void theatre(int x, int y)
{
    shadow(x, y, 32);
    wall(x + 2, y, 28, 13, 0xecdcbc);
    p_ellipse(x + 16, y - 13, 12, 9, s_era == BE_ERA_FALL ? 0x8a6a5a : 0xc85a3a, 256); p_ellipse(x + 12, y - 17, 5, 3, 0xe88a64, 256); p_rect(x + 3, y - 13, 26, 5, 0xecdcbc);
    p_rect(x + 1, y - 13, 30, 2, 0xf8ecd0); p_rect(x + 16, y - 26, 1, 4, 0xffd34d); px(x + 17, y - 26, 0xffd34d);
    for (int i = 0; i < 7; i++) { p_rect(x + 4 + i * 4, y - 11, 2, 11, 0xfff4dc); p_rect(x + 5 + i * 4, y - 11, 1, 11, 0xc8b490); }
    p_rect(x + 13, y - 8, 6, 8, 0x7a2a2a); p_rect(x + 15, y - 8, 1, 8, 0xc84a4a);
    for (int i = 0; i < 10; i++) { bool on = (i + (int)(s_ms / 220)) % 3 == 0; px(x + 2 + i * 3, y - 14, on ? SHINE(0xffe070) : 0xb88a4a); }
    if (s_night > 60) { p_glow(x + 8, y - 6, 18, 0xffc070, s_night * 2 / 3); p_glow(x + 24, y - 6, 18, 0xff90a0, s_night / 2); }
}
static void pad(const be_game_t *g, int x, int y)
{
    int fl = scene_launch_ms(s_ms);
    uint32_t c = s_era == BE_ERA_DRAGONS ? 0x9a8a70 : 0x9a9ea8;
    if (s_era == BE_ERA_SAIL) {
        p_ellipse(x + 22, y - 3, 25, 6, 0x2a78a8, 256); for (int k = 0; k < 8; k++) px(x + 4 + k * 5, y - 4 + (k & 3), (s_ms / 300 + (uint32_t)k) & 1 ? 0x8fd0ea : 0x4a98c4);
        p_rect(x - 2, y - 2, 12, 3, 0x8a6238); for (int k = 0; k < 4; k++) p_rect(x - 1 + k * 3, y - 1, 1, 3, 0x5a3e22);
    } else {
        p_ellipse(x + 21, y - 3, 23, 5, p_dark(c, 60), 256); p_ellipse(x + 21, y - 4, 23, 5, c, 256); p_ellipse(x + 21, y - 4, 14, 3, p_lite(c, 40), 256);
    }
    int rx = x + 21, ry = y - 4;
    bool ready = g->rockets && fl < 0;
    if (s_era == BE_ERA_DRAGONS) {
        if (fl >= 0) { int t = fl / 30; scene_dragon(rx + t * t / 220, ry - t * t / 90 - (t ? 6 : 0), 0xc0392b, s_ms, true); }
        else if (ready) scene_dragon(rx, ry - 2, 0xc0392b, s_ms, false);
        else if (g->rocket_build) { p_ellipse(rx, ry - 2, 11, 3, 0x9a7a44, 256); p_ellipse(rx, ry - 7, 5, 7, 0xeee4c8, 256); p_ellipse(rx - 2, ry - 10, 2, 3, 0xffffff, 256); px(rx + 2, ry - 5, 0xc86a4a); px(rx - 1, ry - 3, 0xc86a4a); if (s_ms / 900 % 4 == 0) p_line(rx - 1, ry - 9, rx + 2, ry - 6, 0x6a5a40); }
        return;
    }
    if (s_era == BE_ERA_SAIL) {
        int t = fl >= 0 ? fl * fl / 90000 : 0, bob = p_sin((int)(s_ms / 10)) > 0;
        if (fl >= 0 || ready) {
            int sx = rx + t, b = y - 4 + bob;
            p_rect(sx - 14, b - 5, 30, 4, 0x7a4a2a); p_rect(sx - 12, b - 1, 26, 2, 0x5a3420); p_rect(sx - 16, b - 7, 6, 3, 0x8a5a34); p_rect(sx - 14, b - 5, 30, 1, 0xc89a50); p_line(sx + 15, b - 5, sx + 21, b - 9, 0x5a3a20);
            for (int m = 0; m < 3; m++) { int mx = sx - 9 + m * 9, mh = m == 1 ? 27 : 21; p_rect(mx, b - mh, 1, mh - 5, 0x5a3a20); for (int k = 0; k < 2; k++) { int w = 7 - k * 2, sy = b - 9 - k * 8 - (m == 1) * 3; for (int j = 0; j < 6; j++) p_rect(mx - w / 2 + (j > 1 && j < 5), sy - j, w, 1, j & 1 ? 0xf8f2e0 : 0xe8dcc0); } p_rect(mx + 1, b - mh, 3, 2, art_nation_color[0]); }
            for (int k = 0; k < 3; k++) { px(sx - 8 + k * 7, b - 3, SHINE(0xffd070)); }
        } else if (g->rocket_build) { for (int k = 0; k < 7; k++) p_rect(rx - 12 + k * 4, y - 12 + (k == 0 || k == 6 ? -2 : 0), 1, 8, 0xe0a850); p_rect(rx - 13, y - 5, 27, 2, 0x8a5a34); p_rect(rx, y - 24, 1, 14, 0xe0a850); }
        return;
    }
    // gantry
    for (int j = 0; j < 34; j++) { px(x + 33, y - 5 - j, 0xc84a3a); px(x + 38, y - 5 - j, 0xa83a2e); if (j % 5 == 0) p_rect(x + 33, y - 5 - j, 6, 1, 0xc84a3a); px(x + 33 + j % 5, y - 5 - j, 0xa83a2e); }
    if (s_ms / 600 & 1) { px(x + 35, y - 41, SHINE(0xff3030)); p_glow(x + 35, y - 41, 9, 0xff3030, 160); }
    int up = fl < 0 ? 0 : fl < 700 ? 0 : (fl - 700) * (fl - 700) / 90000 + (fl - 700) / 120;
    if (fl >= 0 || ready) {
        int by = ry - up;
        if (fl >= 0) {
            for (int k = 0; k < 26; k++) {                   // smoke rolls over the ground, a trail hangs in the air
                uint32_t q = p_hash((uint32_t)k, 3, 17);
                int age = fl - k * 60;
                if (age < 0) continue;
                if (k < 14) p_puff(rx + (int)(q % 60 - 30) * p_min(age, 2200) / 2200, ry - 1 - (int)(q >> 8) % 7 - age / 700, 3 + p_min(age / 420, 6), 0xe4e4ea, p_clamp(210 - age / 24, 0, 200));
                else if (up > (k - 14) * 9) p_puff(rx + (int)(q % 3) - 1, ry - (k - 14) * 9, 3 + p_min(age / 900, 3), 0xe8e8ee, p_clamp(200 - age / 30, 0, 190));
            }
            int f = (int)(p_hash(s_ms / 40, 2, 2) % 4), len = 8 + f + p_min(up / 6, 8);
            for (int j = 0; j < len; j++) { int w = p_max(1, 5 - j * 5 / len); p_rect(rx - w / 2, by + j, w, 1, j < len / 3 ? SHINE(0xffffe0) : j < len * 2 / 3 ? SHINE(0xffc040) : SHINE(0xff6a20)); }
            p_glow(rx, by + 6, 64, 0xffa850, 256);
        }
        p_rect(rx - 3, by - 22, 7, 20, 0xf4f6fa); p_rect(rx + 2, by - 22, 2, 20, 0xb8c0cc); p_tri(rx - 3, by - 23, 7, 7, 0xe04a3a, 0xa83028); p_rect(rx - 3, by - 12, 7, 2, art_nation_color[0]); p_rect(rx - 1, by - 18, 2, 2, 0x4a90c8); px(rx - 1, by - 18, 0xc8e8ff);
        p_tri(rx - 6, by - 1, 4, 6, 0xe04a3a, 0xe04a3a); p_tri(rx + 3, by - 1, 4, 6, 0xa83028, 0xa83028); p_rect(rx - 2, by - 2, 5, 2, 0x4a4e58);
        if (fl < 0) { p_rect(rx + 4, by - 16, 8, 1, 0xc84a3a); if (s_ms / 90 % 3) p_puff(rx - 5 - (int)(s_ms / 90 % 7), by - 9, 2, 0xf0f4fa, 90); }
    } else if (g->rocket_build) {
        int built = p_clamp(20 - g->rocket_build * 4, 4, 18);
        p_rect(rx - 3, ry - built, 7, built, 0xd8dce4);
        for (int j = 0; j < 26; j += 6) p_rect(rx - 6, ry - j, 13, 1, 0xe0a030);
        p_rect(rx - 6, ry - 26, 1, 26, 0xe0a030); p_rect(rx + 6, ry - 26, 1, 26, 0xe0a030);
        if (p_hash(s_ms / 120, 1, 1) % 3 == 0) { px(rx - 3 + (int)(s_ms / 120 % 7), ry - built, SHINE(0xffffff)); p_glow(rx, ry - built, 14, 0xa0d0ff, 200); }
    }
}

/* ---------------- great works ---------------- */
static void great_work(int w, int x, int y, int done)            // done 0..30; x = left edge of a 48 px lot
{
    int cx = x + 24;
    shadow(x + 2, y, 44);
    int full = 46;
    if (done < BE_WORK_MONTHS) p_top = y - full * done / BE_WORK_MONTHS;
    uint32_t stone = s_era == BE_ERA_FALL ? 0xb0a898 : 0xe8e0cc, gold = 0xf2c84a;
    int gl = s_night / 2;
    switch (w) {
    case BE_W_LIBRARY:
        wall(x + 3, y, 42, 20, stone); p_tri(x + 1, y - 22, 46, 10, stone, p_dark(stone, 50)); p_rect(x + 1, y - 23, 46, 2, p_lite(stone, 60));
        for (int i = 0; i < 7; i++) { p_rect(x + 5 + i * 6, y - 20, 3, 18, 0xfffaf0); p_rect(x + 7 + i * 6, y - 20, 1, 18, p_dark(stone, 60)); }
        for (int k = 0; k < 3; k++) p_rect(x + 1 - k, y - 1 - k + 2, 46 + k * 2, 1, p_dark(stone, k * 20));
        p_rect(cx - 3, y - 11, 6, 10, 0x4a3222); p_ellipse(cx, y - 26, 3, 3, gold, 256); p_rect(cx - 4, y - 38, 9, 5, 0xffffff); p_rect(cx, y - 38, 1, 5, 0xa89a80); p_rect(cx, y - 33, 1, 3, stone);
        p_glow(cx, y - 8, 30, 0xffd890, gl);
        break;
    case BE_W_HARBOUR:
        wall(x + 6, y, 36, 12, 0xd8b890); for (int i = 0; i < 5; i++) window(x + 9 + i * 7, y - 9, 3, 4, (uint32_t)i + 200);
        for (int k = 0; k < 4; k++) { int ww = 20 - k * 4; wall(cx - ww / 2, y - 12 - k * 7, ww, 7, k & 1 ? 0xf0d8b0 : 0xd8b890); p_rect(cx - ww / 2 - 1, y - 19 - k * 7, ww + 2, 1, gold); window(cx - 2, y - 17 - k * 7, 4, 3, (uint32_t)k + 210); }
        { int a = (int)(s_ms / 16); p_rect(cx - 1, y - 44, 3, 4, SHINE(0xfff4c0)); if (s_night > 60) for (int r = 3; r < 60; r++) { int d = p_cos(a) * r / 256; for (int j = -r / 12; j <= r / 12; j++) px_mix(cx + d, y - 42 + j, SHINE(0xfff0b0), p_clamp(90 - r, 0, 90)); } p_glow(cx, y - 42, 20, 0xfff0b0, 80 + gl); }
        break;
    case BE_W_GARDENS:
        for (int k = 0; k < 4; k++) { int ww = 44 - k * 10, ty = y - k * 9; wall(cx - ww / 2, ty, ww, 9, stone); for (int i = 0; i < ww; i++) { uint32_t q = p_hash((uint32_t)i, (uint32_t)k, 31); p_rect(cx - ww / 2 + i, ty - 11 + (int)(q % 2), 1, 2 + (int)(q >> 4) % 4, q & 64 ? 0x4a9a40 : 0x3a8038); if ((q >> 8) % 6 == 0) px(cx - ww / 2 + i, ty - 11, (q >> 12) & 1 ? 0xff8ac0 : 0xffe060); } }
        for (int j = 0; j < 27; j++) { p_rect(cx - 2, y - 27 + j, 4, 1, ((uint32_t)j - s_ms / 45) % 5 < 2 ? 0xd8f4ff : 0x6ac0e8); } p_ellipse(cx, y, 7, 2, 0x9adcf4, 256);
        p_rect(cx, y - 40, 2, 5, 0x6a4628); p_disc(cx, y - 42, 4, 0x4aa048); p_disc(cx - 1, y - 43, 2, 0x7ac86a);
        break;
    case BE_W_FORTRESS:
        if (s_era == BE_ERA_SPACE) { p_ellipse(cx, y - 2, 22, 30, 0x8fb8d8, 110); p_rect(x, y - 1, 48, 12, 0); for (int a = 128; a < 256; a += 2) px_mix(cx + p_cos(a) * 22 / 256, y - 2 + p_sin(a) * 30 / 256, 0xffffff, 170); for (int k = -14; k < 15; k += 7) for (int j = 0; j < 30; j++) px_mix(cx + k * p_cos(j * 2) / 256, y - 2 - j, 0xffffff, 60); }
        for (int s = 0; s < 3; s++) { int tx = x + 2 + s * 17, th = s == 1 ? 34 : 25; wall(tx, y, 11, th, 0x9a9aa2); for (int i = 0; i < 11; i += 4) p_rect(tx + i, y - th - 3, 3, 3, 0x9a9aa2); window(tx + 4, y - th + 6, 2, 5, (uint32_t)s + 220); }
        wall(x + 4, y, 40, 14, 0x8a8a94); for (int i = 0; i < 40; i += 4) p_rect(x + 4 + i, y - 16, 2, 2, 0x8a8a94); p_rect(cx - 4, y - 9, 8, 9, 0x3a2a1e); p_rect(cx - 3, y - 10, 6, 1, 0x3a2a1e);
        flag(cx - 1, y - 36, 9, art_nation_color[0]);
        break;
    case BE_W_CATHEDRAL:
        wall(x + 6, y, 36, 17, stone); gable(x + 4, y - 17, 40, 8, 0x5a7aa0);
        for (int s = 0; s < 2; s++) { int tx = x + 5 + s * 29; wall(tx, y, 9, 30, p_lite(stone, 20)); p_tri(tx - 1, y - 30, 11, 14, 0x5a7aa0, 0x3e5a80); px(tx + 4, y - 45, gold); window(tx + 3, y - 26, 3, 6, (uint32_t)s + 230); }
        { static const uint32_t gl2[5] = { 0xe05a5a, 0xf2c84a, 0x5ab0e8, 0x7ad070, 0xb87ae0 }; for (int j = -4; j <= 4; j++) for (int i = -4; i <= 4; i++) if (i * i + j * j < 19) px(cx + i, y - 18 + j, s_night > 60 ? SHINE(gl2[(i + j + 8) % 5]) : gl2[(i + j + 8) % 5]); }
        p_rect(cx - 3, y - 10, 7, 10, 0x5a3a26); p_rect(cx, y - 10, 1, 10, 0x3a2418); for (int k = 0; k < 4; k++) window(x + 15 + k * 5 + (k > 1 ? 1 : 0), y - 8, 2, 5, (uint32_t)k + 240);
        p_glow(cx, y - 16, 26, 0xffc0a0, gl);
        break;
    case BE_W_SKYPORT:
        for (int j = 0; j < 40; j++) { int ww = 5 + (j < 12 ? (12 - j) : 0) + (j > 30 ? (j - 30) / 2 : 0); p_rect(cx - ww / 2, y - j, ww, 1, (j & 7) == 7 ? 0xa8b0bc : 0xe4e8ee); p_rect(cx + ww / 2 - 1, y - j, 2, 1, 0xa0a8b4); }
        p_ellipse(cx, y - 38, 17, 4, 0xc8d0da, 256); p_ellipse(cx, y - 40, 17, 4, 0xf0f4f8, 256); for (int k = 0; k < 8; k++) { int a = k * 32 + (int)(s_ms / 40); px(cx + p_cos(a) * 15 / 256, y - 39 + p_sin(a) * 3 / 256, SHINE(k & 1 ? 0xff6050 : 0x60ff90)); }
        if (s_era == BE_ERA_DRAGONS) scene_dragon(cx - 2, y - 45, 0x3f9a5a, s_ms, false); else { p_rect(cx - 6, y - 45, 12, 4, 0xf4f6fa); p_tri(cx + 5, y - 41, 6, 4, 0xd8dce4, 0xb8c0cc); p_rect(cx - 7, y - 48, 3, 4, art_nation_color[0]); }
        p_glow(cx, y - 36, 30, 0xc0e0ff, gl);
        break;
    case BE_W_ASSEMBLY:
        wall(x + 4, y, 40, 11, 0xdfe6ee); p_ellipse(cx, y - 11, 19, 11, 0x7ab0d0, 256); p_ellipse(cx - 6, y - 16, 7, 4, 0xb8dcf0, 256); p_rect(x + 4, y - 11, 40, 9, 0xdfe6ee); p_rect(x + 3, y - 12, 42, 2, 0xf8fafc);
        for (int i = 0; i < 6; i++) window(x + 7 + i * 6, y - 8, 4, 5, (uint32_t)i + 250);
        for (int n = 0; n < BE_NATIONS; n++) flag(x + 3 + n * 12, y - 1, 24, art_nation_color[n]);
        p_ellipse(cx, y - 27, 5, 5, 0x3a8ac0, 256); p_ellipse(cx - 1 + p_sin((int)(s_ms / 40)) / 128, y - 28, 2, 2, 0x5ab060, 256);
        break;
    default:                                                 // the Ark: a great ship under glass
        p_rect(x + 2, y - 4, 44, 4, 0x8a929e); p_ellipse(cx, y - 14, 21, 10, 0xd8dee8, 256); p_ellipse(cx, y - 18, 19, 8, 0xf4f6fa, 256);
        for (int i = 0; i < 5; i++) { p_ellipse(x + 8 + i * 8, y - 20, 3, 5, 0x8ae0a0, 170); px(x + 7 + i * 8, y - 23, 0xffffff); px(x + 8 + i * 8, y - 17, 0x2f7a3a); px(x + 9 + i * 8, y - 18, 0x3a9a44); }
        for (int i = 0; i < 9; i++) px(x + 6 + i * 5, y - 10, ((uint32_t)i + s_ms / 200) % 4 ? 0x5a6a7a : SHINE(0x80e0ff));
        p_tri(x + 38, y - 12, 12, 9, 0xe8ecf2, 0xb8c0cc); p_glow(cx, y - 18, 34, 0x90ffb0, 40 + gl); flag(cx, y - 26, 12, art_nation_color[0]);
        break;
    }
    p_top = 0;
    if (done < BE_WORK_MONTHS) {                             // scaffolds and a crane that turns
        int t = y - full * done / BE_WORK_MONTHS;
        for (int k = 0; k < 7; k++) p_rect(x + 2 + k * 7, p_max(t - 6, y - full), 1, y - p_max(t - 6, y - full), 0xb08a50);
        for (int j = y - 6; j > p_max(t - 6, y - full); j -= 7) p_rect(x + 2, j, 44, 1, 0xd8b070);
        int a = p_sin((int)(s_ms / 60)) * 20 / 256;
        p_rect(x + 44, y - 52, 2, 52, 0xe0b030); p_rect(p_min(x + 45, x + 45 - 26 + a), y - 52, 32, 1, 0xe0b030); p_line(x + 45, y - 57, x + 25 + a, y - 52, 0xc89a28);
        int hook = x + 24 + a; p_rect(hook, y - 51, 1, 10, 0x3a3a3a); p_rect(hook - 2, y - 41, 5, 3, stone);
    }
}

/* ---------------- sky, hills and ground ---------------- */
static void sky(const be_game_t *g, const be_city_t *c, bool coast, bool rain)
{
    static const struct { int16_t at; uint32_t top, low; } key[] = {
        { 0, 0x5a90d0, 0xf4d0a8 }, { 70, 0x3f86d8, 0xb8dcf0 }, { 540, 0x3f86d8, 0xc0e0f0 }, { 640, 0x4a5aa8, 0xffb060 }, { 690, 0x3a2a68, 0xf0704a },
        { 745, 0x0a1030, 0x2a2a58 }, { 940, 0x080e2a, 0x1e2850 }, { 985, 0x38407a, 0xe89a90 }, { 1024, 0x5a90d0, 0xf4d0a8 } };
    int k = 0;
    while (s_phase >= key[k + 1].at) k++;
    int f = (s_phase - key[k].at) * 256 / (key[k + 1].at - key[k].at);
    uint32_t top = p_mix(key[k].top, key[k + 1].top, f), low = p_mix(key[k].low, key[k + 1].low, f);
    if (s_era == BE_ERA_FALL) { top = p_mix(top, 0x8a6a4a, 110); low = p_mix(low, 0xd89a60, 110); }
    if (rain) { uint32_t gr = p_mix(0x7a8694, 0x141a28, s_night); top = p_mix(top, gr, 180); low = p_mix(low, gr, 150); }
    for (int y = 0; y < HOR + 4; y++) {
        uint32_t cc = SHINE(p_mix(top, low, y * 256 / (HOR + 4)));
        for (int x = 0; x < ART_W; x++) P[y * ART_W + x] = cc;
    }
    int save = p_ox;
    p_ox = 0;
    if (s_night > 90 && !rain)
        for (int i = 0; i < 90; i++) {
            uint32_t h = p_hash((uint32_t)i, 7, 21);
            int tw = p_sin((int)(s_ms / 7) + (int)(h & 255));
            px_mix((int)(h % ART_W), (int)(h >> 9) % HOR, SHINE((h >> 20) & 3 ? 0xffffff : 0xffd8a8), (s_night - 90) * (180 + tw / 4) / 166 * ((h >> 22) & 1 ? 256 : 130) / 256);
        }
    // sun and moon travel over the town
    int sun = (s_phase + 90) & 1023;
    if (sun < 790) {
        int x = sun * 280 / 790 - 20, y = 40 - p_sin(sun * 128 / 790) * 34 / 256;
        bool lowsun = y > 24;
        uint32_t cs = SHINE(lowsun ? 0xffa050 : 0xfff6c8);
        for (int r = 16; r > 5; r -= 2) p_ellipse(x, y, r, r, cs, rain ? 4 : 12);
        if (!rain) p_disc(x, y, 5, cs);
    }
    if (s_night > 60) {
        int m = (s_phase + 1024 - 690) & 1023, x = m * 260 / 320 - 6, y = 26 - p_sin(m * 128 / 330) * 16 / 256;
        for (int r = 12; r > 5; r -= 2) p_ellipse(x, y, r, r, SHINE(0xc8d8ff), 14);
        p_disc(x, y, 5, SHINE(0xf0f0e4)); px(x - 2, y - 1, SHINE(0xc8c8c0)); px(x + 1, y + 2, SHINE(0xc8c8c0)); px(x + 2, y - 2, SHINE(0xd0d0c8));
        if (g->moon_city) { px(x + 1, y, SHINE(0xffc040)); px(x + 2, y + 1, SHINE(0xffc040)); }       // lights on the Moon: our people
        px(x + 40 > 236 ? x - 40 : x + 40, 9, SHINE(0xff7a50)); if (g->mars_city) px((x + 40 > 236 ? x - 40 : x + 40) + 1, 9, SHINE(0xffd0a0));
    }
    if (g->decision == BE_D_COMET || (g->months % 190 < 8 && s_night > 100)) {                      // a comet
        int x = 60 + (int)(s_ms / 160 % 120), y = 10 + (int)(s_ms / 160 % 120) / 10;
        for (int j = 0; j < 40; j++) for (int w = -j / 12; w <= j / 12; w++) px_mix(x - j, y - j / 3 + w, SHINE(0xb8e8ff), 170 - j * 4);
        p_disc(x, y, 1, SHINE(0xffffff));
    }
    if ((g->achievements & BE_ACH_SATELLITE) && s_era != BE_ERA_DRAGONS && s_era != BE_ERA_SAIL && s_night > 60)
        for (int i = 0; i < 1 + (g->launches > 4) + (g->launches > 10); i++) { int x = (int)((s_ms / (uint32_t)(60 + i * 23) + (uint32_t)i * 90) % 300) - 20; px(x, 6 + i * 6 + x / 40, SHINE(0xffffff)); px_mix(x - 1, 6 + i * 6 + x / 40, SHINE(0xffffff), 90); }
    // clouds
    for (int i = 0; i < (rain ? 9 : 4); i++) {
        uint32_t h = p_hash((uint32_t)i, 4, (uint32_t)c->x);
        int x = (int)((h % 320 + s_ms / (170 + (uint32_t)i * 30)) % 320) - 40, y = 5 + (int)(h >> 9) % 20;
        uint32_t cc = SHINE(p_mix(rain ? 0x8a94a4 : 0xffffff, low, 60 + s_night / 2));
        for (int j = 0; j < 6; j++) { uint32_t q = p_hash(h, (uint32_t)j, 2); p_puff(x + (j - 3) * 6 + (int)(q % 4), y + (int)(q >> 4) % 4 - (j == 3 || j == 2 ? 3 : 0), 4 + (int)(q >> 8) % 3, cc, 150 - s_night / 4); }
    }
    if (s_era == BE_ERA_DRAGONS && (g->achievements & BE_ACH_SATELLITE)) for (int i = 0; i < 1 + (g->launches > 4); i++) scene_dragon_small((int)((s_ms / (uint32_t)(45 - i * 9) + (uint32_t)i * 130) % 300) - 20, 10 + i * 9 + p_sin((int)(s_ms / 30)) / 80, i ? 0x3fae5a : 0xd04a30, s_ms);
    else if (s_night < 80 && !rain) for (int i = 0; i < 5; i++) { int x = (int)((s_ms / 55 + (uint32_t)(i * 9)) % 420) - 60, y = 14 + (i % 3) * 3 + i, fl = p_sin((int)(s_ms / 2) + i * 60) > 0; px(x, y, 0x30343c); px(x - 1, y - fl, 0x30343c); px(x + 1, y - fl, 0x30343c); px(x - 2, y - fl, 0x30343c); px(x + 2, y - fl, 0x30343c); }

    // hills in the distance, or the sea
    static const uint32_t far_c[7] = { 0x6a8ab0, 0x6a8ab0, 0x6f9a80, 0x4f8068, 0x7f88a0, 0xc8a078, 0xb8c8d8 };
    for (int layer = 0; layer < 2; layer++) {
        if (coast && layer) break;
        uint32_t cc = p_mix(far_c[s_ter_kind], low, layer ? 40 : 130);
        if (s_snow) cc = p_mix(cc, 0xe8f0f8, 110);
        int o = save * (layer ? 2 : 1) / 5 + c->x * 13 + layer * 50, amp = s_ter_kind == BE_TER_HILL ? 20 : 9;
        for (int x = 0; x < ART_W; x++) {
            int h = amp * p_noise((x + o) * 2 / 3, layer * 17 + c->y) / 256 + amp / 2 * p_noise((x + o) * 2, 40) / 256 + (layer ? 2 : 5);
            for (int y = HOR + 4 - h; y < HOR + 4; y++) if (y >= 0) P[y * ART_W + x] = s_ter_kind == BE_TER_HILL && y < HOR - 12 + layer * 2 ? p_lite(cc, 150) : p_mix(cc, low & 0xffffff, (y - HOR + h) * 2 > 80 ? 80 : p_max((y - HOR + h) * 2, 0));
        }
    }
    if (coast) {
        for (int y = HOR - 7; y < HOR + 4; y++)
            for (int x = 0; x < ART_W; x++) {
                uint32_t w = p_mix(0x3a88b8, 0x1f5f90, (HOR + 4 - y) * 20);
                int v = p_noise((x + save / 3) * 2 + (int)(s_ms / 60), y * 9 + (int)(s_ms / 200));
                P[y * ART_W + x] = v > 190 ? p_mix(w, low & 0xffffff, 140) : w;
            }
        for (int i = 0; i < 2 + c->lvl[BE_B_MARKET] / 3; i++) {     // sails on the horizon
            int x = (int)((s_ms / (uint32_t)(190 + i * 40) + (uint32_t)i * 140 + (uint32_t)c->x * 20) % 300) - 30 - save / 6, y = HOR - 1 + i;
            p_rect(x - 4, y, 9, 2, 0x5a3a24); p_rect(x - 3, y - 6, 3, 5, 0xf4f0e4); p_rect(x + 1, y - 8, 3, 7, 0xf4f0e4); p_rect(x, y - 8, 1, 8, 0x4a3020);
            if (s_night > 60) { px(x + 4, y - 1, SHINE(0xffd070)); p_glow(x + 4, y, 8, 0xffc060, 120); }
        }
    }
    // the far side of a big town
    int n = p_clamp(c->pop / 500, 0, 26);
    for (int i = 0; i < n; i++) {
        uint32_t h = p_hash((uint32_t)i, (uint32_t)c->x, 61);
        int x = (int)(h % 300) - save * 2 / 3 + 0, w = 6 + (int)(h >> 9) % 7, hh = 6 + (int)(h >> 13) % (s_era == BE_ERA_SPACE || s_era == BE_ERA_FALL ? 8 + n : 7);
        uint32_t cc = p_mix(p_mix(s_era == BE_ERA_SPACE ? 0x7a8aa4 : s_era == BE_ERA_FALL ? 0x6a6058 : 0xa08a78, low, 90), 0, 20);
        p_rect(x, HOR + 4 - hh, w, hh, cc); p_rect(x + w - 1, HOR + 4 - hh, 1, hh, p_dark(cc, 40));
        if (s_era == BE_ERA_FALL) { p_rect(x, HOR + 4 - hh, (int)(h >> 5) % w, 3, SHINE(low)); }
        else if (s_era != BE_ERA_SPACE) p_tri(x - 1, HOR + 3 - hh, w + 2, 5, p_mix(scene_roof[c->owner], low & 0xffffff, 100), p_mix(scene_roof[c->owner], 0x202030, 110));
        if (s_night > 60 && s_era != BE_ERA_FALL) for (int j = 2; j < hh - 1; j += 3) for (int q = 1; q < w - 1; q += 2) if (p_hash(h, (uint32_t)(j * 16 + q), 3) % 3 == 0) px(x + q, HOR + 4 - hh + j, SHINE(p_mix(0xffd070, low & 0xffffff, 60)));
    }
    p_ox = save;
}

static void build_ground(const be_city_t *c)
{
    uint32_t base = s_ter_kind == BE_TER_DESERT ? 0xd6b880 : s_ter_kind == BE_TER_SNOW ? 0xdfe8ee : s_ter_kind == BE_TER_HILL ? 0x93a062 : s_ter_kind == BE_TER_FOREST ? 0x558f48 : 0x70ac50;
    if (s_season == 2 && s_ter_kind != BE_TER_DESERT && s_ter_kind != BE_TER_SNOW) base = 0x96a04e;
    if (s_season == 0 && s_ter_kind == BE_TER_PLAIN) base = 0x78b854;
    if (s_era == BE_ERA_FALL) base = p_mix(base, 0x9a8060, 120);
    if (s_snow) base = p_mix(base, 0xf0f5f9, 200);
    static const uint32_t road_c[4] = { 0x6a6e78, 0xa89a84, 0xc0a878, 0x7a7268 };
    uint32_t rd = road_c[s_era];
    if (s_snow) rd = p_mix(rd, 0xe4eaf0, 90);
    for (int y = HOR; y < ART_H; y++)
        for (int x = 0; x < TW; x++) {
            int n = p_noise(x * 3, y * 5), d = (y - HOR) * 256 / (ART_H - HOR);
            uint32_t q = p_hash((uint32_t)x, (uint32_t)y, (uint32_t)(c->x * 32 + c->y));
            uint32_t v = n > 128 ? p_lite(base, (n - 128) / 5) : p_dark(base, (128 - n) / 4);
            v = p_dark(v, 40 - d * 40 / 256);
            if (q % 13 == 0) v = p_dark(v, 40); else if (q % 17 == 0) v = p_lite(v, 50);
            if (!s_snow && q % 151 == 0 && s_season < 2 && s_ter_kind != BE_TER_DESERT) v = q & 1024 ? 0xffe070 : q & 2048 ? 0xffffff : 0xff90c0;
            bool cross = (x >= k_cross[0] && x < k_cross[0] + CROSS_W) || (x >= k_cross[1] && x < k_cross[1] + CROSS_W);
            bool st1 = y >= ST1 && y < ST1 + ST_H, st2 = y >= ST2 && y < ST2 + ST_H;
            if (st1 || st2 || (cross && y > HOR + 8)) {
                int in = st1 ? y - ST1 : st2 ? y - ST2 : 99;
                v = n > 128 ? p_lite(rd, (n - 128) / 7) : p_dark(rd, (128 - n) / 6);
                if (s_era == BE_ERA_SPACE) {
                    if ((st1 || st2) && !cross && (in == 0 || in == ST_H - 1)) v = 0xb8bcc4;
                    if ((st1 || st2) && !cross && in == 5 && (x / 5) & 1) v = 0xe8e4c8;
                    if (cross && !(st1 || st2)) { int i2 = x >= k_cross[1] ? x - k_cross[1] : x - k_cross[0]; if (i2 == 0 || i2 == CROSS_W - 1) v = 0xb8bcc4; if (i2 == 4 && (y / 3) & 1) v = 0xe8e4c8; }
                } else if (s_era == BE_ERA_DRAGONS) { if (((x + (y / 2 & 1) * 2) & 3) == 0 || (y & 1) == 0) v = p_dark(v, 28); }
                else if (q % 9 == 0) v = p_dark(v, 50);
                if (in == 0) v = p_dark(v, 30);
            }
            s_ground[(y - HOR) * TW + x] = v;
        }
}

/* ---------------- who lives where ---------------- */
static int near_cross(int x) { return x < 164 ? k_cross[0] + 4 : k_cross[1] + 4; }
// a walk from door to door along the streets; d in pixels, returns the whole length
static int route(pt_t a, pt_t b, int d, pt_t *at, int *dir)
{
    int s1 = a.y <= ROW1 + 4 ? ST1 + 5 : ST2 + 5, s2 = b.y <= ROW1 + 4 ? ST1 + 5 : b.y > FRONT ? ST2 + 5 : ST2 + 5;
    int cx = near_cross((a.x + b.x) / 2);
    pt_t p[6] = { a, { a.x, (int16_t)s1 }, { (int16_t)(s1 == s2 ? b.x : cx), (int16_t)s1 }, { (int16_t)(s1 == s2 ? b.x : cx), (int16_t)s2 }, { b.x, (int16_t)s2 }, b };
    int len = 0;
    *at = b; *dir = 1;
    bool found = false;
    for (int i = 0; i < 5; i++) {
        int dx = p[i + 1].x - p[i].x, dy = p[i + 1].y - p[i].y, l = (dx < 0 ? -dx : dx) + (dy < 0 ? -dy : dy);
        if (!found && d < len + l) { int k = d - len; at->x = (int16_t)(p[i].x + (l ? dx * k / l : 0)); at->y = (int16_t)(p[i].y + (l ? dy * k / l : 0)); *dir = dx < 0 ? -1 : 1; found = true; }
        len += l;
    }
    return len;
}

void art_town(uint16_t *buf, const be_game_t *g, int ci, int focus, uint32_t ms, int cam)
{
    const be_city_t *c = &g->city[ci];
    if (!c->used) { memset(buf, 0, ART_W * ART_H * 2); return; }
    scene_watch(g, ms);
    if (c->site != BE_SITE_EARTH) { scene_colony(buf, g, ci, focus, ms, cam); return; }
    s_ms = ms;
    s_era = g->era & 3;
    s_phase = scene_phase(ms, c->x * 8);
    s_night = p_night(s_phase);
    s_ter_kind = be_terrain(g, c->x, c->y);
    s_season = scene_season(g);
    if (s_season == 3 && s_ter_kind == BE_TER_DESERT) s_season = 2;
    s_snow = s_season == 3 || s_ter_kind == BE_TER_SNOW;
    bool coast = false;
    for (int d = 0; d < 4 && !coast; d++) coast = be_terrain(g, c->x + (d == 1) - (d == 2), c->y + (d == 0) - (d == 3)) <= BE_TER_COAST;
    bool wet = !s_snow && s_ter_kind != BE_TER_DESERT && (g->ext4.age == BE_AGE_SEAS || p_hash(g->months / 2, (uint32_t)ci, 5) % 6 == 0);
    bool storm = wet && p_hash(g->months / 2, (uint32_t)ci, 6) % 3 == 0;
    bool famine = g->nation[c->owner].food <= 0;

    static uint32_t key;
    uint32_t k0 = p_hash((uint32_t)(s_ter_kind * 64 + s_season * 8 + s_era * 2 + s_snow), (uint32_t)(c->x * 32 + c->y), 77) | 1u;
    if (k0 != key) { build_ground(c); key = k0; }
    p_top = 0;
    p_glow_clear();
    p_ox = cam;
    sky(g, c, coast, wet);
    for (int y = HOR + 4; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) P[y * ART_W + x] = x + cam >= 0 && x + cam < TW ? s_ground[(y - HOR) * TW + x + cam] : 0;
    for (int x = 0; x < ART_W; x++) { int h = p_noise((x + cam) * 2, 9) / 80; for (int j = 0; j < h; j++) if (x + cam < TW) P[(HOR + 4 - 1 - j) * ART_W + x] = p_dark(s_ground[4 * TW + p_clamp(x + cam, 0, TW - 1)], 50); }

    /* what stands in the town */
    s_items = 0;
    pt_t work[BE_R_COUNT];
    for (int i = 0; i < BE_R_COUNT; i++) work[i] = (pt_t){ (int16_t)(130 + i * 12), ST2 + 4 };
    work[BE_R_FARMER] = (pt_t){ 60, FRONT };
#define SITE(cond, kind, x, y, role, wx) if (cond) { put(kind, x, y, 0, 0); if ((role) >= 0) work[(role) < 0 ? 0 : (role)] = (pt_t){ (int16_t)((x) + (wx)), (int16_t)((y) + 1) }; }
    SITE(c->lvl[BE_B_LAB], I_LAB, 6, ROW1, BE_R_SCHOLAR, 17)
    SITE(c->lvl[BE_B_THEATRE], I_THEATRE, 48, ROW1, -1, 0)
    int wonder = be_city_wonder(g, ci), building = -1;
    for (int n = 0; n < BE_NATIONS; n++) if (g->ext2.work[n] && g->ext2.work_city[n] == ci && c->owner == n) building = n;
    if (wonder >= 0) put(I_WORK, 144, ROW1, wonder, BE_WORK_MONTHS);
    else if (building >= 0) put(I_WORK, 144, ROW1, g->ext2.work[building] - 1, p_min(g->ext2.work_done[building], BE_WORK_MONTHS - 1));
    SITE(c->lvl[BE_B_REFINERY], I_REFINERY, 236, ROW1, BE_R_ASTRONAUT, 16)
    SITE(c->lvl[BE_B_MINE], I_MINE, 288, ROW1, BE_R_MINER, 19)
    SITE(c->lvl[BE_B_MARKET], I_MARKET, 122, ROW2, BE_R_MERCHANT, 15)
    SITE(c->lvl[BE_B_HOSPITAL], I_HOSPITAL, 160, ROW2, -1, 0)
    SITE(c->lvl[BE_B_BARRACKS], I_BARRACKS, 236, ROW2, BE_R_SOLDIER, 18)
    bool port = c->owner == BE_PLAYER && be_has_tech(g, BE_T_ROCKETRY) && ci == 0;
    SITE(port, I_PAD, 284, ROW2, BE_R_ASTRONAUT, 14)
    // homes fill the free lots
    static const struct { int16_t x; int16_t y; } lot[] = { { 6, ROW2 }, { 26, ROW2 }, { 46, ROW2 }, { 66, ROW2 }, { 86, ROW2 }, { 84, ROW1 }, { 122, ROW1 }, { 198, ROW1 }, { 197, ROW2 },
                                                            { 270, ROW1 }, { 150, ROW1 }, { 172, ROW1 }, { 52, ROW1 }, { 12, ROW1 }, { 240, ROW2 }, { 290, ROW2 }, { 312, ROW2 }, { 240, ROW1 }, { 310, ROW1 } };
    pt_t home[20];
    int nh = p_min(c->pop / 350 + 3, 19), nhome = 0;
    for (int i = 0; i < 19 && nhome < nh; i++) {
        int x = lot[i].x, y = lot[i].y;
        bool used = ((i == 10 || i == 11) && (wonder >= 0 || building >= 0)) || (i == 12 && c->lvl[BE_B_THEATRE]) || (i == 13 && c->lvl[BE_B_LAB]) || (i == 14 && c->lvl[BE_B_BARRACKS]) ||
                    ((i == 15 || i == 16) && port) || (i == 17 && c->lvl[BE_B_REFINERY]) || (i == 18 && c->lvl[BE_B_MINE]);
        if (used) { continue; }
        int size = c->pop > 5000 && p_hash((uint32_t)i, (uint32_t)ci, 3) % 3 ? 2 : c->pop > 1500 && p_hash((uint32_t)i, (uint32_t)ci, 3) % 4 ? 1 : 0;
        put(I_HOUSE, x, y, size, i + ci * 20)->c = scene_roof[c->owner];
        home[nhome++] = (pt_t){ (int16_t)(x + 8), (int16_t)(y + 1) };
    }
    if (!nhome) home[nhome++] = (pt_t){ 60, ST2 };
    int nf = p_min(c->lvl[BE_B_FARM], 9);
    for (int i = 0; i < nf; i++) put(I_FIELD, 4 + i * 37, ART_H - 1, i, famine);
    // trees: behind the town, between the lots and in the meadow
    int ntree = s_ter_kind == BE_TER_FOREST ? 34 : s_ter_kind == BE_TER_DESERT ? 11 : s_ter_kind == BE_TER_SNOW ? 16 : 20;
    for (int i = 0; i < ntree; i++) {
        uint32_t h = p_hash((uint32_t)i, (uint32_t)ci, 31);
        int x = 4 + (int)(h % (TW - 8)), y = i % 5 < 3 ? HOR + 9 + (int)(h >> 10) % 9 : i % 5 == 3 ? 101 + (int)(h >> 10) % 4 : ART_H - 2;
        if ((x > k_cross[0] - 5 && x < k_cross[0] + CROSS_W + 4) || (x > k_cross[1] - 5 && x < k_cross[1] + CROSS_W + 4)) continue;
        if (y == ART_H - 2 && x < 4 + nf * 37) continue;
        put(I_TREE, x, y, 0, i + ci * 40);
    }
    static const int16_t lampx[] = { 34, 78, 114, 150, 190, 232, 268, 318 };
    for (int i = 0; i < 8; i++) { put(I_LAMP, lampx[i], ST1 + ST_H + 2, 0, 0); put(I_LAMP, lampx[i] - 9, FRONT + 1, 0, 0); }

    /* life in the streets */
    int nwalk = p_min(c->pop / 250 + 4, 30);
    if (s_night > 200) nwalk = nwalk / 5 + 1; else if (wet || g->ext4.age == BE_AGE_FEVER) nwalk /= 2;
    for (int i = 0; i < nwalk; i++) {
        uint32_t h = p_hash((uint32_t)i, (uint32_t)ci, 55);
        pt_t a = home[h % (uint32_t)nhome], b = i & 1 ? home[(h >> 8) % (uint32_t)nhome] : work[(h >> 8) % BE_R_COUNT], at;
        int dir, len = p_max(route(a, b, 0, &at, &dir), 1), pace = 46 + (int)(h >> 16) % 30, full = len * pace, t = (int)((ms + (h >> 4) % 90000) % (uint32_t)(full * 2 + 6000));
        bool there = t < full + 3000, still = (t >= full && t < full + 3000) || t >= full * 2 + 3000;
        int d = t < full ? t / pace : t < full + 3000 ? len - 1 : p_max(len - 1 - (t - full - 3000) / pace, 0);
        route(a, b, d, &at, &dir);
        if (still) continue;                                 // indoors
        bool kid = (h >> 24) % 5 == 0;
        item_t *p = put(I_PERSON, at.x - 1 + (int)(h >> 20) % 3, at.y + (int)(h >> 22) % 4 - 1, 1 | (dir * (there ? 1 : -1) < 0 ? 2 : 0) | (kid ? 4 : 0) | (s_night > 200 ? 128 : 0), (int)(h >> 5) & 127);
        p->c = kid ? 0xf0a0c0 : p_mix(k_role[h % 5], 0x806a5a, 60);
        if ((h >> 12) % 7 == 0) put(I_DOG, at.x - dir * (there ? 8 : -8), at.y + 1, dir * (there ? 1 : -1) < 0, (int)(h & 1));
    }
    int ncart = p_min(1 + c->pop / 2500 + c->lvl[BE_B_MARKET] / 3 + (g->ext4.age == BE_AGE_TRADE ? 2 : 0), 5);
    for (int i = 0; i < ncart; i++) {
        uint32_t h = p_hash((uint32_t)i, (uint32_t)ci, 12);
        int lane = i & 1, sp = 26 + (int)(h % 14), x = (int)((ms / (uint32_t)sp + (h >> 5) % 900) % (TW + 200)) - 60;
        static const uint32_t paint[5] = { 0xd84a3a, 0x3a7ad0, 0xf0c040, 0xf0f0f0, 0x4aa060 };
        item_t *q = put(I_CART, lane ? TW - x : x, (i & 2 ? ST2 : ST1) + (lane ? 5 : 10), lane, 0);
        q->c = paint[(h >> 8) % 5];
    }
    if (c->lvl[BE_B_BARRACKS] && s_night < 200) {            // soldiers drill, more of them in wartime
        int n = g->nation[c->owner].war ? 8 : 3;
        for (int i = 0; i < n; i++) { int m = back_forth(ms, 5200) * 16 / 1024; item_t *p = put(I_PERSON, 234 + m + (i % 4) * 6, ROW2 + 2 + (i / 4) * 4, 1 | 8 | (ms % 10400 >= 5200 ? 2 : 0), 7 + i * 5); p->c = p_dark(art_nation_color[c->owner], 60); }
    }
    for (int k = 0; k < BE_BATTLES; k++) {                   // the attackers storm up the front street
        const be_battle_t *b = &g->ext.battle[k];
        if (!b->months || b->to != ci || b->att >= BE_NATIONS) continue;
        for (int i = 0; i < 14; i++) {
            int m = (int)((ms / 45 + (uint32_t)(i / 2 * 11)) % (TW / 2));
            bool left = i & 1;
            item_t *p = put(I_PERSON, left ? m : TW - m, (i & 2 ? ST2 : ST1) + 4 + i % 5, 1 | 8 | (left ? 0 : 2), 9 + i * 7);
            p->c = p_dark(art_nation_color[b->att], 40);
        }
    }
    // the people we know by name
    for (int i = 0; i < BE_CITIZENS; i++) {
        const be_citizen_t *p = &g->cit[i];
        if (!p->used || p->city != ci) continue;
        pt_t a = home[(p->family * 5 + i) % nhome], b = p->age < 16 ? home[(p->family * 3 + i + 1) % nhome] : work[p->role < BE_R_COUNT ? p->role : 0], at = a;
        a.x = (int16_t)(a.x + i % 5 - 2); b.x = (int16_t)(b.x + i % 9 - 4);
        if (p->role == BE_R_FARMER && nf) b = (pt_t){ (int16_t)(12 + i * 13 % (nf * 37 - 14)), (int16_t)(ART_H - 3 - i % 6) };
        const int T = 36000;
        int t = (int)((ms + (uint32_t)i * 5550) % (uint32_t)T), dir = 1, len = route(a, b, 0, &at, &dir), d = 0, flags = 0;
        bool back = false;
        if (s_night > 200) { if (i != focus) continue; t = 0; flags = 128; }
        int walk_ms = p_min(len * 60, 11000);
        if (t < 7000) d = 0;
        else if (t < 7000 + walk_ms) { d = (t - 7000) * len / walk_ms; flags |= 1; }
        else if (t < T - walk_ms) { d = len; flags |= p->age >= 16 && p->role <= BE_R_MINER ? 32 : 0; }
        else { d = len - (t - T + walk_ms) * len / walk_ms; flags |= 1; back = true; }
        if (d >= len) at = b; else route(a, b, p_max(d, 0), &at, &dir);
        if ((dir < 0) != back) flags |= 2;
        uint32_t h = p_hash((uint32_t)p->first[0] * 131u + (uint32_t)p->first[1], p->family, (uint32_t)i);
        if (p->age < 16) flags |= 4;
        if (p->role == BE_R_SOLDIER && p->age >= 16) flags |= 8;
        if (i == focus) flags |= 64;
        put(I_PERSON, at.x - 1, at.y, flags, (int)(h & 127))->c = p->age < 16 ? 0xf08fc0 : k_role[p->role < BE_R_COUNT ? p->role : 0];
        if (art_person_hook) art_person_hook(i, at.x, at.y);
    }

    /* paint from back to front */
    static uint16_t order[260];
    for (int i = 0; i < s_items; i++) { int j = i; while (j > 0 && s_item[order[j - 1]].y > s_item[i].y) { order[j] = order[j - 1]; j--; } order[j] = (uint16_t)i; }
    for (int q = 0; q < s_items; q++) {
        const item_t *it = &s_item[order[q]];
        if (it->x > cam + ART_W + 24 || it->x < cam - 70) continue;
        switch (it->kind) {
        case I_HOUSE: house(it->x, it->y, it->b, it->a, it->c); break;
        case I_TREE: tree(it->x, it->y, it->b); break;
        case I_LAB: lab(it->x, it->y, c->lvl[BE_B_LAB]); break;
        case I_THEATRE: theatre(it->x, it->y); break;
        case I_WORK: great_work(it->a, it->x, it->y, it->b); break;
        case I_REFINERY: refinery(it->x, it->y, c->lvl[BE_B_REFINERY]); break;
        case I_MINE: mine(it->x, it->y, c->lvl[BE_B_MINE]); break;
        case I_MARKET: market(it->x, it->y, c->lvl[BE_B_MARKET]); break;
        case I_HOSPITAL: hospital(it->x, it->y); break;
        case I_BARRACKS: barracks(it->x, it->y, c->lvl[BE_B_BARRACKS], art_nation_color[c->owner]); break;
        case I_PAD: pad(g, it->x, it->y); break;
        case I_PERSON: person(it); break;
        case I_CART: cart(it); break;
        case I_LAMP: lamp(it->x, it->y); break;
        case I_FIELD: field(it->x, it->y, it->a * 50, it->b); break;
        case I_DOG: { int x = it->x, y = it->y, d = it->a ? -1 : 1; uint32_t cc = it->b ? 0x8a5a30 : 0xe8e0d0; bool st = ms / 130 & 1; p_rect(x - 2, y - 3, 5, 2, cc); p_rect(x + (d > 0 ? 3 : -4), y - 5, 2, 2, cc); px(x - 2, y - 1, cc); px(x + 2, y - 1, cc); px(x - 2 + st, y, cc); px(x + 2 - st, y, cc); px(x - d * 3, y - 4 - st, cc); break; }
        default: break;
        }
    }

    /* fire, festivals and weather */
    int fires = g->ext.burn[ci] ? 3 + g->ext.burn[ci] / 2 : c->unrest > 3 ? 2 : 0;      // after a battle, or in a revolt
    for (int k = 0; k < fires; k++) {
        const pt_t *at = &home[(k < 2 ? k : k * 3) % nhome];
        int x = at->x, y = at->y - 16;
        for (int j = 0; j < 6; j++) { uint32_t q = p_hash((uint32_t)(j + k * 9), ms / 80, 3); p_disc(x - 4 + (int)(q % 9), y - (int)(q >> 4) % 7, 1 + (j < 3), j & 1 ? SHINE(0xff7020) : SHINE(0xffc848)); }
        p_glow(x, y, 34, 0xff7030, 230); smoke(x, y - 6, (uint32_t)k + 3, 0x3a3634, 2);
    }
    if (s_night > 120 && s_season == 1 && !wet) for (int i = 0; i < 14; i++) {      // fireflies
        uint32_t h = p_hash((uint32_t)i, 6, 6); int x = (int)(h % TW) + p_sin((int)(ms / 40) + i * 30) / 30, y = 96 + (int)(h >> 10) % 50 + p_cos((int)(ms / 50) + i * 50) / 50;
        if (p_sin((int)(ms / 12) + i * 70) > 60) { px(x, y, SHINE(0xe8ff80)); p_glow(x, y, 6, 0xc8ff60, 130); }
    }
    p_ox = 0;
    if (s_season == 3 && s_ter_kind != BE_TER_DESERT) for (int i = 0; i < 130; i++) {
        uint32_t h = p_hash((uint32_t)i, 9, 9); int z = 1 + (int)(h >> 28) % 3;
        int x = (int)((h + ms / 60 * (uint32_t)z / 2 + (uint32_t)(p_sin((int)(ms / 30) + i * 20) / 60 + 300) - (uint32_t)cam * (uint32_t)z / 3 + 3000) % ART_W), y = (int)(((h >> 10) + ms * (uint32_t)z / 50) % ART_H);
        px_mix(x, y, 0xffffff, 100 + z * 50); if (z == 3) px_mix(x + 1, y, 0xffffff, 140);
    }
    else if (wet) {
        for (int i = 0; i < 150; i++) {
            uint32_t h = p_hash((uint32_t)i, 8, 8); int y = (int)(((h >> 9) + ms / 3) % (ART_H + 20)) - 10, x = (int)((h + ms / 14) % (ART_W + 20)) - 10;
            for (int j = 0; j < 5; j++) px_mix(x + j / 3, y + j, 0xc0dcf4, 80);
        }
        for (int i = 0; i < 40; i++) { uint32_t h = p_hash((uint32_t)i, ms / 140, 4); int x = (int)(h % ART_W), y = HOR + 10 + (int)(h >> 9) % 98; px_mix(x - 1, y, 0xe0f0ff, 120); px_mix(x + 1, y, 0xe0f0ff, 120); px_mix(x, y - 1, 0xe0f0ff, 90); }
        uint32_t fl = ms % 7300;
        if (storm && (fl < 90 || (fl > 160 && fl < 260))) {  // lightning
            int x = 30 + (int)(p_hash(ms / 7300, 1, 1) % 180), y = 0;
            for (int j = 0; j < HOR; j += 3) { int nx = x + (int)(p_hash((uint32_t)j, ms / 7300, 2) % 9) - 4; p_line(x, y, nx, j + 3, SHINE(0xf4f0ff)); x = nx; y = j + 3; }
            for (int i = 0; i < 4; i++) p_glow(30 + i * 60, 80, 90, 0xa0b0ff, 200);
        }
    }
    p_ox = cam;
    if (g->celebrate || scene_party_ms(ms) >= 0) if (c->owner == BE_PLAYER) { p_ox = 0; scene_fireworks(ART_W / 2, 22, 90, 10, ms, (uint32_t)ci); p_ox = cam; }
    p_finish(buf, s_phase, 256, 0, wet ? 46 : 0);
    scene_age(buf, g, ms);
}
