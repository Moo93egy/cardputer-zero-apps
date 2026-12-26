// Beyond Earth - painted pictures: a scene for every question and ending, the faces of the rulers, small icons. MIT licence.
// Nothing moves in them, so draw one when it appears and keep it.
#pragma once
#include "be_sim.h"

#ifdef __cplusplus
extern "C" {
#endif

#define ART_PIC_MAX_W 160
#define ART_PIC_MAX_H 152

typedef enum {
    ART_PIC_NONE = 0, ART_PIC_DROUGHT, ART_PIC_WALKERS, ART_PIC_GEARS, ART_PIC_SWORDS, ART_PIC_STORM, ART_PIC_DOVE, ART_PIC_BOOK, ART_PIC_RINGS,
    ART_PIC_COMET, ART_PIC_SPY, ART_PIC_FIREWORKS, ART_PIC_MINE, ART_PIC_FLIGHT, ART_PIC_RAID, ART_PIC_SHIP, ART_PIC_GOLD, ART_PIC_MASK,
    ART_PIC_CROWD, ART_PIC_CRANE, ART_PIC_WINTER, ART_PIC_FEVER, ART_PIC_FLOOD, ART_PIC_DRUM, ART_PIC_CARAVAN, ART_PIC_TENT, ART_PIC_FIRE,
    ART_PIC_BEAST, ART_PIC_CROWN, ART_PIC_BALLOT, ART_PIC_CRADLE, ART_PIC_SUNRISE, ART_PIC_RUIN, ART_PIC_LETTER, ART_PIC_DOME, ART_PIC_TREE,
    ART_PIC_TOWER, ART_PIC_COUNT
} art_pic_t;
typedef enum {
    ART_I_NONE = 0, ART_I_COIN, ART_I_GIFT, ART_I_SCROLL, ART_I_SWORDS, ART_I_ROCKET, ART_I_BOOK, ART_I_TEMPLE, ART_I_CUP, ART_I_CHART, ART_I_HOUSE,
    ART_I_PERSON, ART_I_STAR, ART_I_SCALES, ART_I_SPEED, ART_I_GEAR, ART_I_LIST, ART_I_COUNT
} art_icon_t;

// RGB565, w x h (at most ART_PIC_MAX_W x ART_PIC_MAX_H), rows `stride` pixels apart
void art_picture(uint16_t *out, int stride, int w, int h, int pic, int era);
void art_ruler(uint16_t *out, int size, const be_game_t *g, int nation);   // size wide, size * 9 / 8 high
int art_picture_decision(const be_game_t *g);                              // the picture for the open question
int art_picture_ending(int era, int ending);                               // be_end_t, 0 = the realm fell
void art_age_sign(uint8_t *out, int size, int age);                        // coverage 0..255, size x size
void art_icon(uint8_t *out, int size, int icon);

#ifdef __cplusplus
}
#endif
