// Beyond Earth - pixel-art world map and living town scenes. Original code and art, MIT licence.
#include "be_art.h"
#include <stdio.h>

#include <string.h>

#define RGB(h) ((uint16_t)(((((h) >> 19) & 0x1f) << 11) | ((((h) >> 10) & 0x3f) << 5) | (((h) >> 3) & 0x1f)))

static uint16_t *B;   // target buffer for the current draw
void (*art_person_hook)(int citizen, int x, int y);

/* ------------------------------------------------------------------ */
/* primitives                                                          */
/* ------------------------------------------------------------------ */
static uint32_t h32(uint32_t a, uint32_t b, uint32_t c)
{
    uint32_t h = a * 0x9E3779B1u ^ (b + 0x7F4A7C15u) * 0x85EBCA77u ^ (c + 0x165667B1u) * 0xC2B2AE3Du;
    h ^= h >> 15; h *= 0x2C1B3C6Du; h ^= h >> 12; h *= 0x297A2D39u; h ^= h >> 15;
    return h;
}
static inline void px(int x, int y, uint16_t c)
{
    if ((unsigned)x < ART_W && (unsigned)y < ART_H) B[y * ART_W + x] = c;
}
static inline uint16_t getpx(int x, int y) { return ((unsigned)x < ART_W && (unsigned)y < ART_H) ? B[y * ART_W + x] : 0; }
static void rect(int x, int y, int w, int h, uint16_t c)
{
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) px(i, j, c);
}
static void disc(int cx, int cy, int r, uint16_t c)
{
    for (int j = -r; j <= r; j++)
        for (int i = -r; i <= r; i++)
            if (i * i + j * j <= r * r + r / 2) px(cx + i, cy + j, c);
}
static uint16_t mix(uint16_t a, uint16_t b, int t /*0..256*/)
{
    int ar = a >> 11, ag = (a >> 5) & 63, ab = a & 31;
    int br = b >> 11, bg = (b >> 5) & 63, bb = b & 31;
    return (uint16_t)((((ar * (256 - t) + br * t) >> 8) << 11) | (((ag * (256 - t) + bg * t) >> 8) << 5) | ((ab * (256 - t) + bb * t) >> 8));
}
static void line(int x0, int y0, int x1, int y1, uint16_t c, int dash)
{
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
    int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx + dy, k = 0;
    for (;;) {
        if (!dash || (k++ % dash) != 0) px(x0, y0, c);
        if (x0 == x1 && y0 == y1) break;
        int e2 = 2 * err;
        if (e2 >= dy) { err += dy; x0 += sx; }
        if (e2 <= dx) { err += dx; y0 += sy; }
    }
}

// lights are painted after the night tint
typedef struct { int16_t x, y; uint16_t c; } light_t;
static light_t s_light[80];
static int s_nlight;
static void light(int x, int y, uint16_t c)
{
    if (s_nlight < (int)(sizeof(s_light) / sizeof(s_light[0]))) s_light[s_nlight++] = (light_t){ (int16_t)x, (int16_t)y, c };
}

/* ------------------------------------------------------------------ */
/* palette                                                             */
/* ------------------------------------------------------------------ */
static const uint32_t k_nation[BE_NATIONS] = { 0x4cc9f0, 0xef476f, 0x8ac926, 0xb388eb };
static const uint32_t k_roof[BE_NATIONS]   = { 0x2f7fb0, 0xb8324f, 0x5f8f1c, 0x7d55b8 };
static const uint32_t k_role[] = { 0x8ac926, 0x9c6b4a, 0x4cc9f0, 0xf2c14e, 0xd64545, 0xf4f4f4 };
static const uint32_t k_skin[] = { 0xf1c27d, 0xe0ac69, 0xc68642, 0x8d5524, 0xffdbac };
static const uint32_t k_hair[] = { 0x2b1d14, 0x5a3825, 0xc8a165, 0x9a3b1e, 0x111111 };

int art_daytime(uint32_t frame)
{
    uint32_t t = frame % 720;
    if (t < 470) return 0;
    if (t < 530) return 1;
    if (t < 680) return 2;
    return 3;
}
const char *art_daytime_name(uint32_t frame)
{
    static const char *const n[4] = { "Day", "Dusk", "Night", "Dawn" };
    return n[art_daytime(frame)];
}
static int night_amount(uint32_t frame)   // 0..170
{
    uint32_t t = frame % 720;
    if (t < 470) return 0;
    if (t < 530) return (int)(t - 470) * 170 / 60;
    if (t < 680) return 170;
    return (int)(720 - t) * 170 / 40;
}
static int season(const be_game_t *g) { return g->month == 11 || g->month <= 1 ? 3 : g->month <= 4 ? 0 : g->month <= 7 ? 1 : 2; }

/* ------------------------------------------------------------------ */
/* world map: 30x19 tiles at 4 px                                      */
/* ------------------------------------------------------------------ */
static int s_owner[BE_MAP_H][BE_MAP_W];

static void compute_owners(const be_game_t *g)
{
    for (int y = 0; y < BE_MAP_H; y++)
        for (int x = 0; x < BE_MAP_W; x++) {
            s_owner[y][x] = -1;
            if (be_terrain(g, x, y) < BE_TER_PLAIN) continue;
            int best = -1, bd = 26;
            for (int i = 0; i < BE_CITIES; i++) {
                const be_city_t *c = &g->city[i];
                if (!c->used || c->site != BE_SITE_EARTH) continue;
                int dx = c->x - x, dy = c->y - y, d = dx * dx + dy * dy;
                if (d < bd) { bd = d; best = c->owner; }
            }
            s_owner[y][x] = best;
        }
}

// what carries people to the stars in each era: a rocket, a dragon or a ship (about 11 x 10 pixels, x,y = top left)
static void dragon(int x, int y, uint32_t frame, uint16_t body)
{
    uint16_t dark = mix(body, RGB(0x000000), 90), wing = mix(body, RGB(0xffffff), 50);
    rect(x + 3, y + 4, 5, 2, body); rect(x + 4, y + 6, 3, 1, dark);
    px(x + 8, y + 3, body); px(x + 9, y + 3, body); px(x + 9, y + 2, body); px(x + 10, y + 3, dark);
    px(x + 9, y + 2, RGB(0xffd34d));                                         // eye
    px(x + 2, y + 5, body); px(x + 1, y + 6, body); px(x, y + 6, dark);       // tail
    if ((frame / 2) & 1) { px(x + 4, y + 3, wing); px(x + 5, y + 2, wing); px(x + 6, y + 1, wing); px(x + 5, y + 3, wing); }
    else { px(x + 4, y + 7, wing); px(x + 5, y + 8, wing); px(x + 6, y + 7, wing); }
    px(x + 4, y + 7, dark); px(x + 7, y + 7, dark);                           // legs
}
static void ship(int x, int y, uint32_t frame)
{
    int bob = (int)((frame / 4) & 1);
    rect(x, y + 7 + bob, 11, 2, RGB(0x7a4a2a)); rect(x + 1, y + 9 + bob, 9, 1, RGB(0x4e2e18));
    rect(x + 5, y + bob, 1, 7, RGB(0x5a3a1a));
    rect(x + 2, y + 1 + bob, 3, 5, RGB(0xf4f0e0)); rect(x + 6, y + 2 + bob, 3, 4, RGB(0xf4f0e0));
    px(x + 5, y - 1 + bob, RGB(0xd64545));
}
static void rocket_ready(int x, int y)
{
    rect(x + 4, y + 1, 3, 10, RGB(0xf4f4f4));
    px(x + 5, y, RGB(0xd64545)); px(x + 4, y + 1, RGB(0xd64545)); px(x + 6, y + 1, RGB(0xd64545));
    px(x + 3, y + 10, RGB(0x555555)); px(x + 7, y + 10, RGB(0x555555));
}
static void vessel(const be_game_t *g, int x, int y, uint32_t frame)
{
    if (g->era == BE_ERA_DRAGONS) dragon(x, y + 2, frame, RGB(0xc0392b));
    else if (g->era == BE_ERA_SAIL) ship(x, y + 1, frame);
    else rocket_ready(x, y);
}

