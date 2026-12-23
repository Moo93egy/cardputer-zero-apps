// Beyond Earth - the title picture: a turning Earth, the Moon, Mars and a ship on its way. MIT licence.
#include "be_paint.h"
#include <math.h>

typedef struct { float r, g, b; } rgb_t;

static rgb_t T[TITLE_W * TITLE_H];

static rgb_t rgb(uint32_t c) { return (rgb_t){ (float)(c >> 16 & 255), (float)(c >> 8 & 255), (float)(c & 255) }; }
static rgb_t blend(rgb_t a, rgb_t b, float t)
{
    return (rgb_t){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t };
}
static float clamp01(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }
static float ramp(float v, float lo, float hi) { return clamp01((v - lo) / (hi - lo)); }

// noise between the grid points, so a slow turn does not jump from pixel to pixel
static float noise(float x, float y)
{
    int xi = (int)floorf(x), yi = (int)floorf(y);
    float fx = x - (float)xi, fy = y - (float)yi;
    float a = (float)p_noise(xi, yi), b = (float)p_noise(xi + 1, yi);
    float c = (float)p_noise(xi, yi + 1), d = (float)p_noise(xi + 1, yi + 1);
    return (a + (b - a) * fx + (c - a) * fy + (a - b - c + d) * fx * fy) / 255.0f;
}

static void add(int x, int y, rgb_t c, float t)
{
    if ((unsigned)x >= TITLE_W || (unsigned)y >= TITLE_H) return;
    rgb_t *p = &T[y * TITLE_W + x];
    p->r += c.r * t; p->g += c.g * t; p->b += c.b * t;
}

static void glow(float cx, float cy, float r, uint32_t c, float power)
{
    for (int y = (int)(cy - r); y <= (int)(cy + r); y++)
        for (int x = (int)(cx - r); x <= (int)(cx + r); x++) {
            float d = hypotf((float)x - cx, (float)y - cy) / r;
            if (d < 1) add(x, y, rgb(c), power * (1 - d) * (1 - d));
        }
}

static rgb_t earth_ground(float u, float v, float lat, float light)
{
    float land = noise(u, v) * 0.7f + noise(u * 2.3f + 17, v * 2.3f + 5) * 0.3f;
    float t = ramp(land, 0.50f, 0.53f);
    rgb_t sea = blend(rgb(0x0b3a6e), rgb(0x2a8fb8), ramp(land, 0.38f, 0.51f));
    float dry = noise(u * 1.7f + 40, v * 1.7f + 9);
    rgb_t soil = blend(rgb(0x3f7d3a), rgb(0xb79a5b), ramp(dry, 0.45f, 0.7f));
    soil = blend(soil, rgb(0x6b5a44), ramp(land, 0.66f, 0.78f));
    rgb_t c = blend(sea, soil, t);
    c = blend(c, rgb(0xeef4fa), ramp(fabsf(lat) + dry * 0.12f, 0.88f, 0.94f));
    c = (rgb_t){ c.r * light, c.g * light, c.b * light };
    if (light < 0.25f && t > 0.9f) {        // cities on the night side
        uint32_t h = p_hash((uint32_t)(int)(u * 1.6f), (uint32_t)(int)(v * 1.6f), 77);
        if (h % 11 == 0) c = blend(c, rgb(0xffc66a), 0.75f * (1 - light * 4));
    }
    return c;
}

// kind: 0 Earth, 1 Moon, 2 Mars. The sun is at the upper left, a little behind us.
static void planet(float cx, float cy, float r, int kind, float turn)
{
    static const float lx = -0.62f, ly = -0.48f, lz = 0.62f;
    for (int y = (int)(cy - r - 7); y <= (int)(cy + r + 7); y++)
        for (int x = (int)(cx - r - 7); x <= (int)(cx + r + 7); x++) {
            if ((unsigned)x >= TITLE_W || (unsigned)y >= TITLE_H) continue;
            float dx = ((float)x - cx) / r, dy = ((float)y - cy) / r, d = sqrtf(dx * dx + dy * dy);
            float edge = clamp01((1 - d) * r + 0.5f);
            rgb_t *p = &T[y * TITLE_W + x];
            float sun = clamp01(0.55f + (dx * lx + dy * ly) * 0.75f);
            if (kind == 0 && d > 0.98f) add(x, y, rgb(0x4fa8ff), 0.75f * sun * powf(clamp01(1 - (d - 0.98f) * r / 7), 2.2f));
            if (edge <= 0) continue;
            float dz = sqrtf(clamp01(1 - dx * dx - dy * dy));
            float light = clamp01((dx * lx + dy * ly + dz * lz) * 1.35f + 0.06f);
            float tx = dx * 0.94f + dy * 0.34f, ty = dy * 0.94f - dx * 0.34f;      // a tilted axis
            float u = atan2f(tx, dz) * 20.0f + turn, v = asinf(ty < -1 ? -1 : ty > 1 ? 1 : ty) * 20.0f + 30;
            rgb_t c;
            if (kind == 0) {
                c = earth_ground(u, v, ty, light);
                float cl = ramp(noise(u * 1.3f + turn * 0.5f + 90, v * 2.6f + 3) * 0.65f + noise(u * 3 + 11, v * 4) * 0.35f, 0.53f, 0.72f);
                rgb_t white = { 250 * light + 4, 252 * light + 6, 255 * light + 12 };
                c = blend(c, white, cl * 0.85f);
                c = blend(c, rgb(0x6db8ff), powf(d, 6) * 0.55f * light);
            } else {
                float n = noise(u * 2 + 5, v * 2) * 0.6f + noise(u * 5, v * 5 + 8) * 0.4f;
                c = kind == 1 ? blend(rgb(0x77777f), rgb(0xe2e0d8), ramp(n, 0.3f, 0.65f))
                              : blend(rgb(0x8a3420), rgb(0xe88a55), ramp(n, 0.3f, 0.7f));
                if (kind == 2 && ty < -0.86f) c = rgb(0xf4e8e0);
                c = (rgb_t){ c.r * light, c.g * light, c.b * light };
            }
            *p = blend(*p, c, edge);
        }
}

