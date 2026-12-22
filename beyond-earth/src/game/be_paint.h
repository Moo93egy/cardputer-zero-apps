// Beyond Earth - painting tools for the scenes: 240 x 152 pixels, light, glow and dithering. MIT licence.
// Pixels are 0xEERRGGBB: EE is how much a pixel shines by itself (0 = lit by the sky, 255 = a lamp).
#pragma once
#include "be_art.h"

#define SHINE(c) ((c) | 0xff000000u)

extern uint32_t P[ART_W * ART_H];       // the picture being painted
extern int p_ox;                        // left edge of the view, in scene pixels
extern int p_top;                       // rows above this one stay untouched (half-built works)

static inline int p_min(int a, int b) { return a < b ? a : b; }
static inline int p_max(int a, int b) { return a > b ? a : b; }
static inline int p_clamp(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
uint32_t p_hash(uint32_t a, uint32_t b, uint32_t c);
int p_sin(int a);                       // a: 0..255 for a full turn, result -256..256
static inline int p_cos(int a) { return p_sin(a + 64); }
int p_noise(int x, int y);              // smooth 64 x 64 tile, 0..255

static inline uint32_t p_mix(uint32_t a, uint32_t b, int t)      // t 0..256, keeps the shine of a
{
    uint32_t rb = (((a & 0xff00ffu) * (uint32_t)(256 - t) + (b & 0xff00ffu) * (uint32_t)t) >> 8) & 0xff00ffu;
    uint32_t g = (((a & 0x00ff00u) * (uint32_t)(256 - t) + (b & 0x00ff00u) * (uint32_t)t) >> 8) & 0x00ff00u;
    return (a & 0xff000000u) | rb | g;
}
static inline uint32_t p_dark(uint32_t c, int t) { return p_mix(c, 0, t); }
static inline uint32_t p_lite(uint32_t c, int t) { return p_mix(c, 0xffffff, t); }

static inline void px(int x, int y, uint32_t c)
{
    x -= p_ox;
    if ((unsigned)x < ART_W && y >= p_top && y < ART_H) P[y * ART_W + x] = c;
}
static inline void px_mix(int x, int y, uint32_t c, int t)
{
    x -= p_ox;
    if ((unsigned)x < ART_W && y >= p_top && y < ART_H) {
        uint32_t *p = &P[y * ART_W + x];
        *p = p_mix(*p, c, t);
        if (c >> 24 && t > 128) *p |= 0xff000000u;
    }
}
void p_rect(int x, int y, int w, int h, uint32_t c);
void p_shade(int x, int y, int w, int h, uint32_t c, int t);
void p_line(int x0, int y0, int x1, int y1, uint32_t c);
void p_disc(int cx, int cy, int r, uint32_t c);
void p_ellipse(int cx, int cy, int rx, int ry, uint32_t c, int t);
void p_ball(int cx, int cy, int r, uint32_t c);                  // shaded like a sphere, lit from the top left
void p_tri(int x, int y, int w, int h, uint32_t c, uint32_t side);   // a roof or peak: x,y = left foot, h up
void p_puff(int cx, int cy, int r, uint32_t c, int t);           // soft smoke or cloud

void p_glow_clear(void);
void p_glow(int x, int y, int r, uint32_t c, int power);         // light that falls on what is around it

typedef struct { int16_t r, g, b; } p_light_t;                   // 256 = full daylight
// day phase 0..1023: day, dusk (635), night (740), dawn (950)
p_light_t p_sky_light(int phase, int depth);                     // depth 0..256: how dark nights get
int p_night(int phase);                                          // 0..256
// light the picture and write it as RGB565 with a fine dither. lx: extra phase per 256 pixels to the right (world map)
void p_finish(uint16_t *out, int phase, int depth, int lx, int haze);
