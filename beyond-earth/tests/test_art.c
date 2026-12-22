// Host test for the pixel scenes: draw every town and the map over many frames and seasons
// (runs under ASan/UBSan, so any out-of-bounds drawing fails the test).
#include "be_art.h"
#include "be_view.h"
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