static void world_tile(const be_game_t *g, int tx, int ty, uint32_t frame)
{
    int t = be_terrain(g, tx, ty);
    int x0 = tx * 4, y0 = ty * 4;
    uint32_t h = h32((uint32_t)tx, (uint32_t)ty, g->map_seed);
    int sn = season(g);
    int snow = sn == 3 && (ty <= 5 || ty >= BE_MAP_H - 6 || t == BE_TER_HILL || g->map_kind == BE_MAPK_FROZEN);
    bool autumn = sn == 2, spring = sn == 0;
    switch (t) {
    case BE_TER_SEA: {
        rect(x0, y0, 4, 4, RGB(0x173f6e));
        int wx = (int)((h + frame / 6) % 16);
        if (wx < 4) px(x0 + wx, y0 + (int)(h >> 8) % 4, RGB(0x2d5d94));
        break;
    }
    case BE_TER_COAST:
        rect(x0, y0, 4, 4, RGB(0x2a6fa3));
        if (((h >> 4) + frame / 8) % 9 == 0) px(x0 + (h >> 12) % 4, y0 + (h >> 16) % 4, RGB(0x6fb3dc));
        break;
    case BE_TER_PLAIN:
        rect(x0, y0, 4, 4, snow ? RGB(0xcfd8cf) : autumn ? RGB(0x8f9a48) : RGB(0x6a9e4a));
        px(x0 + (h % 4), y0 + ((h >> 2) % 4), snow ? RGB(0xffffff) : autumn ? RGB(0xb0a050) : RGB(0x84b85c));
        if (spring && (h & 7) == 3) px(x0 + ((h >> 5) % 4), y0 + ((h >> 7) % 4), (h & 64) ? RGB(0xff9ad0) : RGB(0xfff07a));
        break;
    case BE_TER_FOREST: {
        uint16_t leaf = autumn ? ((h & 2) ? RGB(0xb8642a) : RGB(0xc88a2a)) : RGB(0x245a2a);
        rect(x0, y0, 4, 4, snow ? RGB(0xa9b8a9) : autumn ? RGB(0x7a6a32) : RGB(0x3f7a3a));
        px(x0 + 1, y0 + 1, leaf); px(x0 + 2, y0 + 1, leaf); px(x0 + 1, y0 + 2, autumn ? RGB(0x8a4a1e) : RGB(0x1d4a22));
        if (h & 1) { px(x0 + 3, y0 + 3, RGB(0x245a2a)); }
        if (snow) px(x0 + 1, y0 + 1, RGB(0xffffff));
        break;
    }
    case BE_TER_HILL:
        rect(x0, y0, 4, 4, RGB(0x8d7b5a));
        px(x0 + 1, y0 + 1, snow ? RGB(0xffffff) : RGB(0xb3a27e)); px(x0, y0 + 2, RGB(0x6e5e43)); px(x0 + 2, y0 + 2, RGB(0x6e5e43));
        break;
    case BE_TER_DESERT:
        rect(x0, y0, 4, 4, RGB(0xd2b276));
        px(x0 + (h % 4), y0 + ((h >> 3) % 4), RGB(0xe6cb94));
        break;
    default:
        rect(x0, y0, 4, 4, RGB(0xdfe7ea));
        px(x0 + (h % 4), y0 + ((h >> 3) % 4), RGB(0xffffff));
        break;
    }
    // the old world's ruins
    if (g->era == BE_ERA_FALL && t >= BE_TER_PLAIN && t != BE_TER_SNOW && (h % 11) == 0) {
        px(x0 + 1, y0 + 1, RGB(0x6a6a70)); px(x0 + 1, y0 + 2, RGB(0x50505a)); px(x0 + 2, y0 + 2, RGB(0x6a6a70));
    }
    // sandy shore on the sea-facing sides
    if (t >= BE_TER_PLAIN && t != BE_TER_SNOW) {
        uint16_t sand = RGB(0xe2d29a);
        if (be_terrain(g, tx, ty - 1) <= BE_TER_COAST) rect(x0, y0, 4, 1, sand);
        if (be_terrain(g, tx, ty + 1) <= BE_TER_COAST) rect(x0, y0 + 3, 4, 1, sand);
        if (be_terrain(g, tx - 1, ty) <= BE_TER_COAST) rect(x0, y0, 1, 4, sand);
        if (be_terrain(g, tx + 1, ty) <= BE_TER_COAST) rect(x0 + 3, y0, 1, 4, sand);
    }
}

static void world_city_icon(const be_game_t *g, int ci, uint32_t frame)
{
    const be_city_t *c = &g->city[ci];
    int cx = c->x * 4 + 2, cy = c->y * 4 + 2;
    uint16_t roof = RGB(k_roof[c->owner]), wall = RGB(0xf0e6cc);
    int n = c->pop > 5000 ? 3 : c->pop > 2000 ? 2 : 1;
    static const int8_t off[3][2] = { { -1, -1 }, { 1, 0 }, { -2, 1 } };
    for (int k = 0; k < n; k++) {
        int x = cx + off[k][0], y = cy + off[k][1];
        px(x, y, roof); px(x + 1, y, roof);
        px(x, y + 1, wall); px(x + 1, y + 1, wall);
    }
    if (ci < BE_NATIONS) {   // founding city: a flag
        px(cx + 2, cy - 3, RGB(0x333333)); px(cx + 2, cy - 2, RGB(0x333333)); px(cx + 2, cy - 1, RGB(0x333333));
        px(cx + 3, cy - 3, RGB(k_nation[c->owner])); px(cx + 4, cy - 3 + (int)((frame / 5) & 1), RGB(k_nation[c->owner]));
    }
    // unrest smoke or a war flash
    bool war = g->nation[c->owner].war != 0;
    if (war && ((frame / 4 + ci) & 3) == 0) { px(cx - 2, cy - 2, RGB(0xff5040)); px(cx + 3, cy + 2, RGB(0xffa040)); }
}

// fireworks: bursts that bloom and fade over a spot
static void fireworks(int cx, int cy, int spread, uint32_t frame, uint32_t seed)
{
    static const uint32_t cols[5] = { 0xff5a5a, 0xffd34d, 0x6fd0ff, 0x9bff7a, 0xff8ae0 };
    for (int k = 0; k < 3; k++) {
        uint32_t h = h32((uint32_t)k, seed, (frame + (uint32_t)k * 7) / 14);
        int t = (int)((frame + (uint32_t)k * 7) % 14);
        int x = cx + (int)(h % (uint32_t)(spread * 2 + 1)) - spread, y = cy + (int)((h >> 8) % 7) - 3;
        uint16_t c = RGB(cols[(h >> 16) % 5]);
        if (t < 4) { px(x, y + 8 - t * 2, RGB(0xffe8b0)); continue; }   // the rocket going up
        int r = t - 3;
        if (r > 6) continue;
        static const int8_t dir[8][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 }, { 0, -1 }, { 1, 1 }, { -1, 1 }, { 1, -1 }, { -1, -1 } };
        for (int d = 0; d < 8; d++) {
            int rr = d < 4 ? r : r * 2 / 3;
            px(x + dir[d][0] * rr, y + dir[d][1] * rr, r > 4 ? mix(c, RGB(0x202020), 120) : c);
        }
        if (r < 3) px(x, y, RGB(0xffffff));
    }
}

