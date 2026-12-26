// Host test for the pixel scenes: draw every town and the map over many frames and seasons
// (runs under ASan/UBSan, so any out-of-bounds drawing fails the test).
#include "be_art.h"
#include "be_view.h"
#include "be_picture.h"
#include <stdio.h>
#include <string.h>
int main(void)
{
    static be_game_t g;
    static uint16_t buf[ART_W * ART_H];
    const char *m;
    int drawn = 0;
    static uint16_t title[TITLE_W * TITLE_H];
    for (uint32_t ms = 0; ms < 30000; ms += 1700, drawn++) art_title(title, ms);
    static uint16_t pic[ART_PIC_MAX_W * ART_PIC_MAX_H];
    static uint8_t sign[16 * 16];
    for (int e = 0; e < BE_ERA_COUNT; e++) {                       // paintings in the sizes the screens use, rulers, signs
        for (int p = 1; p < ART_PIC_COUNT; p++) {
            memset(pic, 0, sizeof(pic)); art_picture(pic, 124, 124, 104, p, e);
            int same = 0; for (int i = 1; i < 124 * 104; i++) same += pic[i] == pic[0];
            if (same > 124 * 104 * 9 / 10) { printf("picture %d is empty\n", p); return 1; }
            art_picture(pic, ART_PIC_MAX_W, ART_PIC_MAX_W, ART_PIC_MAX_H, p, e);
        }
        be_init_world(&g, 70u + (uint32_t)e, e, 0, 0);
        for (int k = 0; k < 24; k++) { g.nation[1 + k % 3].leader_age = (uint8_t)(20 + k * 3); g.nation[1 + k % 3].leader[0] = (char)('A' + k); art_ruler(pic, k & 1 ? 80 : 92, &g, 1 + k % 3); }
    }
    for (int a = 1; a < BE_AGE_COUNT; a++) art_age_sign(sign, 16, a);
    for (int i = 1; i < ART_I_COUNT; i++) art_icon(sign, 14, i);
    for (uint32_t seed = 1; seed <= 8; seed++) {
        be_init_world(&g, seed * 101, (int)(seed % BE_ERA_COUNT), (int)(seed / 2 % BE_MAPK_COUNT), 0);   // every era and map
        for (int month = 0; month < 12 * 60; month++) {
            if (g.decision) be_act_decide(&g, 0, &m), g.decision = 0;
            if (g.research < 0) for (int t = 0; t < BE_T_COUNT; t++) if (be_tech_available(&g, t)) { be_act_research(&g, t, &m); break; }
            be_act_build(&g, month % BE_CITIES, month % BE_B_COUNT, &m);
            be_act_build_rocket(&g, &m);
            be_act_launch(&g, BE_M_MOON_CREW, &m);
            be_act_launch(&g, BE_M_MARS_CREW, &m);
            be_act_wonder(&g, month % BE_CITIES, month % BE_W_COUNT, &m);
            be_act_rush_wonder(&g, &m);
            be_step(&g);
            if (month % 11) continue;
            g.ext4.age = (uint8_t)(month / 11 % BE_AGE_COUNT); if (g.ext4.age) g.ext4.age_left = 5;
            uint32_t ms = (uint32_t)month * 7919u;
            if (month % 33 == 0) { g.celebrate = 2; g.launch_fx = 2; }
            if (month % 55 == 0) g.rockets = (uint8_t)(g.rockets ? g.rockets : 1);   // exercise fireworks and launches
            art_world(buf, &g, month % BE_CITIES, month % 4, ms);
            for (int k = 0; k < BE_H_COUNT; k++) { static uint16_t cb[308 * 100]; if (art_chart(cb, 308, 100, &g, k) < 4) return 1; }
            { static uint16_t sb[STAT_W * STAT_H]; art_stats(sb, &g); }
            for (int c = 0; c < BE_CITIES; c++) {
                if (!g.city[c].used) continue;
                int16_t res[BE_CITIZENS];
                int n = bev_residents(&g, c, res, BE_CITIZENS);
                art_town(buf, &g, c, n ? res[month % n] : -1, ms, month * 37 % (ART_TOWN_W - 156));
                if (n) { static uint16_t face[ART_FACE * ART_FACE]; art_face(face, &g, res[month % n], ms); }
                drawn++;
            }
        }
    }
    printf("art tests passed (%d scenes drawn)\n", drawn);
    return 0;
}
