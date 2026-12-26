// Beyond Earth - the world map: coasts, mountains, borders, roads, ships, weather and the moving night. MIT licence.
#include "be_paint.h"
#include "be_scene.h"
#include <string.h>

#define TILE 8
static uint8_t s_ter[ART_H][ART_W];     // terrain of each pixel, with natural edges
static uint8_t s_hgt[ART_H][ART_W];     // relief
static uint8_t s_off[ART_H][ART_W];     // water: distance to the shore, land: distance to the sea (at most 30)
static int8_t s_own[ART_H][ART_W];      // nation, or -1
static uint32_t s_base[ART_W * ART_H];
static uint8_t s_tile[BE_MAP_H][BE_MAP_W];
typedef struct { int16_t x, y; int8_t a, b; } front_t;
static front_t s_front[900];            // border pixels between two nations
static int s_nfront;

static int tile_at(int x, int y) { return s_tile[p_clamp(y, 0, BE_MAP_H - 1)][p_clamp(x, 0, BE_MAP_W - 1)]; }

static void warp(uint32_t seed, int x, int y, int *wx, int *wy)
{
    int o = (int)(seed & 63);
    *wx = x + (p_noise(x + o, y) - 128) * 7 / 128 + (p_noise(x * 3, y * 3 + o) - 128) * 2 / 128;
    *wy = y + (p_noise(x + 31, y + 17 + o) - 128) * 7 / 128 + (p_noise(x * 3 + 9, y * 3) - 128) * 2 / 128;
}

static void build_shape(const be_game_t *g)
{
    for (int y = 0; y < BE_MAP_H; y++)
        for (int x = 0; x < BE_MAP_W; x++) s_tile[y][x] = (uint8_t)be_terrain(g, x, y);
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            int wx, wy;
            warp(g->map_seed, x, y, &wx, &wy);
            int t = tile_at(wx < 0 ? 0 : wx / TILE, wy < 0 ? 0 : wy / TILE), own = tile_at(x / TILE, y / TILE);
            // a smooth coast: how much land lies around this point, with some noise
            int ax = x - TILE / 2 + TILE, ay = y - TILE / 2 + TILE, tx = ax / TILE - 1, ty = ay / TILE - 1, fx = ax % TILE, fy = ay % TILE;
#define LAND(i, j) (tile_at(i, j) >= BE_TER_PLAIN ? 256 : 0)
            int land = ((LAND(tx, ty) * (TILE - fx) + LAND(tx + 1, ty) * fx) * (TILE - fy) + (LAND(tx, ty + 1) * (TILE - fx) + LAND(tx + 1, ty + 1) * fx) * fy) / (TILE * TILE);
#undef LAND
            if (land > 30) land += (p_noise(x * 2 + 11, y * 2) - 128) * 3 / 4 + (p_noise(x * 5, y * 5 + 7) - 128) / 4;
            if (land < 118) t = own <= BE_TER_COAST ? own : BE_TER_COAST;
            else if (t < BE_TER_PLAIN) {                         // borrow the kind of the nearest land
                t = own;
                for (int k = 0; k < 4 && t < BE_TER_PLAIN; k++) t = tile_at(tx + (k & 1), ty + (k >> 1));
                if (t < BE_TER_PLAIN) t = BE_TER_PLAIN;
            }
            s_ter[y][x] = (uint8_t)t;
            int h = p_noise(x * 2 + 5, y * 2) / 3;
            h += t == BE_TER_HILL ? 40 + p_noise(x * 3, y * 3) / 4 : t == BE_TER_SEA ? 0 : 20;
            s_hgt[y][x] = (uint8_t)p_clamp(h, 0, 255);
        }
    // distance to the shore, two passes
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            bool w = s_ter[y][x] <= BE_TER_COAST;
            int d = 30;
            if (x && (s_ter[y][x - 1] <= BE_TER_COAST) != w) d = 1; else if (x) d = p_min(d, s_off[y][x - 1] + 1);
            if (y && (s_ter[y - 1][x] <= BE_TER_COAST) != w) d = 1; else if (y) d = p_min(d, s_off[y - 1][x] + 1);
            s_off[y][x] = (uint8_t)d;
        }
    for (int y = ART_H - 1; y >= 0; y--)
        for (int x = ART_W - 1; x >= 0; x--) {
            bool w = s_ter[y][x] <= BE_TER_COAST;
            int d = s_off[y][x];
            if (x + 1 < ART_W) d = (s_ter[y][x + 1] <= BE_TER_COAST) != w ? 1 : p_min(d, s_off[y][x + 1] + 1);
            if (y + 1 < ART_H) d = (s_ter[y + 1][x] <= BE_TER_COAST) != w ? 1 : p_min(d, s_off[y + 1][x] + 1);
            s_off[y][x] = (uint8_t)d;
        }
}

