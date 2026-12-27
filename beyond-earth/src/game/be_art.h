// Beyond Earth - the drawn world: map, towns, colonies, faces and charts, in RGB565.
// Pure C, no LVGL, so scenes can be rendered and checked on a PC. Times are in milliseconds.
#pragma once
#include "be_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ART_W 240
#define ART_H 152
#define ART_TOWN_W 336        // a town is wider than the view; cam is the left edge of the view
#define ART_FACE 44

// World overview. sel_city: city index or -1; sel_kind: 0 city, 1 none, 2 moon, 3 mars.
void art_world(uint16_t *buf, const be_game_t *g, int sel_city, int sel_kind, uint32_t ms);
// A living town (or colony). focus: citizen index to mark, or -1.
void art_town(uint16_t *buf, const be_game_t *g, int city, int focus, uint32_t ms, int cam);
// A person's face, ART_FACE x ART_FACE.
void art_face(uint16_t *buf, const be_game_t *g, int citizen, uint32_t ms);
// The title picture, TITLE_W x TITLE_H, with room for the name at the right.
#define TITLE_W 320
#define TITLE_H 170
void art_title(uint16_t *buf, uint32_t ms);
// History of all nations as lines. Returns the value at the top of the chart.
int32_t art_chart(uint16_t *buf, int w, int h, const be_game_t *g, int what);
extern const uint32_t art_nation_color[BE_NATIONS];

// Strip above the map: three icons (people, army, food); the UI writes your numbers and rank beside them.
#define STAT_W 104
#define STAT_H 9
#define STAT_CELL 36          // art pixels between the icons (shown at 2x)
void art_stats(uint16_t *buf, const be_game_t *g);
// your rank among living nations for value k (1 = best), and the value itself
int art_stat_rank(const be_game_t *g, int k, int32_t *val);
void art_fmt_num(char *out, int n, int32_t v);  // 950, 2.6k, 12k, 1.2M
// the three values for nation n (people, army strength, food grown a month)
void art_stat_values(const be_game_t *g, int n, int32_t out[3]);

// Time of day where a city lies: 0 day, 1 dusk, 2 night, 3 dawn. The night crosses the map from east to west.
int art_daytime(const be_game_t *g, int city, uint32_t ms);
const char *art_daytime_name(const be_game_t *g, int city, uint32_t ms);

// Optional: called for each citizen drawn by art_town with the position of their feet (town pixels).
extern void (*art_person_hook)(int citizen, int x, int y);
extern bool art_victory;                // an ending is on the screen: fireworks without end

#ifdef __cplusplus
}
#endif