static void stars(uint32_t ms)
{
    for (int y = 0; y < TITLE_H; y++)
        for (int x = 0; x < TITLE_W; x++) {
            float band = 1 - fabsf((float)y - 128 + (float)x * 0.36f) / 62;     // the Milky Way
            float n = noise((float)x * 0.45f, (float)y * 0.45f + 20) * noise((float)x * 0.2f + 30, (float)y * 0.2f);
            rgb_t c = rgb(0x050812);
            if (band > 0) c = blend(c, rgb(0x5a5488), band * n * 0.8f);
            T[y * TITLE_W + x] = c;
        }
    for (uint32_t i = 0; i < 190; i++) {
        uint32_t h = p_hash(i, 5, 1), k = p_hash(i, 9, 2);
        int x = (int)(h % TITLE_W), y = (int)((h >> 12) % TITLE_H);
        float tw = 0.75f + 0.25f * (float)p_sin((int)(ms / 9 + k % 256)) / 256;
        uint32_t c = k % 5 == 0 ? 0xffd9b0 : k % 5 == 1 ? 0xb8d0ff : 0xffffff;
        float power = (i < 14 ? 0.95f : i < 60 ? 0.55f : 0.25f) * tw;
        add(x, y, rgb(c), power);
        if (i < 14) {
            add(x - 1, y, rgb(c), power * 0.3f); add(x + 1, y, rgb(c), power * 0.3f);
            add(x, y - 1, rgb(c), power * 0.3f); add(x, y + 1, rgb(c), power * 0.3f);
        }
    }
}

// The ship leaves the Earth on a wide curve towards Mars and leaves a trail.
static void ship_at(float t, float *x, float *y)
{
    float u = 1 - t;
    *x = u * u * 128 + 2 * u * t * 200 + t * t * 281;
    *y = u * u * 62 + 2 * u * t * 8 + t * t * 34;
}

static void ship(uint32_t ms)
{
    float t = 0.30f + (float)(ms % 12000) / 12000 * 0.62f, x, y, x2, y2;
    for (int i = 0; i < 90; i++) {
        float back = t - (float)i * 0.0035f;
        if (back < 0) break;
        ship_at(back, &x, &y);
        float fade = 1 - (float)i / 90;
        add((int)x, (int)y, blend(rgb(0x4f78c8), rgb(0xffc070), fade * fade), 0.55f * fade * fade);
    }
    ship_at(t, &x, &y);
    ship_at(t + 0.01f, &x2, &y2);
    float l = hypotf(x2 - x, y2 - y), ux = (x2 - x) / l, uy = (y2 - y) / l;
    glow(x - ux, y - uy, 6, 0xffa040, 0.7f);
    for (int i = 0; i < 14; i++) {
        float along = (float)i * 0.5f, wide = along < 1.5f ? 1.6f : along < 5 ? 1.0f : 0.3f;
        for (float s = -wide; s <= wide; s += 0.5f) {
            int sx = (int)lrintf(x + ux * along - uy * s), sy = (int)lrintf(y + uy * along + ux * s);
            if ((unsigned)sx < TITLE_W && (unsigned)sy < TITLE_H) T[sy * TITLE_W + sx] = rgb(s > 0.4f ? 0x9aa6bc : 0xf6f8ff);
        }
    }
}

void art_title(uint16_t *buf, uint32_t ms)
{
    static const uint8_t bayer[4][4] = { { 0, 8, 2, 10 }, { 12, 4, 14, 6 }, { 3, 11, 1, 9 }, { 15, 7, 13, 5 } };
    stars(ms);
    planet(281, 34, 11, 2, (float)ms * 0.0006f);
    planet(168, 134, 8, 1, 4);
    planet(66, 94, 62, 0, 12 + (float)ms * 0.0012f);
    glow(20, 38, 40, 0xbfdcff, 0.22f);      // sunlight on the rim
    ship(ms);
    for (int y = 0; y < TITLE_H; y++)
        for (int x = 0; x < TITLE_W; x++) {
            const rgb_t *p = &T[y * TITLE_W + x];
            float d = ((float)bayer[y & 3][x & 3] + 0.5f) / 16;
            int r = p_min(31, (int)(p->r * 31 / 255 + d)), g = p_min(63, (int)(p->g * 63 / 255 + d));
            int b = p_min(31, (int)(p->b * 31 / 255 + d));
            buf[y * TITLE_W + x] = (uint16_t)(r << 11 | g << 5 | b);
        }
}