static void build_owners(const be_game_t *g)
{
    static int8_t own[BE_MAP_H][BE_MAP_W];
    for (int y = 0; y < BE_MAP_H; y++)
        for (int x = 0; x < BE_MAP_W; x++) {
            int best = -1, bd = 26;
            for (int i = 0; i < BE_CITIES && s_tile[y][x] >= BE_TER_PLAIN; i++) {
                const be_city_t *c = &g->city[i];
                if (!c->used || c->site != BE_SITE_EARTH) continue;
                int dx = c->x - x, dy = c->y - y, d = dx * dx + dy * dy;
                if (d < bd) { bd = d; best = c->owner; }
            }
            own[y][x] = (int8_t)best;
        }
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            int wx, wy;
            warp(g->map_seed, x, y, &wx, &wy);
            int o = own[p_clamp(wy / TILE, 0, BE_MAP_H - 1)][p_clamp(wx / TILE, 0, BE_MAP_W - 1)];
            if (o < 0) o = own[y / TILE][x / TILE];
            int tx = (x + TILE / 2) / TILE - 1, ty = (y + TILE / 2) / TILE - 1;
            for (int k = 0; k < 4 && o < 0; k++) o = own[p_clamp(ty + (k >> 1), 0, BE_MAP_H - 1)][p_clamp(tx + (k & 1), 0, BE_MAP_W - 1)];
            s_own[y][x] = (int8_t)(s_ter[y][x] >= BE_TER_PLAIN ? o : -1);
        }
}

// small things on the land, painted once into the base picture
static void map_tree(int x, int y, uint32_t leaf, bool snow, bool pine)
{
    px_mix(x + 1, y + 1, 0, 90); px_mix(x + 2, y + 1, 0, 70);
    px(x, y, 0x4a3320);
    if (pine) { px(x, y - 1, leaf); px(x - 1, y - 1, leaf); px(x + 1, y - 1, p_dark(leaf, 70)); px(x, y - 2, snow ? 0xffffff : p_lite(leaf, 30)); px(x, y - 3, snow ? 0xffffff : leaf); }
    else { p_rect(x - 1, y - 2, 3, 2, leaf); px(x, y - 3, p_lite(leaf, 60)); px(x + 1, y - 1, p_dark(leaf, 80)); px(x - 1, y - 2, p_lite(leaf, 50)); if (snow) px(x, y - 3, 0xffffff); }
}
static void map_peak(int x, int y, int w, int h, uint32_t rock, bool snow)
{
    p_shade(x + w / 2, y - 1, w / 2 + 3, 2, 0, 70);
    p_tri(x, y, w, h, p_lite(rock, 40), p_dark(rock, 90));
    int cap = snow ? h * 2 / 3 : h / 3;
    for (int j = h - cap; j < h; j++) {
        int in = w * j / (2 * h);
        for (int i = in; i < w - in; i++)
            if (j > h - cap || ((i + x) & 1)) px(x + i, y - j, i < w / 2 ? 0xffffff : 0xb9c6d8);
    }
}
static void map_field(int x, int y, uint32_t h, int season)
{
    static const uint32_t crop[4][3] = { { 0x7fb84a, 0x8fc65a, 0xa8804a }, { 0xd8c04e, 0x86b84a, 0xe6d070 }, { 0xc89a40, 0xa8703a, 0xd8b050 }, { 0xc8c8c0, 0xa89a80, 0xdedede } };
    uint32_t c = crop[season][h % 3];
    for (int j = 0; j < 3; j++)
        for (int i = 0; i < 4; i++) px(x + i, y + j, (h & 8 ? i : j) & 1 ? p_dark(c, 40) : c);
}