void art_world(uint16_t *buf, const be_game_t *g, int sel_city, int sel_kind, uint32_t frame)
{
    B = buf;
    compute_owners(g);
    for (int ty = 0; ty < BE_MAP_H; ty++)
        for (int tx = 0; tx < BE_MAP_W; tx++) world_tile(g, tx, ty, frame);
    // map is 120x76, tiles fill 120x76 exactly
    // territory tint and dotted borders
    for (int ty = 0; ty < BE_MAP_H; ty++) {
        for (int tx = 0; tx < BE_MAP_W; tx++) {
            int o = s_owner[ty][tx];
            if (o < 0) continue;
            uint16_t nc = RGB(k_nation[o]);
            for (int j = 0; j < 4; j++)
                for (int i = 0; i < 4; i++) px(tx * 4 + i, ty * 4 + j, mix(getpx(tx * 4 + i, ty * 4 + j), nc, 40));
            int r = tx + 1 < BE_MAP_W ? s_owner[ty][tx + 1] : -1;
            int d = ty + 1 < BE_MAP_H ? s_owner[ty + 1][tx] : -1;
            // borders between two nations at war become a blinking red front line
            bool hot = (frame / 3) & 1;
            uint16_t fire = hot ? RGB(0xff3b30) : RGB(0xffb020);
            if (r >= 0 && r != o) {
                bool w = (g->nation[o].war >> r) & 1;
                for (int j = 0; j < 4; j += w ? 1 : 2) { px(tx * 4 + 3, ty * 4 + j, w ? fire : nc); if (!w) px(tx * 4 + 4, ty * 4 + j + 1, RGB(k_nation[r])); }
            }
            if (d >= 0 && d != o) {
                bool w = (g->nation[o].war >> d) & 1;
                for (int i = 0; i < 4; i += w ? 1 : 2) { px(tx * 4 + i, ty * 4 + 3, w ? fire : nc); if (!w) px(tx * 4 + i + 1, ty * 4 + 4, RGB(k_nation[d])); }
            }
        }
    }
    // roads to the nearest friendly city, with carts
    for (int i = 0; i < BE_CITIES; i++) {
        const be_city_t *a = &g->city[i];
        if (!a->used || a->site != BE_SITE_EARTH) continue;
        int best = -1, bd = 1 << 30;
        for (int j = 0; j < BE_CITIES; j++) {
            const be_city_t *b = &g->city[j];
            if (j == i || !b->used || b->site != BE_SITE_EARTH || b->owner != a->owner) continue;
            int dx = a->x - b->x, dy = a->y - b->y, d = dx * dx + dy * dy;
            if (d < bd) { bd = d; best = j; }
        }
        if (best < 0 || best < i) continue;
        const be_city_t *b = &g->city[best];
        int x0 = a->x * 4 + 2, y0 = a->y * 4 + 2, x1 = b->x * 4 + 2, y1 = b->y * 4 + 2;
        line(x0, y0, x1, y1, RGB(0xb59a6a), 0);
        int len = (x1 > x0 ? x1 - x0 : x0 - x1) + (y1 > y0 ? y1 - y0 : y0 - y1) + 1;
        int p = (int)((frame / 2 + (uint32_t)i * 17) % (uint32_t)(len * 2));
        if (p > len) p = 2 * len - p;
        px(x0 + (x1 - x0) * p / len, y0 + (y1 - y0) * p / len, RGB(0x5a3a1a));
    }
    // boats sail back and forth on open water
    for (int k = 0; k < 4; k++) {
        int ty = 2 + (int)(h32((uint32_t)k, g->map_seed, 3) % (BE_MAP_H - 4));
        int run0 = -1, run1 = -1;
        for (int tx = 0; tx < BE_MAP_W; tx++) {
            if (be_terrain(g, tx, ty) <= BE_TER_COAST) { if (run0 < 0) run0 = tx; run1 = tx; }
            else if (run0 >= 0 && run1 - run0 >= 3) break;
            else run0 = -1;
        }
        if (run0 < 0 || run1 - run0 < 3) continue;
        int span = (run1 - run0) * 4;
        int p = (int)((frame / 3 + (uint32_t)k * 31) % (uint32_t)(span * 2));
        int dir = p < span ? 1 : -1;
        if (p >= span) p = 2 * span - p;
        int bx = run0 * 4 + p, by = ty * 4 + 1;
        px(bx, by + 1, RGB(0x6b4a2a)); px(bx + 1, by + 1, RGB(0x6b4a2a)); px(bx + 2, by + 1, RGB(0x6b4a2a));
        px(bx + 1, by, RGB(0xf4f0e6)); px(bx + 1, by - 1, RGB(0xf4f0e6));
        px(dir > 0 ? bx - 1 : bx + 3, by + 1, RGB(0x8fc4ea));   // wake
    }
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].site == BE_SITE_EARTH) world_city_icon(g, i, frame);
    // drifting clouds and their shadows
    for (int k = 0; k < 3; k++) {
        uint32_t h = h32((uint32_t)k, g->map_seed, 91);
        int cx = (int)((h % 160 + frame / (6 + (uint32_t)k * 2)) % 160) - 20, cy = 6 + (int)((h >> 8) % 60);
        for (int j = 0; j < 4; j++)
            for (int i = 0; i < 9; i++) {
                if ((i == 0 || i == 8) && (j == 0 || j == 3)) continue;
                px(cx + i + 2, cy + j + 3, mix(getpx(cx + i + 2, cy + j + 3), RGB(0x000000), 50));
            }
        for (int j = 0; j < 4; j++)
            for (int i = 0; i < 9; i++) {
                if ((i == 0 || i == 8) && (j == 0 || j == 3)) continue;
                px(cx + i, cy + j, mix(getpx(cx + i, cy + j), RGB(0xffffff), j == 0 ? 200 : 150));
            }
    }
    // our satellites cross the sky
    if ((g->achievements & 0x01) && g->era == BE_ERA_DRAGONS) {      // our scout dragons circle the land
        int ns = 1 + (g->launches > 4) + (g->launches > 10);
        for (int k = 0; k < ns; k++) {
            int x = (int)((frame * (uint32_t)(2 + k) / 3 + (uint32_t)k * 53) % 140) - 10, y = 6 + k * 9 + (int)((frame / 6 + (uint32_t)k) % 3);
            uint16_t c = RGB(k == 1 ? 0x3fae5a : 0xd04a30);
            px(x, y, c); px(x + 1, y, c); px(x + 2, y, c);
            if ((frame / 2) & 1) { px(x - 1, y - 1, c); px(x + 3, y - 1, c); } else { px(x - 1, y + 1, c); px(x + 3, y + 1, c); }
        }
    } else if (g->era == BE_ERA_SAIL) {                                // our ships sail the open sea
        int ns = 1 + (g->launches > 0) + (g->launches > 4) + (g->launches > 10);
        for (int k = 0; k < ns; k++) {
            int x = (int)((frame / (uint32_t)(3 + k) + (uint32_t)k * 41) % ART_W), y = 8 + (int)(h32((uint32_t)k, 7, g->map_seed) % (ART_H - 16));
            if (be_terrain(g, x / 4, y / 4) != BE_TER_SEA || be_terrain(g, (x + 2) / 4, y / 4) != BE_TER_SEA) continue;
            px(x, y + 1, RGB(0x7a4a2a)); px(x + 1, y + 1, RGB(0x7a4a2a)); px(x + 2, y + 1, RGB(0x7a4a2a));
            px(x + 1, y, RGB(0xf4f0e0)); px(x + 1, y - 1, RGB(0xf4f0e0));
        }
    } else if (g->achievements & 0x01) {
        int ns = 1 + (g->launches > 4) + (g->launches > 10);
        for (int k = 0; k < ns; k++) {
            int x = (int)((frame * (uint32_t)(2 + k) / 2 + (uint32_t)k * 53) % 140) - 10, y = 3 + k * 4 + (x / 30) % 2;
            if ((frame / 2 + (uint32_t)k) & 1) px(x, y, RGB(0xffffff));
            px(x - 1, y, RGB(0x6fd0ff)); px(x + 1, y, RGB(0x6fd0ff));
        }
    }
    // a launch: a smoke trail climbs from the capital
    if (g->launch_fx && g->city[0].used && g->city[0].owner == BE_PLAYER && g->era == BE_ERA_DRAGONS) {
        int cx = g->city[0].x * 4 + 2, cy = g->city[0].y * 4 - 2, t = (int)(frame % 24);
        uint16_t c = RGB(0xd04a30);
        px(cx + t / 4, cy - t, c); px(cx + t / 4 + 1, cy - t, c);
        if ((frame / 2) & 1) { px(cx + t / 4 - 1, cy - t - 1, c); px(cx + t / 4 + 2, cy - t - 1, c); }
    } else if (g->launch_fx && g->city[0].used && g->city[0].owner == BE_PLAYER && g->era != BE_ERA_SAIL) {
        int cx = g->city[0].x * 4 + 2, cy = g->city[0].y * 4 - 2;
        int t = (int)(frame % 24);
        for (int i = 0; i < t; i++) px(cx + i / 8, cy - i, mix(RGB(0xd8d8d8), RGB(0xffffff), i * 8));
        px(cx + t / 8, cy - t, RGB(0xffb040)); px(cx + t / 8, cy - t + 1, RGB(0xff6020));
    }
    if (g->celebrate) {
        for (int i = 0; i < BE_CITIES; i++)
            if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site == BE_SITE_EARTH) {
                fireworks(g->city[i].x * 4 + 2, g->city[i].y * 4 - 6, 4, frame, (uint32_t)i);
                break;
            }
    }
    // Moon and Mars in the corner once we live there
    if (g->era == BE_ERA_DRAGONS || g->era == BE_ERA_SAIL) {          // floating isles, or far islands
        bool sky = g->era == BE_ERA_DRAGONS;
        for (int k = 0; k < 2; k++) {
            if (!(k ? g->mars_city : g->moon_city)) continue;
            int cy = k ? 14 : 5;
            disc(113, cy, 3, sky ? RGB(0x8a6a44) : RGB(0xe6d29a));
            rect(110, cy - 2, 7, 2, RGB(0x4fae4a));
            if (sky) { px(112, cy + 3, RGB(0x6a4a2a)); px(113, cy + 4, RGB(0x6a4a2a)); }
            else { px(114, cy - 4, RGB(0x2f8a3a)); px(113, cy - 3, RGB(0x6a4a2a)); }
        }
    } else {
        if (g->moon_city) { disc(113, 5, 3, RGB(0xc9c9c9)); px(112, 4, RGB(0x9a9a9a)); px(114, 6, RGB(0x9a9a9a)); }
        if (g->mars_city) { disc(113, 14, 3, RGB(0xd0583c)); px(112, 13, RGB(0xa83c22)); }
    }
    // selection brackets (blinking)
    int sx = -1, sy = -1;
    if (sel_kind == 0 && sel_city >= 0) { sx = g->city[sel_city].x * 4 + 2; sy = g->city[sel_city].y * 4 + 2; }
    else if (sel_kind == 2) { sx = 113; sy = 5; }
    else if (sel_kind == 3) { sx = 113; sy = 14; }
    if (sx >= 0) {
        uint16_t y = (frame / 3) & 1 ? RGB(0xffd34d) : RGB(0xffffff);
        int r = 4;
        px(sx - r, sy - r, y); px(sx - r + 1, sy - r, y); px(sx - r, sy - r + 1, y);
        px(sx + r, sy - r, y); px(sx + r - 1, sy - r, y); px(sx + r, sy - r + 1, y);
        px(sx - r, sy + r, y); px(sx - r + 1, sy + r, y); px(sx - r, sy + r - 1, y);
        px(sx + r, sy + r, y); px(sx + r - 1, sy + r, y); px(sx + r, sy + r - 1, y);
    }
}

