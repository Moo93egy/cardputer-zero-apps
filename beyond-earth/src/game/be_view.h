// Beyond Earth - screen model and navigation. Pure C (no LVGL), host-testable.
// Cardputer Zero: arrows move, Enter chooses, Esc goes back; every menu still ends with a Back row.
// World map -> Town (people) -> short menu over the scene; Your realm -> goal, space, rivals.
#pragma once
#include "be_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define BEV_ROWS  48
#define BEV_DEPTH 10

typedef enum {
    BEV_WORLD = 0, BEV_TOWN, BEV_CITY_MENU, BEV_PERSON_MENU, BEV_REALM, BEV_RIVAL, BEV_CHRONICLE,
    BEV_SETTINGS, BEV_HELP, BEV_CONFIRM_NEW, BEV_DECISION, BEV_GAMEOVER, BEV_ACHIEVEMENTS, BEV_PERSON_DECIDE,
    BEV_COLONY, BEV_SETTLERS, BEV_HEROES,
    BEV_RESEARCH, BEV_LAWS, BEV_BUILD, BEV_WORKS, BEV_CHART, BEV_FAMILIES,
    BEV_ENDING, BEV_RUNS, BEV_DEAL, BEV_WAYS,
    BEV_SCREEN_COUNT
} bev_screen_t;

typedef enum { BEV_C_TEXT = 0, BEV_C_GOOD, BEV_C_BAD, BEV_C_ACCENT, BEV_C_DIM, BEV_C_SPACE,
               BEV_C_N0, BEV_C_N1, BEV_C_N2, BEV_C_N3 } bev_color_t;

typedef enum { BEV_ROW_STAT = 0, BEV_ROW_ACTION, BEV_ROW_HEAD } bev_row_kind_t;

typedef struct {
    char text[64];
    char value[20];
    int8_t bar;          // -1 none, else 0..100
    uint8_t kind;        // bev_row_kind_t
    uint8_t color;       // bev_color_t for the text
    uint8_t icon;        // art_icon_t, 0 = none
    uint8_t vcolor;      // bev_color_t for the value / bar
    int16_t act, arg;    // what OK does
    char hint[96];       // shown at the bottom while this row is selected
} bev_row_t;

typedef struct {
    bev_screen_t screen;
    char title[48];
    char body[260];      // optional wrapped paragraph above the rows
    bev_row_t rows[BEV_ROWS];
    int n_rows;
    int sel;             // selected row (or world item), -1 = read-only screen
    int scroll;          // first row to show on read-only screens
    // world map and town scene extras
    bool is_map;
    bool is_scene;       // living town view
    bool scene_menu;     // short menu drawn under the town scene
    uint8_t ending;      // the picture celebrates a victory: be_end_t
    bool question;       // the picture stands beside the text, the choices below both
    uint8_t picture;     // art_pic_t shown at the left, 0 = none
    uint8_t ruler;       // or the face of this rival, 0 = none
    bool town_back;      // town: the "back to the map" item is selected
    char help[320];      // help popup text, empty = closed
    int chart;           // history chart shown: be_hist_t + 1, or 0
    int scene_city;
    int focus;           // citizen shown in the town, -1 = whole town
    int cur_x, cur_y;    // cursor pixel position on the map, -1 hidden
    int cur_kind;        // 0 city, 1 realm button, 2 moon, 3 mars
    char info[4][48];    // world info panel lines
    uint8_t info_color[4];
} bev_view_t;

typedef enum { BEV_CMD_NONE = 0, BEV_CMD_SAVE, BEV_CMD_NEW, BEV_CMD_SLEEP, BEV_CMD_QUIT /* Esc on the map */, BEV_CMD_LEAVE } bev_cmd_t;

typedef enum { BEV_SFX_NONE = 0, BEV_SFX_MOVE, BEV_SFX_OK, BEV_SFX_BACK, BEV_SFX_DENY, BEV_SFX_EVENT,
               BEV_SFX_SPACE, BEV_SFX_WAR, BEV_SFX_FANFARE, BEV_SFX_LAUNCH, BEV_SFX_NEWYEAR } bev_sfx_t;

// best runs, kept with the settings (not with the world)
#define BEV_NRUNS 5
#define BEV_ARMED_DEAL 1000
typedef struct {
    uint32_t score;
    uint16_t year;
    uint8_t era;
    uint8_t won;         // bit n - 1: be_end_t n was reached; 0: the realm fell
} bev_run_t;

typedef struct {
    bev_screen_t scr[BEV_DEPTH];
    int16_t arg[BEV_DEPTH];
    int16_t sel[BEV_DEPTH];
    int depth;           // index of the top screen
    // settings mirrored here so the views can show and change them
    int speed;           // 0 paused, 1..3
    int last_speed;      // what Space resumes
    int bright, volume;
    int autosleep;       // 0 off, 1 after a minute, 2 after five
    bool has_backlight;  // the app may change the screen brightness
    // outputs for the app after a key
    bev_cmd_t cmd;
    bev_sfx_t sfx;
    char toast[48];
    bool settings_changed;
    bool help_open;      // help popup is showing (the clock waits)
    uint8_t new_opt[3];  // New world setup: era, map, rivals
    int16_t armed;       // colony+1 whose evacuation waits for a second Enter; BEV_ARMED_DEAL + deal
    uint32_t help_seen;  // screens whose help was shown once (saved with the settings)
    bev_run_t runs[BEV_NRUNS];
} bev_nav_t;

void bev_init(bev_nav_t *nav);
const char *bev_help_text(int screen);
int bev_residents(const be_game_t *g, int city, int16_t *out, int max);
void bev_build(bev_nav_t *nav, const be_game_t *g, bev_view_t *v);
typedef enum {
    BEV_KEY_UP = 0, BEV_KEY_DOWN, BEV_KEY_OK, BEV_KEY_LEFT, BEV_KEY_RIGHT, BEV_KEY_BACK, BEV_KEY_TAB,
    BEV_KEY_HELP, BEV_KEY_PAUSE, BEV_KEY_SLEEP, BEV_KEY_MAP, BEV_KEY_REALM,
    BEV_KEY_1, BEV_KEY_2, BEV_KEY_3, BEV_KEY_4,   // speed; on Your realm: the tab
    BEV_KEY_COUNT
} bev_key_t;
void bev_key(bev_nav_t *nav, be_game_t *g, int key);
// put a finished run (won or fallen) into the best-runs list once; true if the list changed
bool bev_check_run(bev_nav_t *nav, be_game_t *g);
// place of a score in the best-runs list, 1 = best, 0 = not in it
int bev_run_rank(const bev_nav_t *nav, uint32_t score);
// world map geometry
#define BEV_TILE 8
#define BEV_ANY_CITY 255   // great works opened from Your realm: the biggest city that has none

#ifdef __cplusplus
}
#endif