static void build_base(const be_game_t *g, int sn)
{
    static const uint32_t land[7] = { 0, 0, 0x73a851, 0x4a8a42, 0x93845e, 0xdcbf80, 0xe4ecf0 };
    bool frozen = g->map_kind == BE_MAPK_FROZEN, fall = g->era == BE_ERA_FALL;
    s_nfront = 0;
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            int t = s_ter[y][x], d = s_off[y][x], n = p_noise(x * 5 + 3, y * 5);
            uint32_t c;
            if (t <= BE_TER_COAST) {       // shallows to deep water
                c = d < 9 ? p_mix(0x4fb0c0, 0x2a78ac, d * 256 / 9) : p_mix(0x2a78ac, 0x163c70, p_min((d - 9) * 14, 256));
                if (fall) c = p_mix(c, 0x4a6a5a, 70);
                c = p_mix(c, 0x0a2850, p_noise(x * 2, y * 2 + 9) / 5);
                if (frozen && d < 5 + n / 60) c = p_mix(c, 0xd8ecf4, 200 - d * 26);
            } else {
                c = land[t];
                bool cold = sn == 3 && (y < 52 + n / 12 || y > ART_H - 52 - n / 12 || t == BE_TER_HILL || frozen);
                if (sn == 2 && t == BE_TER_PLAIN) c = 0x9aa24c;
                if (sn == 2 && t == BE_TER_FOREST) c = 0x84783a;
                if (sn == 0 && t == BE_TER_PLAIN) c = 0x7cb656;
                if (sn == 1 && t == BE_TER_PLAIN) c = 0x7aa648;
                if (fall && t != BE_TER_SNOW) c = p_mix(c, 0x9a7a5a, 90);
                if (cold && t != BE_TER_DESERT) c = p_mix(c, 0xeef3f5, t == BE_TER_FOREST ? 130 : 190);
                c = n > 128 ? p_lite(c, (n - 128) / 4) : p_dark(c, (128 - n) / 3);
                int h1 = s_hgt[y][p_min(x + 1, ART_W - 1)] + s_hgt[p_min(y + 1, ART_H - 1)][x], h0 = s_hgt[y][x] * 2;
                int l = p_clamp((h0 - h1) * 4, -55, 55);           // relief: light from the top left
                c = l < 0 ? p_lite(c, -l) : p_dark(c, l);
                if (t == BE_TER_DESERT && (p_noise(x * 2, y * 6) + y * 20) % 90 < 12) c = p_dark(c, 30);
                if (d <= 2 && t != BE_TER_SNOW) c = p_mix(c, 0xecdca6, d == 1 ? 210 : 110);
            }
            s_base[y * ART_W + x] = c;
        }
    // countries: a soft colour that grows stronger towards the border
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            int o = s_own[y][x];
            if (o < 0) continue;
            int near = 9;
            for (int k = 1; k <= 4 && near == 9; k++)
                for (int s = 0; s < 4; s++) {
                    static const int8_t dir[4][2] = { { 1, 0 }, { 0, 1 }, { -1, 0 }, { 0, -1 } };
                    int nx = x + dir[s][0] * k, ny = y + dir[s][1] * k;
                    if (nx < 0 || ny < 0 || nx >= ART_W || ny >= ART_H || s_own[ny][nx] == o) continue;
                    if (s_own[ny][nx] < 0 && s_ter[ny][nx] <= BE_TER_COAST) continue;       // the coast is border enough
                    near = k;
                    if (k == 1 && s_own[ny][nx] >= 0 && s_nfront < (int)(sizeof(s_front) / sizeof(s_front[0])))
                        s_front[s_nfront++] = (front_t){ (int16_t)x, (int16_t)y, (int8_t)o, s_own[ny][nx] };
                    break;
                }
            int k = near == 1 ? 210 : near < 5 ? 130 - near * 22 : 26;
            s_base[y * ART_W + x] = p_mix(s_base[y * ART_W + x], art_nation_color[o], k);
        }
    // painted from top to bottom, so nearer things cover the ones behind
    memcpy(P, s_base, sizeof(P));
    p_ox = 0; p_top = 0;
    for (int ty = 0; ty < BE_MAP_H; ty++)
        for (int tx = 0; tx < BE_MAP_W; tx++) {
            int t = s_tile[ty][tx], x = tx * TILE, y = ty * TILE;
            uint32_t h = p_hash((uint32_t)tx, (uint32_t)ty, g->map_seed);
            bool snow = sn == 3 && (ty <= 6 || ty >= BE_MAP_H - 7 || frozen);
            bool city = false;
            int farms = 0;
            for (int i = 0; i < BE_CITIES; i++) {
                const be_city_t *c = &g->city[i];
                if (!c->used || c->site != BE_SITE_EARTH) continue;
                int dx = c->x - tx, dy = c->y - ty;
                if (!dx && !dy) city = true;
                if (dx * dx + dy * dy <= 2) farms = p_max(farms, c->lvl[BE_B_FARM]);
            }
            if (city) continue;
            if (t == BE_TER_HILL) {
                uint32_t rock = fall ? 0x8a7468 : h & 0x1000 ? 0x968a78 : 0x8a8478;
                if (h % 4 == 0) {                            // a green valley between the peaks
                    map_tree(x + 2, y + 5, 0x3a7a3a, snow, true); map_tree(x + 6, y + 7, 0x2f6a34, snow, true);
                } else if (h % 4 == 1) {
                    map_peak(x - 3 + (int)(h >> 4) % 4, y + 8, 13, 9 + (int)(h >> 6) % 4, rock, snow || frozen);
                } else {
                    map_peak(x - 2 + (int)(h >> 4) % 4, y + 4 + (int)(h >> 9) % 2, 7, 4 + (int)(h >> 6) % 3, rock, snow || frozen);
                    map_peak(x + 1 + (int)(h >> 8) % 4, y + 8, 8 + (int)(h >> 14) % 3, 5 + (int)(h >> 11) % 4, rock, snow || frozen);
                }
            } else if (t == BE_TER_FOREST) {
                static const uint32_t leaf[4][3] = { { 0x3f8a3a, 0x2f7a34, 0xf0a8c8 }, { 0x2f6f30, 0x276428, 0x3a7a34 }, { 0xc8782a, 0xb04a26, 0xd8a030 }, { 0x4a6a50, 0x3a5a44, 0x56705a } };
                for (int k = 0; k < 5; k++) {
                    uint32_t q = p_hash(h, (uint32_t)k, 3);
                    map_tree(x + (int)(q % 7), y + 2 + k + (int)(q >> 4) % 2, leaf[sn][(q >> 8) % 11 == 0 ? 2 : (q >> 8) & 1], snow, frozen || (ty < 5 && k & 1));
                }
            } else if (t == BE_TER_SNOW) {
                if (h % 3 == 0) map_tree(x + (int)(h >> 4) % 7, y + 6, 0x3a5a50, true, true);
            } else if (t == BE_TER_DESERT) {
                if (h % 5 == 0) { int q = x + (int)(h >> 4) % 6; p_rect(q, y + 3, 1, 3, 0x4f8a3a); px(q + 1, y + 4, 0x4f8a3a); px_mix(q + 2, y + 5, 0, 60); }
            } else if (t == BE_TER_PLAIN) {
                if (farms && (int)(h % 9) < farms + 1) { map_field(x + 2, y + 2, h, sn); if (h & 16) map_field(x + 3, y + 5, h >> 5, sn); }
                else if (h % 4 == 0) map_tree(x + 2 + (int)(h >> 4) % 5, y + 5, sn == 2 ? 0xc08a30 : 0x3a7a36, snow, false);
                else if (sn == 0 && h % 3 == 0) for (int k = 0; k < 4; k++) px(x + (int)(h >> (k * 3)) % 8, y + (int)(h >> (k * 3 + 4)) % 8, k & 1 ? 0xffe070 : 0xff9ad0);
            }
            if (fall && t >= BE_TER_PLAIN && t != BE_TER_SNOW && h % 11 == 0) {          // the old world's ruins
                p_rect(x + 2, y, 2, 6, 0x5a5a62); px(x + 2, y, 0x7a7a84); p_rect(x + 5, y + 3, 2, 3, 0x4a4a52); px(x + 3, y + 2, 0x2a2a30); px_mix(x + 7, y + 6, 0, 80);
            }
        }
    memcpy(s_base, P, sizeof(P));
}

