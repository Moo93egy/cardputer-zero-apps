// Beyond Earth - LVGL renderer for the screen model in be_view.h, for the 320x170 Cardputer Zero screen.
#pragma once
#include "be_view.h"

#ifdef __cplusplus
extern "C" {
#endif

void be_ui_create(void);
void be_ui_render(const be_game_t *g, const bev_view_t *v, int speed);
void be_ui_animate(const be_game_t *g, const bev_view_t *v);   // the next frame of a map or town
void be_ui_toast(const char *msg);
void be_ui_tick(void);                       // hides old toasts
void be_ui_show_report(const char *text);
void be_ui_hide_report(void);
bool be_ui_report_open(void);
void be_ui_splash(void);
void be_ui_splash_frame(uint32_t ms);   // moves the title picture on
void be_ui_blank(bool on);                   // a black screen while the game sleeps

#ifdef __cplusplus
}
#endif