/* ------------------------------------------------------------------ */
/* town scene                                                          */
/* ------------------------------------------------------------------ */
typedef struct { int16_t x, y, w, h; } box_t;
static box_t s_occ[48];
static int s_nocc;
static box_t s_water;
#define ROAD_Y 37
#define ROAD_X 59

static bool overlaps(int x, int y, int w, int h)
{
    for (int i = 0; i < s_nocc; i++) {
        const box_t *b = &s_occ[i];
        if (x < b->x + b->w && x + w > b->x && y < b->y + b->h && y + h > b->y) return true;
    }
    if (s_water.w && x < s_water.x + s_water.w && x + w > s_water.x && y < s_water.y + s_water.h && y + h > s_water.y) return true;
    return false;
}
static bool claim(int x, int y, int w, int h)
{
    if (x < 0 || y < 0 || x + w > ART_W || y + h > ART_H || overlaps(x, y, w, h)) return false;
    if (s_nocc < (int)(sizeof(s_occ) / sizeof(s_occ[0]))) s_occ[s_nocc++] = (box_t){ (int16_t)x, (int16_t)y, (int16_t)w, (int16_t)h };
    return true;
}

static void sprite_person(int x, int y, uint16_t shirt, uint16_t skin, uint32_t frame, bool walking, bool suit)
{
    px(x, y, suit ? RGB(0xffffff) : skin); px(x + 1, y, suit ? RGB(0x203040) : skin);
    px(x, y + 1, shirt); px(x + 1, y + 1, shirt);
    px(x, y + 2, shirt); px(x + 1, y + 2, shirt);
    uint16_t leg = suit ? RGB(0xd0d0d0) : RGB(0x3a2e2a);
    if (walking && (frame & 2)) px(x + 1, y + 3, leg);
    else if (walking) px(x, y + 3, leg);
    else { px(x, y + 3, leg); px(x + 1, y + 3, leg); }
}

static void house(int x, int y, uint16_t roof, uint32_t frame, int seed, bool snow)
{
    uint16_t roof_hi = mix(roof, RGB(0xffffff), 60);
    rect(x + 1, y, 6, 1, snow ? RGB(0xffffff) : roof_hi);
    rect(x, y + 1, 8, 2, snow ? mix(roof, RGB(0xffffff), 140) : roof);
    rect(x + 1, y + 3, 6, 4, RGB(0xe8d9b0));
    px(x + 1, y + 6, RGB(0xc9b78f));
    px(x + 3, y + 5, RGB(0x5a3a22)); px(x + 3, y + 6, RGB(0x5a3a22));
    px(x + 5, y + 4, RGB(0x6f8fa8));
    light(x + 5, y + 4, RGB(0xffd76a));
    px(x + 6, y - 1, RGB(0x555555)); px(x + 6, y, RGB(0x555555));
    // chimney smoke
    for (int k = 0; k < 3; k++) {
        int t = (int)((frame / 3 + (uint32_t)seed * 7 + (uint32_t)k * 6) % 18);
        int sx = x + 6 + (t / 5) + ((seed + k) & 1), sy = y - 2 - t / 2;
        if (sy >= 0) px(sx, sy, mix(getpx(sx, sy), RGB(0xd8d8d8), 200 - t * 10));
    }
}

static void field(int x, int y, int w, int h, int sea, bool famine)
{
    static const uint32_t crop[4] = { 0x7fc24f, 0xd8b84a, 0xc28a3e, 0x7a5a40 };
    rect(x, y, w, h, RGB(0x7a5a3a));
    for (int j = 1; j < h - 1; j += 2)
        for (int i = 1; i < w - 1; i++) {
            uint32_t c = famine ? 0x8a6a4a : crop[sea];
            if (sea == 2 && (i & 1)) c = 0x9a6a36;
            if (sea == 3 && ((i + j) % 3 == 0)) c = 0xf0f0f0;
            px(x + i, y + j, RGB(c));
        }
}

static void tree(int x, int y, int sea, int ter)
{
    uint16_t trunk = RGB(0x5a3a22);
    if (ter == BE_TER_DESERT) {   // cactus
        rect(x + 1, y, 1, 5, RGB(0x4f8a3a)); px(x, y + 2, RGB(0x4f8a3a)); px(x + 2, y + 1, RGB(0x4f8a3a));
        return;
    }
    uint32_t leaf = sea == 2 ? 0xd2782e : sea == 3 ? 0x5a7a5a : ter == BE_TER_SNOW ? 0x3a5a4a : 0x2f6b34;
    rect(x, y + 1, 4, 2, RGB(leaf));
    rect(x + 1, y, 2, 1, RGB(leaf));
    px(x + 1, y, mix(RGB(leaf), RGB(0xffffff), 80));
    if (sea == 3 || ter == BE_TER_SNOW) { px(x + 1, y, RGB(0xffffff)); px(x + 2, y, RGB(0xffffff)); }
    rect(x + 1, y + 3, 2, 1, mix(RGB(leaf), 0, 90));
    px(x + 1, y + 4, trunk); px(x + 2, y + 4, trunk);
}

typedef struct { int16_t x, y; } pt_t;

static void portrait(const be_game_t *g, int ci, int x, int y)
{
    const be_citizen_t *c = &g->cit[ci];
    uint32_t h = h32((uint32_t)c->first[0] * 131u + (uint32_t)c->first[1], c->family, (uint32_t)ci);
    rect(x - 1, y - 1, 22, 22, RGB(0xf2c14e));
    rect(x, y, 20, 20, RGB(0x1d2a46));
    uint16_t skin = RGB(k_skin[h % 5]);
    uint16_t hair = c->age > 55 ? RGB(0xc8c8c8) : RGB(k_hair[(h >> 4) % 5]);
    uint16_t shirt = c->age < 16 ? RGB(0xf08fc0) : RGB(k_role[c->role < BE_R_COUNT ? c->role : 0]);
    bool kid = c->age < 16;
    int fw = kid ? 7 : 8, fx = x + (20 - fw) / 2, fy = y + (kid ? 6 : 4);
    rect(x + 3, y + 15, 14, 5, shirt);                       // shoulders
    rect(fx + 2, fy + 8, fw - 4, 3, skin);                   // neck
    rect(fx, fy + 1, fw, 8, skin);                           // face
    rect(fx, fy - 1, fw, 3, hair);                           // hair top
    int style = (h >> 8) % 3;
    if (style == 1) { rect(fx - 1, fy, 1, 7, hair); rect(fx + fw, fy, 1, 7, hair); }
    if (style == 2) rect(fx + 2, fy - 3, fw - 4, 2, hair);
    px(fx + 2, fy + 4, RGB(0x1a1a1a)); px(fx + fw - 3, fy + 4, RGB(0x1a1a1a));
    if (c->mood > 50) { px(fx + 2, fy + 6, RGB(0x8a3a2a)); px(fx + 3, fy + 7, RGB(0x8a3a2a)); px(fx + fw - 4, fy + 7, RGB(0x8a3a2a)); px(fx + fw - 3, fy + 6, RGB(0x8a3a2a)); }
    else rect(fx + 2, fy + 7, fw - 4, 1, RGB(0x8a3a2a));
    if (c->title) { px(x + 16, y + 2, RGB(0xffd34d)); px(x + 17, y + 2, RGB(0xffd34d)); px(x + 16, y + 3, RGB(0xffd34d)); px(x + 17, y + 3, RGB(0xffd34d)); }
    if (c->fav) px(x + 2, y + 2, RGB(0xff6b8a));
}

static void night_pass(uint32_t frame)
{
    int n = night_amount(frame);
    if (n) {
        uint16_t dark = RGB(0x0a1236);
        for (int i = 0; i < ART_W * ART_H; i++) B[i] = mix(B[i], dark, n);
        for (int i = 0; i < s_nlight; i++) {
            px(s_light[i].x, s_light[i].y, s_light[i].c);
        }
    }
}

// where a citizen of a role works in this town
static pt_t s_work[BE_R_COUNT + 1];