/* ---------------- moving things ---------------- */
static void water(const be_game_t *g, uint32_t ms)
{
    int a = (int)(ms / 110), b = (int)(ms / 170), wave = (int)(ms / 24);
    (void)g;
    for (int y = 0; y < ART_H; y++)
        for (int x = 0; x < ART_W; x++) {
            if (s_ter[y][x] > BE_TER_COAST) continue;
            int d = s_off[y][x], v = p_noise(x + a + y / 5, y * 4) + p_noise(x * 2 - b - y / 7, y * 3 + 30);
            uint32_t *p = &P[y * ART_W + x];
            if (v > 385) *p = p_lite(*p, p_min((v - 385) * 2, 80));
            if (d <= 3) {                  // surf runs up the beach and back
                int s = p_sin(wave / 3 + p_noise(x * 2, y * 2) + d * 40);
                if (s > 90) *p = p_lite(*p, (s - 90) * (4 - d) / 5);
            }
        }
}

static void road(int x0, int y0, int x1, int y1, uint32_t c)
{
    int dx = x1 - x0, dy = y1 - y0, n = p_max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
    for (int i = 0; i <= n; i++) {
        int b = p_sin(i * 128 / p_max(n, 1)) * p_min(n / 8, 6) / 256;    // a gentle bend
        int x = x0 + dx * i / p_max(n, 1) + (dy ? b : 0), y = y0 + dy * i / p_max(n, 1) + (dy ? 0 : b);
        if ((unsigned)x >= ART_W || (unsigned)y >= ART_H) continue;
        bool w = s_ter[y][x] <= BE_TER_COAST;
        px(x, y, w ? 0x8a6a44 : c);
        px_mix(x, y + 1, 0, 60);
    }
}
static void on_road(int x0, int y0, int x1, int y1, int t, int *x, int *y)   // t 0..1024
{
    int dx = x1 - x0, dy = y1 - y0, n = p_max(dx < 0 ? -dx : dx, dy < 0 ? -dy : dy);
    int b = p_sin(t / 8) * p_min(n / 8, 6) / 256;
    *x = x0 + dx * t / 1024 + (dy ? b : 0);
    *y = y0 + dy * t / 1024 + (dy ? 0 : b);
}

static void sail(int x, int y, int dir, uint32_t hull, uint32_t cloth, uint32_t ms)
{
    int bob = p_sin((int)(ms / 9) + x * 9) > 120;
    for (int k = 1; k < 5; k++) px_mix(x - dir * (k + 2), y + (k & 1), 0xffffff, 150 - k * 28);
    p_rect(x - 2, y, 5, 1, hull); p_rect(x - 1, y + 1, 3, 1, p_dark(hull, 80));
    px(x, y - 4 + bob, 0x4a3420);
    p_rect(x - 1, y - 3 + bob, 3, 2, cloth); px(x + dir * 2, y - 2 + bob, cloth); px(x, y - 1, cloth);
}

static void city_icon(const be_game_t *g, int i, uint32_t ms, int night)
{
    const be_city_t *c = &g->city[i];
    int cx = c->x * TILE + 4, cy = c->y * TILE + 5, n = 2 + (c->pop > 900) + (c->pop > 2000) + (c->pop > 4000) + (c->pop > 8000) * 2 + (c->pop > 16000) * 2;
    uint32_t roof = scene_roof[c->owner];
    p_ellipse(cx, cy + 1, 4 + n, 3 + n / 3, g->era == BE_ERA_SPACE ? 0x9a9a92 : 0xb59a6a, 110);
    static const int8_t at[9][2] = { { 0, 0 }, { -4, 1 }, { 4, 1 }, { -2, -3 }, { 3, -3 }, { 0, 3 }, { -7, -1 }, { 7, -1 }, { -6, 3 } };
    static const uint8_t order[9] = { 3, 4, 6, 7, 0, 1, 2, 5, 8 };
    for (int q = 0; q < 9; q++) {
        int k = order[q];
        if (k >= n) continue;
        int x = cx + at[k][0], y = cy + at[k][1];
        int h = k == 0 ? 3 + n / 2 : 2 + (int)(p_hash((uint32_t)k, (uint32_t)i, 1) % 3) * (c->pop > 4000);
        if (g->era == BE_ERA_SPACE && h > 3) {              // towers
            p_rect(x - 1, y - h - 1, 3, h + 1, 0xd8dde6); p_rect(x + 1, y - h - 1, 1, h + 1, 0x98a2b4); p_rect(x - 1, y - h - 1, 3, 1, roof);
            for (int j = 1; j < h; j += 2) px(x - 1 + (j / 2 & 1), y - h + j, night ? SHINE(0xffe08a) : 0x6f8fb0);
        } else {
            p_rect(x - 1, y - h + 1, 3, h, 0xf2e6c8); p_rect(x + 1, y - h + 1, 1, h, 0xc8b894);
            p_rect(x - 2, y - h, 5, 1, roof); p_rect(x - 1, y - h - 1, 3, 1, p_lite(roof, 60));
            px(x, y, night ? SHINE(0xffd070) : 0x5a3a22);
        }
        px_mix(x + 2, y, 0, 90); px_mix(x + 3, y, 0, 60);
    }
    if (night) p_glow(cx, cy, 14 + n * 2, 0xffb860, night * 3 / 4);
    int w = be_city_wonder(g, i);
    if (w >= 0) {                                            // a great work shines over the roofs
        int s = p_sin((int)(ms / 10) + i * 40);
        p_rect(cx - 5, cy - 9, 3, 7, 0xffe9a0); px(cx - 4, cy - 10, 0xffffff); px(cx - 3, cy - 5, 0xc89a40); p_rect(cx - 6, cy - 3, 5, 1, 0xc8a050);
        if (s > 150) { px(cx - 4, cy - 12, SHINE(0xffffff)); px(cx - 6, cy - 10, SHINE(0xfff0b0)); px(cx - 2, cy - 10, SHINE(0xfff0b0)); }
    }
    if (i < BE_NATIONS) {                                    // founding city: a waving flag
        p_rect(cx + 5, cy - 12, 1, 9, 0x33302c);
        for (int k = 0; k < 6; k++) p_rect(cx + 6 + k, cy - 12 + (p_sin(k * 40 - (int)(ms / 5)) > 60), 1, 3, k == 5 ? p_lite(art_nation_color[c->owner], 60) : art_nation_color[c->owner]);
    }
    if (c->unrest > 3) for (int k = 0; k < 4; k++) { int t = (int)((ms / 40 + (uint32_t)k * 12) % 48); p_puff(cx - 3 + t / 10, cy - 5 - t / 4, 1 + t / 20, 0x40403c, 180 - t * 3); }
}

