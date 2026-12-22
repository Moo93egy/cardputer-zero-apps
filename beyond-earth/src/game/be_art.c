// Beyond Earth - number strip and ranks: people, army and food of the nations. Original code, MIT licence.
#include "be_art.h"
#include <stdio.h>

#define RGB(h) ((uint16_t)(((((h) >> 19) & 0x1f) << 11) | ((((h) >> 10) & 0x3f) << 5) | (((h) >> 3) & 0x1f)))
void (*art_person_hook)(int citizen, int x, int y);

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