static void colony_scene(const be_game_t *g, int ci, int focus, uint32_t frame)
{
    const be_city_t *c = &g->city[ci];
    bool mars = c->site == BE_SITE_MARS;
    // ground colours: [era kind][moon, mars] = base, dark speck, light speck, rock, rock top
    static const uint32_t pal[3][2][5] = {
        { { 0x8f8f94, 0x707074, 0xa8a8ae, 0x7a7a80, 0x86868c }, { 0xb5532e, 0x8c3a1e, 0xcf6f45, 0x9c4426, 0xa94b2a } },   // space
        { { 0x6fae5a, 0x4f8e44, 0x8fcf6a, 0x9a8a6a, 0xb8a882 }, { 0x5fa860, 0x3f8a48, 0xa0e080, 0xa08a6a, 0xc0aa88 } },   // sky isles
        { { 0xe2cf96, 0xcbb47a, 0xf0e0b0, 0x5f9a4a, 0x7fbe5a }, { 0xd8c086, 0xbfa46a, 0xeedaa6, 0x3f8a3a, 0x6fb04a } },   // islands
    };
    int ek = g->era == BE_ERA_DRAGONS ? 1 : g->era == BE_ERA_SAIL ? 2 : 0;
    const uint32_t *pc = pal[ek][mars ? 1 : 0];
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            uint32_t h = h32((uint32_t)x, (uint32_t)y, (uint32_t)ci * 77u + 5u);
            uint16_t col = RGB(pc[0]);
            if ((h & 31) == 0) col = RGB(pc[1]);
            else if ((h & 31) == 1) col = RGB(pc[2]);
            B[y * ART_W + x] = col;
        }
    if (ek == 1) {   // the isle floats: open sky around its edge, clouds below
        for (int y = 0; y < ART_H; y++)
            for (int x = 0; x < ART_W; x++) {
                int dx = (x - 60) * 3 / 4, dy = y - 36, e = dx * dx + dy * dy * 3;
                if (e > 2600) B[y * ART_W + x] = (h32((uint32_t)x / 6, (uint32_t)y / 4, (frame / 20) + 3u) & 7) == 0 ? RGB(0xf4f8ff) : RGB(0x8fc8ff);
            }
    } else if (ek == 2) {   // the sea laps at the island's edge
        for (int y = 0; y < ART_H; y++)
            for (int x = 0; x < ART_W; x++) {
                int dx = (x - 60) * 3 / 4, dy = y - 36, e = dx * dx + dy * dy * 3 + (int)(h32((uint32_t)x / 3, (uint32_t)y / 3, 9) % 260);
                if (e > 3000) B[y * ART_W + x] = ((x + y + (int)(frame / 6)) % 17) == 0 ? RGB(0x6fb3dc) : RGB(0x2a6fa3);
            }
    }
    // craters / rocks (trees on islands)
    for (int k = 0; k < 7; k++) {
        uint32_t h = h32((uint32_t)k, (uint32_t)ci, 99);
        int x = 20 + (int)(h % (ART_W - 40)), y = 12 + (int)((h >> 8) % (ART_H - 24)), r = 2 + (int)((h >> 16) % 4);
        if (!ek) { x = (int)(h % ART_W); y = (int)((h >> 8) % ART_H); }
        disc(x, y, r, RGB(pc[3]));
        disc(x - 1, y - 1, r - 1, RGB(pc[4]));
    }
    s_nocc = 0; s_water.w = 0;
    int hubx = 56, huby = 34;
    // corridors and domes in a ring
    pt_t dome[12]; int nd = 0;
    int nhab = c->lvl[BE_B_HABITAT], ngh = c->lvl[BE_B_GREENHOUSE];
    for (int k = 0; k < nhab + ngh && nd < 12; k++) {
        static const int8_t ring[12][2] = { { -20, -12 }, { 20, -12 }, { -26, 6 }, { 26, 6 }, { -10, 18 }, { 12, 20 },
                                            { -36, -6 }, { 38, -6 }, { -34, 20 }, { 36, 22 }, { 0, -22 }, { -16, -22 } };
        dome[nd++] = (pt_t){ (int16_t)(hubx + ring[k][0]), (int16_t)(huby + ring[k][1]) };
    }
    for (int k = 0; k < nd; k++) {
        line(hubx, huby, dome[k].x, dome[k].y, RGB(0xc8c8c8), 0);
        line(hubx, huby + 1, dome[k].x, dome[k].y + 1, RGB(0x9a9a9a), 0);
    }
    for (int k = 0; k < nd; k++) {
        bool gh = k >= nhab;
        uint16_t hab = ek == 1 ? RGB(0xc8b89a) : ek == 2 ? RGB(0xa0703a) : RGB(0xe4e4e8);
        disc(dome[k].x, dome[k].y, 5, gh ? RGB(0x5fae5a) : hab);
        disc(dome[k].x - 1, dome[k].y - 1, 2, gh ? RGB(0x8fd88a) : mix(hab, RGB(0xffffff), 120));
        light(dome[k].x + 2, dome[k].y + 1, RGB(0xffe08a));
    }
    disc(hubx, huby, 7, RGB(0xd8d8dc));
    disc(hubx - 2, huby - 2, 3, RGB(0xf4f4f6));
    bool o2_low = be_colony_months_of_o2(g, ci) < 6;
    if (o2_low && (frame / 4) & 1) { px(hubx, huby - 8, RGB(0xff3030)); px(hubx + 1, huby - 8, RGB(0xff3030)); }
    light(hubx + 3, huby + 2, RGB(0xffe08a));
    // solar field (top right)
    for (int k = 0; k < c->lvl[BE_B_SOLAR] && k < 9; k++) {
        int x = 84 + (k % 3) * 11, y = 3 + (k / 3) * 7;
        rect(x, y, 9, 5, c->power >= 0 ? RGB(0x2b5fa8) : RGB(0x223a5a));
        for (int i = 0; i < 9; i += 3) rect(x + i, y, 1, 5, RGB(0x6f9be0));
        rect(x + 4, y + 5, 1, 1, RGB(0x666666));
    }
    // oxygen tanks (left)
    for (int k = 0; k < c->lvl[BE_B_OXYGEN] && k < 6; k++) {
        int x = 4 + (k % 3) * 7, y = 4 + (k / 3) * 9;
        rect(x, y, 5, 7, RGB(0xf0f0f0)); rect(x, y, 5, 2, RGB(0x4cc9f0)); px(x + 4, y + 6, RGB(0x9a9a9a));
    }
    // ice drills (bottom left)
    for (int k = 0; k < c->lvl[BE_B_ICE] && k < 4; k++) {
        int x = 6 + k * 9, y = 58;
        rect(x + 2, y - 6, 1, 8, RGB(0x8a8a8a)); rect(x, y + 2, 5, 3, RGB(0x5a5a62));
        if ((frame / 3 + k) & 1) px(x + 2, y - 7, RGB(0x8fe3ff));
        light(x + 2, y - 7, RGB(0xff5050));
    }
    // launch pad (bottom right) with a rocket when one is ready or arriving
    rect(96, 58, 16, 6, RGB(0x6a6a70));
    rect(98, 60, 12, 2, RGB(0x8a8a90));
    if (g->rockets || ((frame / 200) & 1)) vessel(g, 99, 47, frame);
    // colonists walk between the hub and the domes
    int nwalk = c->pop / 4; if (nwalk > 10) nwalk = 10; if (nwalk < 1 && c->pop) nwalk = 1;
    int fidx = -1, fi = 0;
    if (focus >= 0) {
        for (int i = 0; i < focus; i++) if (g->cit[i].used && g->cit[i].city == ci) fi++;
        fidx = fi % (nwalk ? nwalk : 1);
    }
    for (int k = 0; k < nwalk && nd; k++) {
        pt_t d = dome[k % nd];
        int len = 40, p = (int)((frame + (uint32_t)k * 23) % 80);
        if (p > len) p = 80 - p;
        int x = hubx + (d.x - hubx) * p / len, y = huby + (d.y - huby) * p / len;
        sprite_person(x, y - 3, RGB(0xf4f4f4), 0, frame, true, true);
        if (k == fidx && ((frame / 4) & 1)) { px(x, y - 6, RGB(0xffd34d)); px(x + 1, y - 6, RGB(0xffd34d)); px(x, y - 7, RGB(0xffd34d)); px(x + 1, y - 7, RGB(0xffd34d)); }
    }
    // dust storm on Mars
    if (mars && !ek && (g->decision == BE_D_DUST_STORM || (h32(g->months, 1, 2) % 9) == 0))
        for (int k = 0; k < 120; k++) {
            int x = (int)((h32((uint32_t)k, 3, 3) + frame * 2) % ART_W), y = (int)(h32((uint32_t)k, 4, 4) % ART_H);
            px(x, y, RGB(0xe08a5a));
        }
    night_pass(frame);
    if (g->celebrate && c->owner == BE_PLAYER) fireworks(ART_W / 2, 14, 40, frame, (uint32_t)ci);
    if (focus >= 0 && g->cit[focus].used) portrait(g, focus, ART_W - 23, 2);
}