static void clouds(const be_game_t *g, uint32_t ms)
{
    for (int k = 0; k < 5; k++) {
        uint32_t h = p_hash((uint32_t)k, g->map_seed, 91);
        int cx = (int)((h % 330 + ms / (140 + (uint32_t)k * 35)) % 330) - 45, cy = 10 + (int)(h >> 9) % 130;
        for (int pass = 0; pass < 2; pass++)
            for (int j = 0; j < 5; j++) {
                uint32_t q = p_hash(h, (uint32_t)j, 7);
                int x = cx + (j - 2) * 6 + (int)(q % 5), y = cy + (int)(q >> 4) % 4 - (j == 2 ? 2 : 0), r = 4 + (int)(q >> 8) % 3;
                if (pass == 0) p_ellipse(x + 7, y + 11, r + 1, r / 2 + 1, 0x001020, 50);
                else p_puff(x, y, r, 0xf4f8ff, 165);
            }
    }
}

static bool battle_on(const be_game_t *g, const be_battle_t *b)
{
    return b->months && b->from < BE_CITIES && b->to < BE_CITIES && b->att < BE_NATIONS && g->city[b->from].used && g->city[b->to].used &&
           g->city[b->from].site == BE_SITE_EARTH && g->city[b->to].site == BE_SITE_EARTH;
}
static bool fighting(const be_game_t *g, int a, int b)       // a real attack is on: no patrols for these two
{
    for (int k = 0; k < BE_BATTLES; k++) {
        const be_battle_t *t = &g->ext.battle[k];
        if (battle_on(g, t) && (t->att == a || t->att == b)) return true;
    }
    return false;
}

