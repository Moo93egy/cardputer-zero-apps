// Host tests for the Beyond Earth simulation: long runs, save/load, actions.
#include "be_sim.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int stage_year[6];
static void play(be_game_t *g, uint32_t seed, int years, int strategy)
{
    memset(stage_year, 0, sizeof(stage_year));
    srand(seed);
    const char *msg;
    for (int m = 0; m < years * 12 && !g->game_over; m++) {
        if (g->decision) be_act_decide(g, rand() % 2, &msg), g->decision = 0;
        if (strategy) {
            // the v0.3 player: answer events, press the space button, help people, tweak focus now and then
            int c = rand() % BE_CITIES;
            if (rand() % 120 == 0 && g->city[c].used && g->city[c].owner == 0) be_act_focus(g, c, &msg);
            char l[40], h[96];
            if (be_space_next(g, l, sizeof(l), h, sizeof(h))) be_act_space(g, &msg);
            if (rand() % 40 == 0) be_act_help(g, rand() % BE_CITIZENS, &msg);
            if (rand() % 30 == 0) be_act_person(g, rand() % BE_CITIZENS, rand() % BE_P_COUNT, &msg);
            { int ci = rand() % BE_CITIES; int o = be_attack_odds(g, ci); CHECK(o >= 0 && o <= 99); }
            if (rand() % 50 == 0) { int ci = rand() % BE_CITIES, k = rand() % (BE_C_COUNT - 1); be_act_colony(g, ci, k, &msg); }  // never evacuate
            for (int i = 0; i < BE_CITIZENS; i++) if (g->cit[i].used) CHECK(g->city[g->cit[i].city].used);
            if (rand() % 60 == 0) be_act_care(g, rand() % BE_CITIZENS, 4, &msg);
            if (rand() % 60 == 0) be_act_diplo(g, 1 + rand() % 3, strategy == 2 || rand() % 2 ? 0 : (rand() % 2 ? 3 : 4), &msg);
            if (strategy == 1 && rand() % 20 == 0) be_act_attack(g, rand() % BE_CITIES, &msg);
            if (rand() % 90 == 0) { int i = rand() % BE_CITIZENS; int t = be_title_for(g, i); if (t) be_act_appoint(g, i, t, &msg); }
        }
        { char gb[48]; int pct; int st = be_goal(g, gb, sizeof(gb), &pct); if (st < 6 && !stage_year[st]) stage_year[st] = g->year; }
        be_step(g);
        for (int i = 0; i < BE_CITIES; i++) if (g->city[i].used) {
            CHECK(g->city[i].pop >= 0);
            CHECK(g->city[i].owner < BE_NATIONS);
        }
        for (int i = 0; i < BE_CITIZENS; i++) if (g->cit[i].used) {
            CHECK(g->cit[i].city < BE_CITIES && g->city[g->cit[i].city].used);
            CHECK(g->cit[i].family < BE_FAMILIES);
        }
    }
}