void art_town(uint16_t *buf, const be_game_t *g, int ci, int focus, uint32_t frame)
{
    B = buf;
    s_nlight = 0;
    const be_city_t *c = &g->city[ci];
    if (!c->used) { memset(buf, 0, ART_W * ART_H * 2); return; }
    if (c->site != BE_SITE_EARTH) { colony_scene(g, ci, focus, frame); return; }
    int ter = be_terrain(g, c->x, c->y);
    int sea = season(g);
    if (sea == 3 && ter == BE_TER_DESERT) sea = 2;   // no snow in the desert
    bool famine = g->nation[c->owner].food <= 0;
    uint32_t base = ter == BE_TER_DESERT ? 0xcdb07a : ter == BE_TER_SNOW ? 0xd8e2e6 : ter == BE_TER_HILL ? 0x8f9a5a
                  : ter == BE_TER_FOREST ? 0x4f8a44 : 0x6aa64c;
    if (sea == 2 && ter <= BE_TER_FOREST && ter >= BE_TER_PLAIN) base = 0x88a04a;
    uint16_t gnd = RGB(base);
    if (sea == 3) gnd = mix(gnd, RGB(0xf4f8fa), 170);
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            uint32_t h = h32((uint32_t)x, (uint32_t)y, (uint32_t)ci);
            uint16_t col = gnd;
            if ((h & 15) == 0) col = mix(gnd, RGB(0xffffff), 40);
            else if ((h & 15) == 1) col = mix(gnd, 0, 40);
            B[y * ART_W + x] = col;
        }
    s_nocc = 0;
    // water on the side facing the sea
    s_water.w = 0;
    static const int8_t dirs[4][2] = { { 0, 1 }, { 1, 0 }, { -1, 0 }, { 0, -1 } };
    int wdir = -1;
    for (int d = 0; d < 4 && wdir < 0; d++)
        if (be_terrain(g, c->x + dirs[d][0], c->y + dirs[d][1]) <= BE_TER_COAST) wdir = d;
    if (wdir == 0) s_water = (box_t){ 0, 64, ART_W, 12 };
    else if (wdir == 1) s_water = (box_t){ 106, 0, 14, ART_H };
    else if (wdir == 2) s_water = (box_t){ 0, 0, 13, ART_H };
    else if (wdir == 3) s_water = (box_t){ 0, 0, ART_W, 10 };
    if (s_water.w) {
        for (int y = s_water.y; y < s_water.y + s_water.h; y++)
            for (int x = s_water.x; x < s_water.x + s_water.w; x++) {
                uint32_t h = h32((uint32_t)x, (uint32_t)y, 7);
                uint16_t w = RGB(0x2a6fa3);
                if (((h + frame / 3) % 23) == 0) w = RGB(0x7fc0e8);
                px(x, y, w);
            }
        // sandy shore
        uint16_t sand = RGB(0xe2d29a);
        if (wdir == 0) rect(0, 62, ART_W, 2, sand);
        if (wdir == 1) rect(104, 0, 2, ART_H, sand);
        if (wdir == 2) rect(13, 0, 2, ART_H, sand);
        if (wdir == 3) rect(0, 10, ART_W, 2, sand);
    }
    // roads
    uint16_t dirt = sea == 3 ? RGB(0xbfb6a6) : RGB(0xc2a46e), dirt2 = sea == 3 ? RGB(0xa89e8c) : RGB(0xa8895a);
    rect(0, ROAD_Y - 1, ART_W, 3, dirt);
    rect(ROAD_X - 1, 0, 3, ART_H, dirt);
    for (int x = 0; x < ART_W; x += 5) px(x, ROAD_Y + 1, dirt2);
    for (int y = 0; y < ART_H; y += 5) px(ROAD_X + 1, y, dirt2);
    if (s_water.w) {   // the sea cuts the road
        for (int y = s_water.y; y < s_water.y + s_water.h; y++)
            for (int x = s_water.x; x < s_water.x + s_water.w; x++) {
                uint32_t h = h32((uint32_t)x, (uint32_t)y, 7);
                px(x, y, ((h + frame / 3) % 23) == 0 ? RGB(0x7fc0e8) : RGB(0x2a6fa3));
            }
    }
    claim(0, ROAD_Y - 2, ART_W, 5);
    claim(ROAD_X - 2, 0, 5, ART_H);

    uint16_t roof = RGB(k_roof[c->owner]);
    for (int i = 0; i < BE_R_COUNT + 1; i++) s_work[i] = (pt_t){ ROAD_X, ROAD_Y };

    // special buildings (top right quarter)
    int bx = 64, by = 4;
    if (c->lvl[BE_B_LAB] && (claim(bx, by, 13, 11) || claim(bx = 64, by = 18, 13, 11))) {
        rect(bx, by + 4, 13, 7, RGB(0xdfe6ee));
        disc(bx + 6, by + 4, 3, RGB(0x5aa0d8));
        px(bx + 5, by + 2, RGB(0x9fd0f4));
        px(bx + 2, by + 7, RGB(0x6f8fa8)); px(bx + 10, by + 7, RGB(0x6f8fa8));
        light(bx + 2, by + 7, RGB(0xbfe6ff)); light(bx + 10, by + 7, RGB(0xbfe6ff));
        rect(bx + 6, by + 8, 1, 3, RGB(0x4a5a6a));
        s_work[BE_R_SCHOLAR] = (pt_t){ (int16_t)(bx + 6), (int16_t)(by + 11) };
    }
    if (c->lvl[BE_B_BARRACKS] && claim(bx = 80, by = 4, 16, 11)) {
        rect(bx, by + 4, 13, 7, RGB(0x6b6f7a));
        rect(bx, by + 3, 13, 2, RGB(0x4a4e58));
        for (int i = 1; i < 13; i += 3) px(bx + i, by + 7, RGB(0x2a2e38));
        rect(bx + 14, by, 1, 11, RGB(0x3a3a3a));
        uint16_t f = RGB(k_nation[c->owner]);
        rect(bx + 15, by, 3, 2, f);
        px(bx + 18, by + ((frame / 4) & 1), f);
        s_work[BE_R_SOLDIER] = (pt_t){ (int16_t)(bx + 6), (int16_t)(by + 12) };
    }
    if (c->lvl[BE_B_MARKET]) {
        int n = c->lvl[BE_B_MARKET] > 3 ? 3 : c->lvl[BE_B_MARKET];
        if (claim(bx = 64, by = 22, n * 7, 9) || claim(bx = 64, by = 8, n * 7, 9) || claim(bx = 80, by = 22, n * 7, 9)) {
            for (int k = 0; k < n; k++) {
                int x = bx + k * 7;
                for (int i = 0; i < 6; i++) px(x + i, by + 2, (i & 1) ? RGB(0xffffff) : RGB(k == 1 ? 0x3a7bd5 : 0xd64545));
                rect(x, by + 3, 6, 1, RGB(0xd9d0c0));
                rect(x + 1, by + 5, 4, 2, RGB(0x8a5a32));
                px(x + 2, by + 4, RGB(0xf2c14e));
            }
            s_work[BE_R_MERCHANT] = (pt_t){ (int16_t)(bx + 3), (int16_t)(by + 8) };
        }
    }
    if (c->lvl[BE_B_REFINERY] && (claim(bx = 98, by = 18, 12, 12) || claim(bx = 98, by = 4, 12, 12) || claim(bx = 82, by = 46, 12, 12))) {
        disc(bx + 3, by + 7, 3, RGB(0xb0b0b8));
        px(bx + 2, by + 6, RGB(0xe0e0e8));
        rect(bx + 8, by + 1, 2, 10, RGB(0x6a6a72));
        uint16_t fl = (frame & 1) ? RGB(0xffb040) : RGB(0xff7020);
        px(bx + 8, by, fl); px(bx + 9, by - 1 + (int)(frame & 1), RGB(0xffe070));
        light(bx + 8, by, fl);
        s_work[BE_R_ASTRONAUT] = (pt_t){ (int16_t)(bx + 5), (int16_t)(by + 12) };
    }
    if (c->owner == BE_PLAYER && be_has_tech(g, BE_T_ROCKETRY) && ci == 0 && claim(bx = 98, by = 40, 14, 16)) {
        if (g->era == BE_ERA_SAIL) { rect(bx - 2, by + 8, 18, 8, RGB(0x2a6fa3)); rect(bx - 2, by + 14, 6, 2, RGB(0x7a5a3a)); }
        else rect(bx, by + 12, 14, 4, g->era == BE_ERA_DRAGONS ? RGB(0x8a7a62) : RGB(0x8a8a90));
        if (g->era == BE_ERA_DRAGONS || g->era == BE_ERA_SAIL) {
            if (g->launch_fx && !g->rockets) {
                int t = (int)(frame % 30);
                if (g->era == BE_ERA_DRAGONS) dragon(bx + 2 + t / 3, by + 2 - t * 2, frame, RGB(0xc0392b));
                else ship(bx + 2 + t, by + 4, frame);
            } else if (g->rockets) vessel(g, bx + 2, by + 1, frame);
            else if (g->rocket_build) {
                if (g->era == BE_ERA_DRAGONS) { disc(bx + 7, by + 9, 3, RGB(0xe8e0c8)); px(bx + 6, by + 8, RGB(0xffffff)); }   // an egg
                else { rect(bx + 2, by + 8, 11, 2, RGB(0xe0a030)); rect(bx + 7, by + 2, 1, 6, RGB(0xe0a030)); }             // a hull on the slip
            }
        } else if (g->launch_fx && !g->rockets) {
            int t = (int)(frame % 30), ry = by + 2 - t * 2;
            rect(bx + 6, ry, 3, 10, RGB(0xf4f4f4));
            px(bx + 7, ry - 1, RGB(0xd64545));
            uint16_t fl = (frame & 1) ? RGB(0xffb040) : RGB(0xff6020);
            rect(bx + 6, ry + 10, 3, 2, fl); px(bx + 7, ry + 12, RGB(0xffe070));
            light(bx + 7, ry + 11, fl);
            for (int k = 0; k < 6; k++) {   // smoke rolling over the pad
                uint32_t h = h32((uint32_t)k, frame / 3, 17);
                disc(bx + 2 + (int)(h % 11), by + 12 + (int)((h >> 4) % 3), 1 + (int)((h >> 8) & 1), RGB(0xd8d8d8));
            }
        } else if (g->rockets) {
            rect(bx + 6, by + 2, 3, 10, RGB(0xf4f4f4));
            px(bx + 7, by + 1, RGB(0xd64545)); px(bx + 6, by + 2, RGB(0xd64545)); px(bx + 8, by + 2, RGB(0xd64545));
            px(bx + 5, by + 11, RGB(0x555555)); px(bx + 9, by + 11, RGB(0x555555));
            light(bx + 7, by + 5, RGB(0xff4040));
        } else if (g->rocket_build) {
            for (int j = 0; j < 12; j += 3) rect(bx + 5, by + j, 5, 1, RGB(0xe0a030));
            rect(bx + 5, by, 1, 12, RGB(0xe0a030)); rect(bx + 9, by, 1, 12, RGB(0xe0a030));
        }
        s_work[BE_R_ASTRONAUT] = (pt_t){ (int16_t)(bx + 7), (int16_t)(by + 16) };
    }
    if (c->lvl[BE_B_MINE] && (claim(bx = 82, by = 44, 18, 12) || claim(bx = 64, by = 50, 18, 12) || claim(bx = 20, by = 4, 18, 12))) {
        for (int j = 0; j < 10; j++) rect(bx + 9 - j, by + j, j * 2 + 1, 1, sea == 3 ? RGB(0xd8d8d8) : RGB(0x8a7050));
        rect(bx + 7, by + 6, 4, 4, RGB(0x2a1e14));
        int cp = (int)(frame / 2 % 16);
        if (cp > 8) cp = 16 - cp;
        rect(bx + 9 + cp, by + 10, 3, 2, RGB(0x5a4a3a));
        px(bx + 9 + cp, by + 9, RGB(0x9a9aa2));
        light(bx + 8, by + 7, RGB(0xffc060));
        s_work[BE_R_MINER] = (pt_t){ (int16_t)(bx + 9), (int16_t)(by + 11) };
    }
    if (c->lvl[BE_B_HOSPITAL] && (claim(bx = 40, by = 28, 12, 11) || claim(bx = 98, by = 28, 12, 11) || claim(bx = 20, by = 28, 12, 11) || claim(bx = 64, by = 32, 12, 11))) {
        rect(bx, by + 2, 12, 9, RGB(0xf4f4f4));
        rect(bx, by + 1, 12, 1, RGB(0xc8d0d8));
        rect(bx + 5, by + 3, 2, 5, RGB(0xe03a3a)); rect(bx + 3, by + 5, 6, 1, RGB(0xe03a3a));
        rect(bx + 5, by + 9, 2, 2, RGB(0x6a7a8a));
        light(bx + 2, by + 4, RGB(0xfff0d0)); light(bx + 10, by + 4, RGB(0xfff0d0));
        if ((frame / 3) & 1) px(bx + 11, by, RGB(0x4aa0ff));    // the ambulance light on the roof
        s_work[BE_R_COUNT] = (pt_t){ (int16_t)(bx + 6), (int16_t)(by + 11) };
    }
    if (c->lvl[BE_B_THEATRE] && (claim(bx = 98, by = 4, 13, 12) || claim(bx = 40, by = 4, 13, 12) || claim(bx = 82, by = 30, 13, 12) || claim(bx = 20, by = 56, 13, 12))) {
        rect(bx + 1, by + 5, 11, 7, RGB(0xe8d8b8));
        disc(bx + 6, by + 5, 4, RGB(0xc85a3a));
        px(bx + 6, by, RGB(0xffd34d));
        for (int i = 2; i < 12; i += 3) rect(bx + i, by + 7, 1, 5, RGB(0xb8a888));
        rect(bx + 5, by + 9, 3, 3, RGB(0x5a2a1a));
        uint16_t fl = (frame / 4) & 1 ? RGB(0xffd34d) : RGB(0x6fd0ff);
        px(bx, by + 4, fl); px(bx + 12, by + 4, fl);
        light(bx + 6, by + 10, RGB(0xffe0a0));
    }
    // fields (bottom left)
    int nf = c->lvl[BE_B_FARM] > 6 ? 6 : c->lvl[BE_B_FARM];
    int placed = 0;
    for (int k = 0; k < 9 && placed < nf; k++) {
        int x = 3 + (k % 3) * 18, y = 42 + (k / 3) * 11;
        if (k >= 6) { x = 3 + (k % 3) * 18; y = 4 + ((k / 3) - 2) * 11; }
        if (!claim(x, y, 16, 9)) continue;
        field(x, y, 16, 9, sea, famine);
        if (!placed) s_work[BE_R_FARMER] = (pt_t){ (int16_t)(x + 8), (int16_t)(y + 9) };
        placed++;
    }
    // houses
    int nh = c->pop / 700 + 2;
    if (nh > 14) nh = 14;
    pt_t homes[14];
    int nhouse = 0;
    static const int8_t slots[][2] = { { 4, 4 }, { 15, 4 }, { 26, 4 }, { 37, 4 }, { 47, 4 }, { 4, 18 }, { 15, 18 }, { 26, 18 },
                                       { 37, 18 }, { 47, 18 }, { 64, 44 }, { 75, 44 }, { 64, 56 }, { 75, 56 }, { 86, 58 },
                                       { 4, 42 }, { 15, 42 }, { 26, 42 }, { 37, 42 }, { 47, 54 } };
    for (unsigned k = 0; k < sizeof(slots) / sizeof(slots[0]) && nhouse < nh; k++) {
        int x = slots[k][0], y = slots[k][1];
        if (!claim(x - 1, y - 3, 10, 11)) continue;
        house(x, y, roof, frame, (int)k, sea == 3);
        homes[nhouse++] = (pt_t){ (int16_t)(x + 3), (int16_t)(y + 7) };
    }
    if (!nhouse) homes[nhouse++] = (pt_t){ ROAD_X, ROAD_Y };
    // dock and boat on the water
    if (s_water.w && c->lvl[BE_B_MARKET]) {
        int dx = wdir == 0 || wdir == 3 ? ROAD_X - 1 : (wdir == 1 ? 104 : 9);
        int dy = wdir == 0 ? 62 : wdir == 3 ? 4 : ROAD_Y - 1;
        if (wdir == 0 || wdir == 3) rect(dx, dy, 3, 7, RGB(0x8a5a32)); else rect(dx, dy, 8, 3, RGB(0x8a5a32));
        int span = (wdir == 0 || wdir == 3) ? ART_W : ART_H;
        int p = (int)((frame + (uint32_t)ci * 13) % (uint32_t)(span * 2));
        if (p >= span) p = 2 * span - p;
        int bx2, by2;
        if (wdir == 0 || wdir == 3) { bx2 = p; by2 = wdir == 0 ? 69 : 4; }
        else { bx2 = wdir == 1 ? 111 : 4; by2 = p; }
        rect(bx2, by2 + 2, 6, 2, RGB(0x6b4a2a));
        rect(bx2 + 2, by2 - 2, 1, 4, RGB(0x4a3a2a));
        rect(bx2 + 3, by2 - 2, 2, 3, RGB(0xf4f0e6));
        light(bx2 + 1, by2 + 1, RGB(0xffd76a));
    }
    // trees in the open spaces
    int ntree = ter == BE_TER_FOREST ? 40 : ter == BE_TER_DESERT ? 8 : ter == BE_TER_SNOW ? 14 : 22;
    for (int k = 0; k < ntree * 3 && ntree > 0; k++) {
        uint32_t h = h32((uint32_t)k, (uint32_t)ci, 31);
        int x = (int)(h % (ART_W - 4)), y = (int)((h >> 8) % (ART_H - 5));
        if (!claim(x, y, 4, 5)) continue;
        tree(x, y, sea, ter);
        ntree--;
    }
    // generic townsfolk walk the roads
    int day = art_daytime(frame);
    int nwalk = c->pop / 600 + 2;
    if (nwalk > 10) nwalk = 10;
    if (day == 2) nwalk = 1;
    for (int k = 0; k < nwalk; k++) {
        uint32_t h = h32((uint32_t)k, (uint32_t)ci, 55);
        uint16_t shirt = RGB(k_role[h % 5]), skin = RGB(k_skin[(h >> 3) % 5]);
        int len = ART_W - 4, p = (int)((frame + (h >> 8) % 200) % (uint32_t)(len * 2));
        if (p >= len) p = 2 * len - p;
        if (k & 1) sprite_person(ROAD_X - 1 + (int)(h >> 20 & 1) * 2, p * (ART_H - 6) / len, shirt, skin, frame, true, false);
        else sprite_person(p, ROAD_Y - 3 + (int)((h >> 20) & 1), shirt, skin, frame, true, false);
    }
    // soldiers drill when the nation is at war
    if (g->nation[c->owner].war && c->lvl[BE_B_BARRACKS])
        for (int k = 0; k < 3; k++) sprite_person(82 + k * 4, 17 + (int)((frame / 4 + (uint32_t)k) & 1), RGB(0xb83030), RGB(0xe0ac69), frame, false, false);
    // notable citizens: home -> road -> work -> back
    for (int i = 0; i < BE_CITIZENS; i++) {
        const be_citizen_t *p = &g->cit[i];
        if (!p->used || p->city != ci) continue;
        pt_t home = homes[(p->family * 5 + i) % nhouse];
        pt_t work = p->age < 16 ? (pt_t){ (int16_t)(home.x + 6), home.y } : s_work[p->role < BE_R_COUNT ? p->role : 0];
        int T = 240, t = (int)((frame + (uint32_t)i * 37) % (uint32_t)T);
        int x = home.x, y = home.y;
        bool walking = false;
        if (day == 2) { if (i != focus) continue; t = 0; }
        int l1 = home.y > ROAD_Y ? home.y - ROAD_Y : ROAD_Y - home.y;
        int l2 = work.x > home.x ? work.x - home.x : home.x - work.x;
        int l3 = work.y > ROAD_Y ? work.y - ROAD_Y : ROAD_Y - work.y;
        int L = l1 + l2 + l3;
        int d = 0;
        if (t < 50) d = 0;
        else if (t < 110) { d = (t - 50) * L / 60; walking = true; }
        else if (t < 170) d = L;
        else { d = L - (t - 170) * L / 70; walking = true; }
        if (d < 0) d = 0;
        if (d <= l1) { x = home.x; y = home.y + (ROAD_Y > home.y ? d : -d); }
        else if (d <= l1 + l2) { x = home.x + (work.x > home.x ? d - l1 : -(d - l1)); y = ROAD_Y; }
        else { x = work.x; y = ROAD_Y + (work.y > ROAD_Y ? d - l1 - l2 : -(d - l1 - l2)); }
        if (!walking && t >= 110 && t < 170) x += (int)((frame / 6 + (uint32_t)i) % 3) - 1;   // busy at work
        uint32_t hh = h32((uint32_t)p->first[0] * 131u + (uint32_t)p->first[1], p->family, (uint32_t)i);
        uint16_t shirt = p->age < 16 ? RGB(0xf08fc0) : RGB(k_role[p->role < BE_R_COUNT ? p->role : 0]);
        sprite_person(x - 1, y - 4, shirt, RGB(k_skin[hh % 5]), frame, walking, false);
        if (art_person_hook) art_person_hook(i, x, y);
        if (i == focus) {
            uint16_t m = (frame / 3) & 1 ? RGB(0xffd34d) : RGB(0xfff2b0);
            px(x - 1, y - 8, m); px(x, y - 8, m); px(x + 1, y - 8, m); px(x, y - 7, m);
            light(x - 1, y - 8, m); light(x, y - 8, m); light(x + 1, y - 8, m); light(x, y - 7, m);
        }
    }
    // weather
    if (sea == 3) {
        for (int k = 0; k < 40; k++) {
            uint32_t h = h32((uint32_t)k, 9, 9);
            int x = (int)((h % ART_W) + frame / 5) % ART_W, y = (int)(((h >> 8) % ART_H) + frame / 2) % ART_H;
            px(x, y, RGB(0xffffff));
        }
    } else if (ter != BE_TER_DESERT && (h32(g->months, (uint32_t)ci, 5) % 5) == 0) {
        for (int k = 0; k < 50; k++) {
            uint32_t h = h32((uint32_t)k, 8, 8);
            int x = (int)((h % ART_W) + frame) % ART_W, y = (int)(((h >> 8) % ART_H) + frame * 3) % ART_H;
            px(x, y, RGB(0x9cc8f0)); px(x + 1, y + 1, RGB(0x7fb0e0));
        }
    }
    // unrest: a fire on a rooftop
    if (c->unrest > 3 && nhouse) {
        int x = homes[0].x, y = homes[0].y - 9;
        px(x, y, (frame & 1) ? RGB(0xff6020) : RGB(0xffc040)); px(x + 1, y - 1, RGB(0xff8030));
        light(x, y, RGB(0xff6020));
    }
    night_pass(frame);
    if (focus >= 0 && g->cit[focus].used) portrait(g, focus, ART_W - 23, 2);
}

