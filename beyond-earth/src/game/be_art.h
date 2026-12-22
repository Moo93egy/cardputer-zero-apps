// Beyond Earth - pixel-art scenes drawn into a small RGB565 buffer (shown at 2x on screen).
// Pure C, no LVGL, so scenes can be rendered and checked on a PC.
#pragma once
#include "be_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ART_W 120
#define ART_H 76

// World overview. sel_city: city index or -1; sel_kind: 0 city, 1 none, 2 moon, 3 mars.
void art_world(uint16_t *buf, const be_game_t *g, int sel_city, int sel_kind, uint32_t frame);
// A living town (or colony). focus: citizen index to highlight and show a portrait for, or -1.
void art_town(uint16_t *buf, const be_game_t *g, int city, int focus, uint32_t frame);

// Strip above the map: three icons (people, army, food); the UI writes your numbers and rank beside them.
#define STAT_W 104
#define STAT_H 9
#define STAT_CELL 36          // art pixels between the icons (x2 on screen)
void art_stats(uint16_t *buf, const be_game_t *g);
// your rank among living nations for value k (1 = best), and the value itself
int art_stat_rank(const be_game_t *g, int k, int32_t *val);
void art_fmt_num(char *out, int n, int32_t v);  // 950, 2.6k, 12k, 1.2M
// the three values for nation n (people, army strength, food grown a month)
void art_stat_values(const be_game_t *g, int n, int32_t out[3]);

// Time of day for a frame: 0 day, 1 dusk, 2 night, 3 dawn.
int art_daytime(uint32_t frame);
const char *art_daytime_name(uint32_t frame);

// Optional: called for each citizen drawn by art_town with the position of their feet (art pixels).
// Touch versions use it to find who was tapped. NULL by default.
extern void (*art_person_hook)(int citizen, int x, int y);

#ifdef __cplusplus
}
#endif
