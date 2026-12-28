// Beyond Earth - what the map and the towns share.
#pragma once
#include "be_paint.h"

extern const uint32_t scene_roof[BE_NATIONS];

#define SCENE_DAY_MS 108000u
void scene_age(uint16_t *buf, const be_game_t *g, uint32_t ms);
int scene_season(const be_game_t *g);                // 0 spring, 1 summer, 2 autumn, 3 winter
int scene_phase(uint32_t ms, int map_x);             // time of day at a column of the map, see p_sky_light
static inline int scene_night(int phase) { return p_night(phase); }

// Launches and parties last a few seconds, however fast the months go by.
void scene_watch(const be_game_t *g, uint32_t ms);
int scene_launch_ms(uint32_t ms);                    // milliseconds since lift-off, or -1
int scene_party_ms(uint32_t ms);
void scene_fireworks(int cx, int cy, int sx, int sy, uint32_t ms, uint32_t seed);

void scene_dragon_small(int x, int y, uint32_t body, uint32_t ms);
void scene_dragon(int x, int y, uint32_t body, uint32_t ms, bool flying);
void scene_colony(uint16_t *buf, const be_game_t *g, int city, int focus, uint32_t ms, int cam);
static inline int back_forth(uint32_t ms, int full)      // 0..1024..0
{
    int t = (int)(ms % (uint32_t)(full * 2));
    return t < full ? t * 1024 / full : 2048 - t * 1024 / full;
}