// An attack: a column with its banner marches from city to city, and steel flashes at the walls.
static void battles(const be_game_t *g, uint32_t ms)
{
    for (int k = 0; k < BE_BATTLES; k++) {
        const be_battle_t *b = &g->ext.battle[k];
        if (!battle_on(g, b)) continue;
        int x0 = g->city[b->from].x * TILE + 4, y0 = g->city[b->from].y * TILE + 5, x1 = g->city[b->to].x * TILE + 4, y1 = g->city[b->to].y * TILE + 5;
        int len = p_max(p_max(x1 > x0 ? x1 - x0 : x0 - x1, y1 > y0 ? y1 - y0 : y0 - y1), 8), dir = x1 >= x0 ? 1 : -1;
        uint32_t uni = art_nation_color[b->att];
        for (int i = 0; i < len; i += 3) {                   // the trodden path
            int x, y;
            on_road(x0, y0, x1, y1, i * 1024 / len, &x, &y);
            px_mix(x, y + 1, 0x4a2a12, 150);
        }
        for (int i = 0; i < 8; i++) {
            int x, y, t = (int)((ms / 70 + (uint32_t)(i * 5)) % (uint32_t)len);
            on_road(x0, y0, x1, y1, t * 1024 / len, &x, &y);
            y -= p_sin((int)(ms / 3) + i * 70) > 100;
            px_mix(x - dir, y + 2, 0, 90);
            px(x, y - 3, 0x3a3a44); px(x, y - 2, 0xe8c8a0); p_rect(x, y - 1, 2, 2, uni); px(x + ((ms / 160 + (uint32_t)i) & 1), y + 1, 0x2a1e1a);
            px(x + dir * 2, y - 3, 0xf0f0f8); px(x + dir * 2, y - 2, 0x8a6a40);
            if (i == 7) {
                p_rect(x - 1, y - 9, 1, 8, 0x4a3018);
                for (int j = 0; j < 5; j++) p_rect(x + j, y - 9 + (p_sin(j * 45 - (int)(ms / 4)) > 60), 1, 3, j == 4 ? p_lite(uni, 60) : uni);
            }
        }
        uint32_t q = p_hash(ms / 110, (uint32_t)k, 7);
        if (ms / 220 % 3) {                                  // blades cross over the walls
            for (int t = -3; t <= 3; t++) { px(x1 + t, y1 - 12 + t, SHINE(0xffffff)); px(x1 - t, y1 - 12 + t, SHINE(0xd8dce8)); }
            px(x1, y1 - 12, SHINE(0xffe070));
        }
        px(x1 + (int)(q % 15) - 7, y1 - (int)(q >> 5) % 8, SHINE(0xffc040));
        p_glow(x1, y1 - 6, 14, 0xffb060, 120 + (int)(q % 90));
    }
}
static void burning(const be_game_t *g, uint32_t ms)
{
    for (int i = 0; i < BE_CITIES; i++) {
        const be_city_t *c = &g->city[i];
        if (!g->ext.burn[i] || !c->used || c->site != BE_SITE_EARTH) continue;
        int cx = c->x * TILE + 4, cy = c->y * TILE + 5;
        for (int k = 0; k < 9; k++) {                        // smoke leans with the wind
            int t = (int)((ms / 45 + (uint32_t)k * 9) % 81);
            p_puff(cx - 2 + k % 3 * 2 + t / 5, cy - 5 - t / 3, 1 + t / 20, 0x38343a, 200 - t * 2);
        }
        for (int f = 0; f < 7; f++) {
            uint32_t h = p_hash((uint32_t)f, ms / 90, (uint32_t)i);
            int x = cx - 7 + f * 2 + (int)(h & 1), y = cy + (f * 5 % 4) - 1, tall = 3 + (int)((h >> 3) % 4);
            for (int j = 0; j < tall; j++) px(x, y - j, j >= tall - 1 ? SHINE(0xffe880) : j > tall / 2 ? SHINE(0xffa030) : SHINE(0xf04818));
            if (f & 1) px(x + 1, y, SHINE(0xff8020));
        }
        p_glow(cx, cy - 3, 26, 0xff6020, 190 + (int)(p_hash(ms / 90, (uint32_t)i, 3) % 60));
    }
}

static void wars(const be_game_t *g, uint32_t ms)
{
    for (int i = 0; i < s_nfront; i++) {                     // the front burns
        const front_t *f = &s_front[i];
        if (!((g->nation[f->a].war >> f->b) & 1)) continue;
        uint32_t q = p_hash((uint32_t)i, ms / 160, 5);
        px(f->x, f->y, q & 1 ? SHINE(0xff4030) : 0xc02a20);
        if (q % 23 == 0) { px(f->x, f->y - 1, SHINE(0xffd060)); px(f->x, f->y - 2, SHINE(0xff8030)); p_glow(f->x, f->y, 8, 0xff6030, 160); }
    }
    for (int a = 0; a < BE_NATIONS; a++)                     // armies march between the capitals
        for (int b = a + 1; b < BE_NATIONS; b++) {
            if (!((g->nation[a].war >> b) & 1) || !g->nation[a].alive || !g->nation[b].alive || fighting(g, a, b)) continue;
            int ca = -1, cb = -1;
            int bd = 1 << 30;
            for (int i = 0; i < BE_CITIES; i++)
                for (int j = 0; j < BE_CITIES; j++) {
                    const be_city_t *p = &g->city[i], *q = &g->city[j];
                    if (!p->used || !q->used || p->owner != a || q->owner != b || p->site || q->site) continue;
                    int d = (p->x - q->x) * (p->x - q->x) + (p->y - q->y) * (p->y - q->y);
                    if (d < bd) { bd = d; ca = i; cb = j; }
                }
            if (ca < 0) continue;
            int x0 = g->city[ca].x * TILE + 4, y0 = g->city[ca].y * TILE + 5, x1 = g->city[cb].x * TILE + 4, y1 = g->city[cb].y * TILE + 5;
            int t = (int)(ms / 8 % 1400);
            int adv = p_min(t, 1000) * 480 / 1000;
            for (int side = 0; side < 2; side++)
                for (int k = 0; k < 5; k++) {
                    int x, y, s = side ? 1024 - adv + k * 26 : adv - k * 26;
                    if (s < 0 || s > 1024) continue;
                    on_road(x0, y0, x1, y1, s, &x, &y);
                    y += (k & 1) - (p_sin((int)(ms / 3) + k * 90) > 100);
                    px(x, y - 1, 0xe8c8a0); p_rect(x, y, 1, 2, art_nation_color[side ? b : a]); px(x + (side ? -1 : 1), y - 2, 0xe8e8f0);
                }
            if (t > 1000) {                                  // they meet
                int x, y;
                on_road(x0, y0, x1, y1, 512, &x, &y);
                uint32_t q = p_hash(ms / 90, (uint32_t)(a * 4 + b), 1);
                p_puff(x + (int)(q % 9) - 4, y + (int)(q >> 4) % 5 - 3, 3, 0xd8c8b0, 130);
                px(x + (int)(q >> 8) % 7 - 3, y - (int)(q >> 12) % 5, SHINE(0xffffff)); px(x + (int)(q >> 16) % 9 - 4, y - (int)(q >> 20) % 5, SHINE(0xffc040));
                p_glow(x, y, 12, 0xffb060, 150 + (int)(q % 80));
            }
        }
}