/* ------------------------------------------------------------------ */
/* stat strip: world shares                                            */
/* ------------------------------------------------------------------ */
void art_stat_values(const be_game_t *g, int n, int32_t out[3])
{
    out[0] = out[1] = out[2] = 0;
    if (!g->nation[n].alive) return;
    out[0] = be_nation_pop(g, n);
    out[1] = be_military_strength(g, n);
    for (int i = 0; i < BE_CITIES; i++) {
        const be_city_t *c = &g->city[i];
        if (!c->used || c->owner != n || c->site != BE_SITE_EARTH) continue;
        int32_t f, use = c->pop / 40;
        be_city_flows(g, i, &f, NULL, NULL, NULL);
        out[2] += f + use;               // food grown, before people eat
    }
}

int art_stat_rank(const be_game_t *g, int k, int32_t *val)
{
    int32_t v[BE_NATIONS][3];
    for (int n = 0; n < BE_NATIONS; n++) art_stat_values(g, n, v[n]);
    int rank = 1;
    for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].alive && v[n][k] > v[0][k]) rank++;
    if (val) *val = v[0][k];
    return rank;
}

void art_fmt_num(char *out, int n, int32_t v)
{
    int32_t a = v < 0 ? -v : v;
    const char *s = v < 0 ? "-" : "";
    if (a < 1000) snprintf(out, n, "%s%ld", s, (long)a);
    else if (a < 10000) snprintf(out, n, "%s%ld.%ldk", s, (long)(a / 1000), (long)(a / 100 % 10));
    else if (a < 1000000) snprintf(out, n, "%s%ldk", s, (long)(a / 1000));
    else snprintf(out, n, "%s%ld.%ldM", s, (long)(a / 1000000), (long)(a / 100000 % 10));
}

void art_stats(uint16_t *buf, const be_game_t *g)
{
    (void)g;
    uint16_t bg = RGB(0x0b1020);
    for (int i = 0; i < STAT_W * STAT_H; i++) buf[i] = bg;
    static const uint8_t icons[3][5] = {   // 5x5 glyphs, one bit per pixel, rows top to bottom
        { 0x04, 0x0E, 0x15, 0x04, 0x0A },   // person
        { 0x01, 0x02, 0x14, 0x08, 0x14 },   // sword
        { 0x15, 0x0E, 0x15, 0x04, 0x04 },   // wheat
    };
    static const uint32_t ic[3] = { 0x8ab4ff, 0xff8a7a, 0xf2c94c };
    for (int k = 0; k < 3; k++)
        for (int j = 0; j < 5; j++)
            for (int i = 0; i < 5; i++)
                if ((icons[k][j] >> (4 - i)) & 1) {
                    int x = STAT_CELL * k + i, y = 2 + j;
                    if ((unsigned)x < STAT_W && (unsigned)y < STAT_H) buf[y * STAT_W + x] = RGB(ic[k]);
                }
}