int main(void)
{
    static be_game_t g, h;
    printf("sizeof(be_game_t) = %u\n", (unsigned)sizeof(g));
    CHECK(sizeof(g) < 24000);

    be_init(&g, 1234);
    int land = 0, placed = 0;
    for (int y = 0; y < BE_MAP_H; y++) for (int x = 0; x < BE_MAP_W; x++) land += be_terrain(&g, x, y) >= BE_TER_PLAIN;
    for (int i = 0; i < 14; i++) placed += be_terrain(&g, g.city[i].x, g.city[i].y) >= BE_TER_PLAIN;
    printf("land tiles %d, cities on land %d/14\n", land, placed);
    CHECK(placed == 14);
    int fams = 0, cits = 0;
    for (int i = 0; i < BE_FAMILIES; i++) fams += g.fam[i].used;
    for (int i = 0; i < BE_CITIZENS; i++) cits += g.cit[i].used;
    printf("families %d citizens %d\n", fams, cits);
    CHECK(fams >= 28 && cits >= 40);

    // every era, map and rival style plays without breaking
    for (int e = 0; e < BE_ERA_COUNT; e++)
        for (int k = 0; k < BE_MAPK_COUNT; k++) {
            be_init_world(&g, 77u + (uint32_t)(e * 7 + k), e, k, (e + k) % BE_RIV_COUNT);
            int land = 0;
            for (int i = 0; i < 14; i++) land += be_terrain(&g, g.city[i].x, g.city[i].y) >= BE_TER_PLAIN;
            CHECK(land == 14);
            play(&g, 77u + (uint32_t)e, 100, 2);
            printf("%-14s %-11s %-9s: year %u pop %d plot %d ach %d stages %d %d %d %d %d\n", be_era_name(e), be_map_kind_name(k),
                   be_rival_kind_name((e + k) % BE_RIV_COUNT), g.year, (int)be_nation_pop(&g, 0), g.plot_step, be_ach_total(&g),
                   stage_year[1], stage_year[2], stage_year[3], stage_year[4], stage_year[5]);
        }
    // passive run and active run over several seeds
    for (uint32_t s = 1; s <= 6; s++) {
        for (int strat = 0; strat < 3; strat++) {
            be_init(&g, s * 7919);
            play(&g, s, 150, strat);
            int ach = g.achievements;
            printf("seed %u strat %d: year %u pop %d techs %d ach 0x%02x colonies moon=%d mars=%d score %d log %u over %d\n",
                   (unsigned)s, strat, g.year, (int)be_nation_pop(&g, 0), __builtin_popcount(g.techs), ach,
                   g.moon_city ? g.city[g.moon_city-1].pop : -1, g.mars_city ? g.city[g.mars_city-1].pop : -1,
                   be_score(&g), g.log_total, g.game_over);
            if (g.mars_city) printf("   mars selfsuff %d o2 %d food %d power %d hab %d ox %d gh %d ice %d sol %d\n", g.city[g.mars_city-1].selfsuff, g.city[g.mars_city-1].o2, g.city[g.mars_city-1].cfood, g.city[g.mars_city-1].power, g.city[g.mars_city-1].lvl[BE_B_HABITAT], g.city[g.mars_city-1].lvl[BE_B_OXYGEN], g.city[g.mars_city-1].lvl[BE_B_GREENHOUSE], g.city[g.mars_city-1].lvl[BE_B_ICE], g.city[g.mars_city-1].lvl[BE_B_SOLAR]);
            printf("   achievements %d/%d\n", be_ach_total(&g), BE_ACH_COUNT);
            printf("   goal stages reached in years: %d %d %d %d %d %d\n", stage_year[0], stage_year[1], stage_year[2],
                   stage_year[3], stage_year[4], stage_year[5]);
        }
    }

    // save/load round trip
    static uint8_t buf[20000];
    be_init(&g, 42);
    play(&g, 42, 20, 1);
    size_t n = be_save(&g, buf, sizeof(buf));
    CHECK(n == sizeof(g));
    memset(&h, 0, sizeof(h));
    CHECK(be_load(&h, buf, n));
    be_step(&g); be_step(&h);
    CHECK(memcmp(&g.city, &h.city, sizeof(g.city)) == 0);
    buf[100] ^= 1;
    CHECK(!be_load(&h, buf, n));
    CHECK(!be_load(&h, buf, n - 1));

    // great works: start, pay, finish, enjoy; captured with the city
    be_init(&g, 7);
    const char *m2;
    g.techs = 1u << BE_T_IRRIGATION;
    int home = 0;
    CHECK(!be_act_wonder(&g, home, BE_W_LIBRARY, &m2));                 // science missing
    int32_t f0, f1;
    be_city_flows(&g, home, &f0, NULL, NULL, NULL);
    CHECK(be_act_wonder(&g, home, BE_W_GARDENS, &m2) && !be_act_wonder(&g, home, BE_W_GARDENS, &m2));
    g.nation[0].gold = 5000; g.nation[0].metal = 5000;
    int32_t gold = g.nation[0].gold;
    for (int i = 0; i < BE_WORK_MONTHS / 5; i++) CHECK(be_act_rush_wonder(&g, &m2));
    CHECK(!g.work[0] && g.nation[0].gold < gold && be_has_wonder(&g, 0, BE_W_GARDENS) && be_has_ach(&g, 25));
    be_city_flows(&g, home, &f1, NULL, NULL, NULL);
    CHECK(f1 > f0);
    g.city[home].owner = 1;
    CHECK(be_has_wonder(&g, 1, BE_W_GARDENS) && !be_has_wonder(&g, 0, BE_W_GARDENS));
    // a research goal is reached through what it needs
    be_init(&g, 8);
    CHECK(be_goal_steps(&g, BE_T_ROCKETRY) == 4 && be_act_goal(&g, BE_T_ROCKETRY, &m2));
    for (int i = 0; i < 60 && !be_has_tech(&g, BE_T_ROCKETRY); i++) {
        g.decision = 0; g.nation[0].science = 100000;
        CHECK(g.research < 0 || be_goal_steps(&g, BE_T_ROCKETRY) > 0);
        be_step(&g);
    }
    CHECK(__builtin_popcount(g.techs) == 4 && !g.research_goal);
    // history keeps the whole story, however long
    be_init(&g, 9);
    play(&g, 9, 450, 0);
    printf("history: %d samples, one every %d years, from %d to %d\n", g.hist_n, g.hist_step, g.hist_year0, g.year);
    CHECK(g.game_over || (g.hist_n > 49 && g.hist_year0 + (g.hist_n - 1) * g.hist_step <= g.year && g.hist_year0 + g.hist_n * g.hist_step >= g.year));
    int stand = 0;
    for (int w = 0; w < BE_W_COUNT; w++) stand += g.wonder_city[w] != 0;
    printf("rivals alone built %d great works\n", stand);
    CHECK(stand > 0);

    // log newest-first
    const be_log_t *l0 = be_log_get(&g, 0);
    CHECK(l0 != NULL && l0->text[0]);

    printf(fails ? "%d FAILURES\n" : "sim tests passed\n", fails);
    return fails ? 1 : 0;
}