void art_world(uint16_t *buf, const be_game_t *g, int sel_city, int sel_kind, uint32_t ms)
{
    static uint32_t key_shape, key_base;
    uint32_t ks = p_hash(g->map_seed, g->map_kind + g->ext4.sea * 16u, 1) | 1u;       // the sea can rise
    int sn = scene_season(g);
    uint32_t kb = p_hash(ks, (uint32_t)sn * 4u + g->era, 2);
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].site == BE_SITE_EARTH) kb = p_hash(kb, (uint32_t)(g->city[i].owner * 1024 + g->city[i].x * 32 + g->city[i].y), (uint32_t)(i * 10 + g->city[i].lvl[BE_B_FARM]));
    if (ks != key_shape) { build_shape(g); key_shape = ks; key_base = 0; }
    if (kb != key_base) { build_owners(g); build_base(g, sn); key_base = kb; }
    scene_watch(g, ms);
    memcpy(P, s_base, sizeof(P));
    p_ox = 0; p_top = 0;
    p_glow_clear();
    water(g, ms);
    int phase = scene_phase(ms, 0);

    // roads to the nearest friendly city, with traffic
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
        if (best < 0) continue;
        const be_city_t *b = &g->city[best];
        int x0 = a->x * TILE + 4, y0 = a->y * TILE + 6, x1 = b->x * TILE + 4, y1 = b->y * TILE + 6;
        road(x0, y0, x1, y1, g->era == BE_ERA_SPACE ? 0xd8cdb4 : 0xc2a472);
        for (int k = 0; k < 2; k++) {
            int x, y;
            on_road(x0, y0, x1, y1, back_forth(ms + (uint32_t)(i * 1700 + k * 5200), 9000), &x, &y);
            p_rect(x - 1, y - 1, 2, 1, k ? 0xe8e0d0 : art_nation_color[a->owner]); px(x + 1, y - 1, 0x3a2a1a);
            if (scene_night(scene_phase(ms, x)) > 100) { px(x, y - 1, SHINE(0xffe8a0)); p_glow(x, y, 5, 0xffd080, 120); }
        }
    }
    // trade partners: goods travel between the capitals
    for (int a = 0; a < BE_NATIONS; a++)
        for (int b = a + 1; b < BE_NATIONS; b++) {
            if (!((g->nation[a].pact >> b) & 1) || !g->nation[a].alive || !g->nation[b].alive || !g->city[a].used || !g->city[b].used) continue;
            int x0 = g->city[a].x * TILE + 4, y0 = g->city[a].y * TILE + 4, x1 = g->city[b].x * TILE + 4, y1 = g->city[b].y * TILE + 4;
            for (int k = 0; k < 6; k++) {
                int x, y;
                on_road(x0, y0, x1, y1, (int)((ms / 12 + (uint32_t)k * 170) % 1024), &x, &y);
                px(x, y, SHINE(0xffe28a)); px_mix(x - 1, y, 0xffd060, 120); px_mix(x + 1, y, 0xffd060, 120);
            }
        }
    // ships on open water
    int ships = 5 + (g->ext4.age == BE_AGE_TRADE ? 4 : 0) + (g->era == BE_ERA_SAIL ? 2 + p_min(g->launches, 4) : 0);
    for (int k = 0; k < ships; k++) {
        int ty = 2 + (int)(p_hash((uint32_t)k, g->map_seed, 3) % (BE_MAP_H - 4)), r0 = -1, r1 = -1;
        for (int tx = 0; tx < BE_MAP_W; tx++) {
            if (s_tile[ty][tx] <= BE_TER_COAST) { if (r0 < 0) r0 = tx; r1 = tx; }
            else if (r0 >= 0 && r1 - r0 >= 3) break;
            else r0 = -1;
        }
        if (r0 < 0 || r1 - r0 < 3) continue;
        int span = (r1 - r0) * TILE, full = span * 160, t = (int)((ms + (uint32_t)k * 9100) % (uint32_t)(full * 2));
        int dir = t < full ? 1 : -1, x = r0 * TILE + 4 + (dir > 0 ? t : full * 2 - t) * span / full, y = ty * TILE + 4;
        if (s_ter[y][p_clamp(x, 0, ART_W - 1)] > BE_TER_COAST) continue;
        sail(x, y, dir, k >= 5 ? 0x6a3a20 : 0x7a5230, k >= 5 ? art_nation_color[0] : 0xf6f2e8, ms);
        if (scene_night(scene_phase(ms, x)) > 100) { px(x, y - 2, SHINE(0xffe0a0)); p_glow(x, y, 7, 0xffc070, 150); }
    }
    wars(g, ms);
    for (int y = 0; y < BE_MAP_H; y++)                       // from back to front
        for (int i = 0; i < BE_CITIES; i++)
            if (g->city[i].used && g->city[i].site == BE_SITE_EARTH && g->city[i].y == y) city_icon(g, i, ms, scene_night(scene_phase(ms, g->city[i].x * TILE)));
    battles(g, ms);
    burning(g, ms);
    int cx = g->city[0].x * TILE + 4, cy = g->city[0].y * TILE;
    if (g->celebrate || scene_party_ms(ms) >= 0) {
        for (int i = 0; i < (art_victory ? BE_NATIONS : BE_CITIES); i++)
            if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site == BE_SITE_EARTH) { scene_fireworks(g->city[i].x * TILE + 4, g->city[i].y * TILE - 14, art_victory ? 24 : 12, 9, ms, (uint32_t)i); if (!art_victory) break; }
    }
    clouds(g, ms);
    // what flies above the weather
    if (g->achievements & BE_ACH_SATELLITE && g->era != BE_ERA_SAIL) {
        int ns = 1 + (g->launches > 4) + (g->launches > 10);
        for (int k = 0; k < ns; k++) {
            int x = (int)((ms / (uint32_t)(34 - k * 7) + (uint32_t)k * 97) % 290) - 25, y = 12 + k * 22 + p_sin(x + k * 60) * 6 / 256;
            if (g->era == BE_ERA_DRAGONS) { p_shade(x - 3, y + 9, 7, 1, 0, 60); scene_dragon_small(x, y, k == 1 ? 0x3fae5a : 0xd04a30, ms); continue; }
            for (int t = 1; t < 9; t++) px_mix(x - t - 3, y, 0x9fe0ff, 110 - t * 12);
            p_rect(x - 3, y, 2, 1, SHINE(0x6fa8ff)); p_rect(x + 2, y, 2, 1, SHINE(0x6fa8ff)); p_rect(x - 1, y - 1, 3, 2, SHINE(0xe8f0ff));
            if (ms / 400 & 1) px(x, y - 2, SHINE(0xff5050));
        }
    }
    int fl = scene_launch_ms(ms);
    if (fl >= 0 && g->city[0].used && g->city[0].owner == BE_PLAYER) {
        int t = fl / 40, up = t * t / 60 + t / 3;            // slow at first, then faster
        if (g->era == BE_ERA_DRAGONS) scene_dragon_small(cx + t / 3, cy - up, 0xd04a30, ms);
        else if (g->era == BE_ERA_SAIL) ;                    // ships just sail
        else {
            for (int i = 0; i < p_min(up, 150); i++) {
                int age = up - i;
                p_puff(cx + i * i / 900 + p_sin(i * 13) / 200, cy - i, 1 + age / 40, 0xe8e8ec, p_clamp(190 - age, 0, 190));
            }
            int x = cx + up * up / 900, y = cy - up;
            p_rect(x, y - 4, 2, 4, SHINE(0xffffff)); px(x, y, SHINE(0xffb040)); px(x + 1, y, SHINE(0xffe080)); px(x, y + 1, SHINE(0xff6020));
            p_glow(x, y, 18, 0xffb060, 220);
        }
    }
    // Moon and Mars (or the isles) in the corner once we live there
    for (int k = 0; k < 2; k++) {
        if (!(k ? g->mars_city : g->moon_city)) continue;
        int x = 227, y = k ? 31 : 11;
        p_ellipse(x, y, 11, 11, 0x060a18, 120);
        if (g->era == BE_ERA_DRAGONS || g->era == BE_ERA_SAIL) {
            bool sky = g->era == BE_ERA_DRAGONS;
            int bob = sky ? p_sin((int)(ms / 20) + k * 90) / 200 : 0;
            if (sky) for (int j = 0; j < 6; j++) p_rect(x - 6 + j, y + 1 + j + bob, 13 - j * 2, 1, p_dark(0x9a7a50, j * 24));
            else { p_ellipse(x, y + 1, 8, 5, 0x5fc0c8, 256); p_ellipse(x, y + 1, 6, 3, 0xecd8a0, 256); }
            p_ellipse(x, y + bob, 6, 2, 0x5fb850, 256);
            map_tree(x - 3, y + bob, 0x2f8a3a, false, sky); map_tree(x + 3, y + 1 + bob, 0x3a9a44, false, false);
            px(x, y - 1 + bob, SHINE(0xffe08a)); p_rect(x - 1, y - 3 + bob, 3, 2, k ? 0xd0583c : 0xc8a060);
        } else {
            p_ball(x, y, 7, k ? 0xd0603c : 0xb8b8c0);
            if (k) { p_shade(x - 4, y - 1, 8, 1, 0x7a2a18, 110); p_shade(x - 2, y + 2, 6, 1, 0x7a2a18, 90); p_rect(x - 2, y - 7, 4, 1, 0xf4f4f4); }
            else { px(x - 3, y - 2, 0x8a8a94); px(x + 1, y + 1, 0x80808a); px(x + 2, y - 3, 0x8a8a94); px(x - 1, y + 4, 0x70707a); px(x - 2, y - 2, 0x9a9aa4); }
            px(x + 2, y + 2, SHINE(0xffe08a)); px(x + 3, y + 3, SHINE(0xffd060));
        }
    }
    // the marker around the chosen place
    int sx = -1, sy = -1, r = 10;
    if (sel_kind == 0 && sel_city >= 0) { sx = g->city[sel_city].x * TILE + 4; sy = g->city[sel_city].y * TILE + 3; }
    else if (sel_kind == 2) { sx = 227; sy = 11; }
    else if (sel_kind == 3) { sx = 227; sy = 31; }
    if (sx >= 0) {
        r += p_sin((int)(ms / 4)) > 0;
        for (int k = 0; k < 4; k++) {
            int ux = k & 1 ? 1 : -1, uy = k & 2 ? 1 : -1;
            for (int i = 0; i < 5; i++) {
                px(sx + ux * (r - i), sy + uy * r, SHINE(0xffd84a)); px(sx + ux * r, sy + uy * (r - i), SHINE(0xffd84a));
                px_mix(sx + ux * (r - i), sy + uy * r + 1, 0, 110); px_mix(sx + ux * r + 1, sy + uy * (r - i), 0, 110);
            }
        }
    }
    p_finish(buf, phase, 190, 350, 0);
    scene_age(buf, g, ms);
}
