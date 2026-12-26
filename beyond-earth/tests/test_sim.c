// Host tests for the Beyond Earth simulation: long runs, save/load, actions.
#include "be_sim.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>

static int fails = 0;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)

static int stage_year[6], s_seen[BE_D_COUNT], s_ages[BE_AGE_COUNT], s_echo[BE_E_COUNT], s_ends[BE_END_COUNT], s_towns;
static void play(be_game_t *g, uint32_t seed, int years, int strategy)
{
    memset(stage_year, 0, sizeof(stage_year));
    srand(seed);
    const char *msg;
    for (int m = 0; m < years * 12 && !g->game_over; m++) {
        if (g->decision) {                       // one of the answers must always be possible
            int d = g->decision, o = rand() % 2;
            char t[220];
            be_decision_text(g, t, sizeof(t));
            CHECK(strlen(t) > 20 && strlen(t) < 200 && be_decision_option(g, 0)[0] && be_decision_option(g, 1)[0]);
            s_seen[d]++;
            if (d == BE_D_AGE) s_ages[g->d_a]++;
            if (d == BE_D_ECHO) s_echo[g->ext.echo[g->d_a].kind]++;
            if (!be_act_decide(g, o, &msg)) CHECK(be_act_decide(g, !o, &msg));
            CHECK(g->decision == BE_D_NONE);
        }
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
            if (rand() % 25 == 0) be_act_deal(g, 1 + rand() % 3, rand() % BE_X_WAR, &msg);
            if (rand() % 200 == 0) be_act_deal(g, 1 + rand() % 3, BE_X_WAR + rand() % (BE_X_DEALS - BE_X_WAR), &msg);
            if (g->ext4.ship < BE_SHIP_PARTS) be_act_ship(g, &msg);
            if (rand() % 60 == 0) be_act_diplo(g, 1 + rand() % 3, strategy == 2 || rand() % 2 ? 0 : (rand() % 2 ? 3 : 4), &msg);
            if (strategy == 1 && rand() % 20 == 0) be_act_attack(g, rand() % BE_CITIES, &msg);
            if (rand() % 90 == 0) { int i = rand() % BE_CITIZENS; int t = be_title_for(g, i); if (t) be_act_appoint(g, i, t, &msg); }
        }
        { char gb[48]; int pct; int st = be_goal(g, gb, sizeof(gb), &pct); if (st < 6 && !stage_year[st]) stage_year[st] = g->year; }
        if (g->ext.ended == 1) { s_ends[g->ext2.ending]++; g->ext.ended = 2; }   // the player taps "Keep playing"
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
    CHECK(sizeof(g) < 16000);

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

    // a v4 save (no extension block) still loads, with the extension zeroed
    {
        static uint8_t v4[20000];
        size_t n4 = offsetof(be_game_t, ext) + 4;
        be_init(&g, 43); play(&g, 43, 5, 1);
        be_save(&g, buf, sizeof(buf));
        memcpy(v4, buf, offsetof(be_game_t, ext));
        be_game_t *o = (be_game_t *)v4;
        o->version = 4; o->size = (uint16_t)n4;
        memset(v4 + offsetof(be_game_t, ext), 0, 4);
        uint32_t hsh = 2166136261u;
        for (size_t i = 0; i < n4; i++) { hsh ^= v4[i]; hsh *= 16777619u; }
        memcpy(v4 + offsetof(be_game_t, ext), &hsh, 4);
        memset(&h, 0xAB, sizeof(h));
        CHECK(be_load(&h, v4, n4));
        CHECK(h.version == BE_SAVE_VERSION && h.year == g.year && h.ext.echo[0].kind == 0 && h.ext.ended == 0);
        v4[200] ^= 1;
        CHECK(!be_load(&h, v4, n4));
    }

    // an old decision comes back: refugees taken in return years later
    {
        const char *msg;
        be_init(&g, 44);
        g.decision = BE_D_REFUGEES; g.d_a = 1; g.d_b = 0; g.nation[0].food = 500;
        CHECK(be_act_decide(&g, 0, &msg) && g.ext.echo[0].kind == BE_E_REFUGEE_GOOD);
        CHECK(g.ext.echo[0].due >= g.months + 72 && g.ext.echo[0].due <= g.months + 144);
        g.ext.echo[0].due = (uint16_t)(g.months + 1);
        for (int k = 0; k < 24 && g.decision != BE_D_ECHO; k++) { if (g.decision) g.decision = 0; be_step(&g); }
        CHECK(g.decision == BE_D_ECHO);
        char t[220]; be_decision_text(&g, t, sizeof(t));
        printf("echo: %s [%s / %s]\n", t, be_decision_option(&g, 0), be_decision_option(&g, 1));
        CHECK(strstr(t, "refugees") != NULL);
        int32_t gold = g.nation[0].gold;
        CHECK(be_act_decide(&g, 1, &msg) && g.nation[0].gold == gold + 90 && g.ext.echo[0].kind == 0 && g.decision == 0);
    }

    // wars: shown odds match real battles and are never near-certain
    {
        const char *msg;
        int maxo = 0, trials = 0, wins = 0, pred = 0;
        for (int s = 0; s < 300; s++) {
            be_init(&g, 500 + (uint32_t)s);
            g.nation[0].army = 200 + s * 40; g.nation[0].gold = 10000;
            int ci = -1;
            for (int i = 0; i < BE_CITIES; i++) if (g.city[i].used && g.city[i].owner == 1 && g.city[i].site == BE_SITE_EARTH) { ci = i; break; }
            if (ci < 0) continue;
            g.nation[0].war |= 2; g.nation[1].war |= 1;
            int o = be_attack_odds(&g, ci);
            if (o > maxo) maxo = o;
            for (int r = 0; r < 20; r++) {
                be_game_t t = g; t.rng = (uint32_t)(s * 977 + r * 13 + 1);
                be_act_attack(&t, ci, &msg);
                wins += t.city[ci].owner == 0; pred += o; trials++;
            }
        }
        printf("war: best shown odds %d%%, predicted %d%% vs won %d%% over %d attacks\n", maxo, pred / trials, wins * 100 / trials, trials);
        CHECK(maxo <= 90);
        CHECK(abs(pred / trials - wins * 100 / trials) <= 6);
    }

    // log newest-first
    const be_log_t *l0 = be_log_get(&g, 0);
    CHECK(l0 != NULL && l0->text[0]);

    // a v5 save (no ext2 block) still loads; ext is kept, ext2 starts empty with tales ahead
    {
        static uint8_t v5[20000];
        size_t n5 = offsetof(be_game_t, ext2) + 4;
        be_init(&g, 45); play(&g, 45, 5, 1);
        g.ext.attacks = 3;
        be_save(&g, buf, sizeof(buf));
        memcpy(v5, buf, offsetof(be_game_t, ext2));
        be_game_t *o = (be_game_t *)v5;
        o->version = 5; o->size = (uint16_t)n5;
        memset(v5 + offsetof(be_game_t, ext2), 0, 4);
        uint32_t hsh = 2166136261u;
        for (size_t i = 0; i < n5; i++) { hsh ^= v5[i]; hsh *= 16777619u; }
        memcpy(v5 + offsetof(be_game_t, ext2), &hsh, 4);
        memset(&h, 0xAB, sizeof(h));
        CHECK(n5 == 7656);
        CHECK(be_load(&h, v5, n5));
        CHECK(h.version == BE_SAVE_VERSION && h.size == sizeof(h) && h.year == g.year && h.ext.attacks == 3);
        CHECK(h.ext2.work[0] == 0 && h.ext2.tale_n == 0 && h.ext2.tale_due > h.months);
        CHECK(h.ext4.tales[0] != h.ext4.tales[1] && h.ext4.age_due > h.months);
        v5[300] ^= 1;
        CHECK(!be_load(&h, v5, n5));
    }

    // tale texts: one city name at most, no other format codes
    for (int e = 0; e < BE_ERA_COUNT; e++)
        for (int t = 0; t < BE_TALES; t++) {
            const be_tale_t *T = be_tale(e, t);
            const be_tale_ch_t *chs[7] = { &T->ch1, &T->ch2[0], &T->ch2[1], &T->ch3[0], &T->ch3[1], &T->ch3[2], &T->ch3[3] };
            for (int k = 0; k < 7; k++) {
                const char *x = chs[k]->text, *q = strchr(x, '%');
                CHECK(x && strlen(x) > 20 && strlen(x) < 120);
                if (q) { CHECK(q[1] == 's'); CHECK(!strchr(q + 1, '%')); }
                for (int o2 = 0; o2 < 2; o2++) { CHECK(!strchr(chs[k]->opt[o2], '%')); CHECK(strlen(chs[k]->opt[o2]) < 34); }
            }
        }

    // great works: start one, it finishes after 30 months of work and counts as ours
    {
        const char *msg;
        be_init(&g, 46);
        int ci = -1;
        for (int i = 0; i < BE_CITIES; i++) if (g.city[i].used && g.city[i].owner == 0 && g.city[i].site == BE_SITE_EARTH) { ci = i; break; }
        CHECK(!be_act_wonder(&g, ci, BE_W_LIBRARY, &msg));          // no Education yet
        g.techs |= 1u << BE_T_EDUCATION;
        CHECK(be_act_wonder(&g, ci, BE_W_LIBRARY, &msg));
        CHECK(!be_act_wonder(&g, ci, BE_W_GARDENS, &msg));          // one at a time
        for (int m = 0; m < 40 && !be_has_wonder(&g, 0, BE_W_LIBRARY); m++) {
            g.nation[0].gold = 5000; g.nation[0].metal = 5000; g.decision = 0;
            be_step(&g);
        }
        CHECK(be_has_wonder(&g, 0, BE_W_LIBRARY) && be_city_wonder(&g, ci) == BE_W_LIBRARY && be_has_ach(&g, 25));
        CHECK(!be_act_wonder(&g, ci, BE_W_LIBRARY, &msg));          // only once in the world
        g.techs |= 1u << BE_T_IRRIGATION;
        int c2 = -1;
        for (int i = 0; i < BE_CITIES; i++) if (i != ci && g.city[i].used && g.city[i].owner == 0 && g.city[i].site == BE_SITE_EARTH) { c2 = i; break; }
        CHECK(be_act_wonder(&g, c2, BE_W_GARDENS, &msg));
        g.nation[0].gold = 5000;
        for (int k = 0; k < 6; k++) be_act_rush_wonder(&g, &msg);
        CHECK(be_has_wonder(&g, 0, BE_W_GARDENS));
    }

    // a science goal steers research toward it
    {
        const char *msg;
        be_init(&g, 47);
        CHECK(be_act_goal(&g, BE_T_FUSION, &msg));
        CHECK(g.research >= 0 && be_goal_steps(&g, BE_T_FUSION) >= 1);
        int guard = 0;
        while (!be_has_tech(&g, BE_T_FUSION) && guard++ < 40) { g.nation[0].science = 100000; g.decision = 0; be_step(&g); }
        CHECK(be_has_tech(&g, BE_T_FUSION) && g.ext2.research_goal == 0);
        CHECK(!be_act_goal(&g, BE_T_FUSION, &msg));
    }

    // tales: four per world, three chapters each, with the city's name in the text
    for (int e = 0; e < BE_ERA_COUNT; e++) {
        const char *msg;
        char tb[256];
        int chapters = 0, guard = 0;
        for (uint32_t seed = 48 + (uint32_t)e;; seed += 10) {      // a world that does not fall on its own
        be_init_world(&g, seed, e, 0, 0);
        chapters = 0; guard = 0;
        while (g.ext2.tale_n < BE_TALES_PER_WORLD && guard++ < 12 * 300) {
            if (g.decision == BE_D_TALE) {
                be_decision_text(&g, tb, sizeof(tb));
                const char *city = g.city[g.ext2.tale_city].name;
                CHECK(strlen(tb) > 20);
                (void)city;
                g.nation[0].gold = 1000; g.nation[0].metal = 1000; g.nation[0].food = 1000;
                CHECK(be_act_decide(&g, chapters & 1, &msg));
                chapters++;
            } else if (g.decision) { be_act_decide(&g, 1, &msg); g.decision = 0; }
            if (g.ext.ended == 1) g.ext.ended = 2;
            be_step(&g);
            if (g.game_over) break;
        }
        if (!g.game_over || seed > 400) break;
        }
        if (chapters != 3 * BE_TALES_PER_WORLD) printf("era %d chapters %d tale_n %d months %u over %d\n", e, chapters, g.ext2.tale_n, (unsigned)g.months, g.game_over);
        CHECK(chapters == 3 * BE_TALES_PER_WORLD && g.ext2.tale_n == BE_TALES_PER_WORLD && be_has_ach(&g, 29));
    }

    // conquest: when every rival has fallen the world is ours, with its own ending and score
    {
        be_init(&g, 49);
        int before = be_final_score(&g);
        for (int i = 0; i < BE_CITIES; i++) if (g.city[i].used) g.city[i].owner = 0;
        for (int n = 1; n < BE_NATIONS; n++) g.nation[n].alive = 0;
        g.decision = 0;
        be_step(&g);
        CHECK(g.ext.ended == 1 && g.ext2.ending == 2 && (g.ext2.won & 2) && be_has_ach(&g, 28));
        CHECK(be_final_score(&g) >= before + 800);
        g.ext.ended = 2;
        be_step(&g);
        CHECK(g.ext.ended == 2 && g.months > 0);       // play on
    }

    // history keeps the whole story, however long
    be_init(&g, 9);
    play(&g, 9, 450, 0);
    printf("history: %d samples, one every %d years, from %d to %d\n", g.ext3.hist_n, g.ext3.hist_step, g.ext3.hist_year0, g.year);
    CHECK(g.game_over || (g.ext3.hist_n > 49 && g.ext3.hist_year0 + (g.ext3.hist_n - 1) * g.ext3.hist_step <= g.year && g.ext3.hist_year0 + g.ext3.hist_n * g.ext3.hist_step >= g.year));

    // worlds saved by the versions already on people's devices still open, with everything in them
    for (int old = 0; old < 2; old++) {
        char path[300];
        snprintf(path, sizeof(path), "%s/world-0.%d.0.sav", TEST_DATA, old ? 6 : 5);
        FILE *f = fopen(path, "rb");
        CHECK(f != NULL);
        if (!f) continue;
        size_t len = fread(buf, 1, sizeof(buf), f);
        fclose(f);
        memset(&h, 0xAB, sizeof(h));
        CHECK(be_load(&h, buf, len));
        CHECK(h.version == BE_SAVE_VERSION && h.size == sizeof(h) && h.year == (old ? 955 : 880) && h.city[0].used && h.ext2.tale_n == 0 && h.ext2.tale_due > h.months && h.ext4.tales[0] != h.ext4.tales[1] && h.ext4.age_due > h.months);
        int works = 0;
        for (int w = 0; w < BE_W_COUNT; w++) works += be_has_wonder(&h, 0, w);
        CHECK(works == (old ? 4 : 0));
        if (old) CHECK(h.ext3.hist_n == 63 && h.ext3.hist_step == 2 && h.ext3.hist_year0 == 831 && be_hist(&h, BE_H_PEOPLE, 0, 62) > 0);
        size_t n2 = be_save(&h, buf, sizeof(buf));                       // and are written back in the new form
        CHECK(n2 == sizeof(h) && be_load(&g, buf, n2) && g.year == h.year);
        play(&g, 3, 40, 1);
        CHECK(g.months > h.months);
        buf[600] ^= 1;
        CHECK(!be_load(&g, buf, n2));
    }

    // no two living cities or families share a name
    int twins = 0;
    for (uint32_t seed = 1; seed <= 200; seed++) {
        be_init(&g, seed);
        for (int i = 0; i < BE_CITIES; i++) for (int j = 0; j < i; j++) twins += g.city[i].used && g.city[j].used && !strcmp(g.city[i].name, g.city[j].name);
        for (int i = 0; i < BE_FAMILIES; i++) for (int j = 0; j < i; j++) twins += g.fam[i].used && g.fam[j].used && !strcmp(g.fam[i].name, g.fam[j].name);
    }
    CHECK(twins == 0);

    // ages come and go, change the coast, and never drown a city
    {
        int coast = 0;
        for (uint32_t s = 1; s <= 24; s++) {
            be_init_world(&g, s * 31, (int)(s % 4), (int)(s / 4 % 4), 0);
            int land[BE_MAP_H][BE_MAP_W];
            for (int y = 0; y < BE_MAP_H; y++) for (int x = 0; x < BE_MAP_W; x++) land[y][x] = be_terrain(&g, x, y) >= BE_TER_PLAIN;
            play(&g, s, 260, 2);
            for (int y = 0; y < BE_MAP_H; y++) for (int x = 0; x < BE_MAP_W; x++) coast += land[y][x] != (be_terrain(&g, x, y) >= BE_TER_PLAIN);
            int towns = 0;
            for (int i = 0; i < BE_CITIES; i++) if (g.city[i].used && g.city[i].site == BE_SITE_EARTH) { towns++; CHECK(be_terrain(&g, g.city[i].x, g.city[i].y) >= BE_TER_PLAIN); }
            if (towns > 14) s_towns++;
            if (!g.game_over) CHECK(g.ext4.age_n >= 4 || g.ext4.exile);
        }
        CHECK(coast > 50 && s_towns > 3);
        printf("coast tiles changed %d, worlds with new towns %d of 24\n", coast, s_towns);
    }

    // rivals: what we ask for arrives, a refusal costs nothing, and each deal explains itself
    {
        const char *msg;
        be_deal_info_t d;
        be_init(&g, 50);
        be_nation_t *T = &g.nation[1], *P = &g.nation[0];
        for (int rel = -80; rel <= 80; rel += 40) for (int w = 0; w < 2; w++) for (int x = 0; x < BE_X_DEALS; x++) {
            T->rel[0] = (int8_t)rel; T->war = (uint8_t)w; P->war = (uint8_t)(w << 1);
            be_deal_info(&g, 1, x, &d);
            CHECK(d.name[0] && (!d.here || d.hint[0]) && (d.here || !d.can));
            be_game_t t = g;
            if (!d.can) { CHECK(!be_act_deal(&t, 1, x, &msg) && msg[0] && !memcmp(&t, &g, sizeof(t))); }
        }
        T->war = P->war = 0;
        T->rel[0] = 50; T->gold = 5000; P->gold = 1000; P->food = 1000;
        be_deal_info(&g, 1, BE_X_GOLD, &d); CHECK(d.can);
        CHECK(be_act_deal(&g, 1, BE_X_GOLD, &msg) && P->gold == 1000 + 210 && T->gold == 5000 - 210 && T->rel[0] == 35);
        CHECK(!be_act_deal(&g, 1, BE_X_FOOD, &msg));                // too soon
        for (int i = 0; i < 18; i++) { g.decision = 0; be_step(&g); }
        T->rel[0] = 50; T->war = P->war = 0; T->gold = 5000;
        CHECK(be_act_deal(&g, 1, BE_X_FOOD, &msg));
        int32_t had = P->gold;
        CHECK(be_act_deal(&g, 1, BE_X_LOAN, &msg) && P->gold == had + 300 && g.ext4.debt[1] == 360);
        g.ext4.debt_due[1] = (uint16_t)(g.months + 1);
        for (int i = 0; i < 6 && g.decision != BE_D_LOAN_DUE; i++) { g.decision = 0; g.ext4.age_due = 60000; be_step(&g); }
        CHECK(g.decision == BE_D_LOAN_DUE && strstr(be_decision_option(&g, 0), "360"));
        P->gold = 10; CHECK(!be_act_decide(&g, 0, &msg) && g.decision);
        P->gold = 400; CHECK(be_act_decide(&g, 0, &msg) && P->gold == 40 && !g.ext4.debt[1]);
        // obeying, and the ending that comes with it
        P->army = 100000;
        for (int n = 1; n < BE_NATIONS; n++) CHECK(be_act_deal(&g, n, BE_X_VASSAL, &msg) && be_is_vassal(&g, n));
        for (int i = 0; i < 12 * 7 && g.ext.ended != 1; i++) { P->army = 100000; P->gold = 1000; g.decision = 0; be_step(&g); }
        CHECK(g.ext.ended == 1 && g.ext2.ending == BE_END_CROWNS && be_end_done(&g, BE_END_CROWNS));
        g.ext.ended = 2; g.decision = 0;
        CHECK(be_act_deal(&g, 1, BE_X_WAR, &msg)); CHECK(!be_is_vassal(&g, 1) && be_is_vassal(&g, 2));
    }
    // the great union, the shining realm, the golden roads and the star ship
    {
        const char *msg;
        be_init(&g, 51);
        for (int i = 0; i < 12 * 12 && g.ext.ended != 1; i++) {
            for (int n = 1; n < BE_NATIONS; n++) { g.nation[n].rel[0] = 80; g.nation[0].war = 0; g.nation[n].war = 0; g.nation[n].ally |= 1; g.nation[0].ally |= (uint8_t)(1u << n); }
            g.decision = 0; be_step(&g);
        }
        CHECK(g.ext.ended == 1 && g.ext2.ending == BE_END_UNION);
        g.ext.ended = 2;
        for (int w = 0; w < BE_WONDERS_WIN; w++) g.ext2.wonder_city[w] = 1;
        g.city[0].owner = 0; g.decision = 0; be_step(&g);
        CHECK(g.ext.ended == 1 && g.ext2.ending == BE_END_WONDERS);
        g.ext.ended = 2; g.ext4.trade = BE_TRADE_WIN; g.decision = 0; be_step(&g);
        CHECK(g.ext.ended == 1 && g.ext2.ending == BE_END_MERCHANT && be_has_ach(&g, 31));
        g.ext.ended = 2;
        CHECK(!be_act_ship(&g, &msg));
        g.achievements |= BE_ACH_ALL_TECH | BE_ACH_INDEPENDENT;
        g.nation[0].gold = g.nation[0].metal = g.nation[0].fuel = 9999; g.nation[0].science = 20000;
        for (int i = 0; i < BE_SHIP_PARTS; i++) CHECK(be_act_ship(&g, &msg));
        CHECK(g.ext.ended == 1 && g.ext2.ending == BE_END_STARS && be_has_ach(&g, 30) && !be_act_ship(&g, &msg));
        int once = be_final_score(&g); g.ext2.won = 0; CHECK(be_final_score(&g) < once - 3000);
        char t[200], n2[24];
        for (int e = 1; e < BE_END_COUNT; e++) for (int era = 0; era < BE_ERA_COUNT; era++) {
            g.era = (uint8_t)era;
            CHECK(be_end_name(era, e)[0] && be_end_how(e)[0] && strlen(be_end_text(&g, e, t, sizeof(t))) > 40 && be_end_progress(&g, e, n2, sizeof(n2)) >= 0);
        }
    }
    // the last two chapters of the story
    for (int e = 0; e < BE_ERA_COUNT; e++) for (int f = 0; f < 32; f++) for (int c = 4; c < BE_CHAPTERS; c++) {
        const be_tale_ch_t *x = be_plot_end(e, c, f);
        CHECK(x && strlen(x->text) > 20 && strlen(x->text) < 120 && !strchr(x->text, '%') && strlen(x->opt[0]) < 34 && strlen(x->opt[1]) < 34);
    }
    printf("questions asked:"); for (int i = 1; i < BE_D_COUNT; i++) { printf(" %d:%d", i, s_seen[i]); if (i != BE_D_TAX_REVOLT && i != BE_D_WORKS && i != BE_D_FREEDOM) CHECK(s_seen[i] > 0); }
    printf("\nages:"); for (int i = 1; i < BE_AGE_COUNT; i++) { printf(" %d", s_ages[i]); CHECK(s_ages[i] > 0); }
    printf("\nechoes:"); for (int i = 1; i < BE_E_COUNT; i++) printf(" %d", s_echo[i]);
    printf("\nendings:"); for (int i = 1; i < BE_END_COUNT; i++) printf(" %d", s_ends[i]);
    printf(fails ? "\n%d FAILURES\n" : "\nsim tests passed\n", fails);
    return fails ? 1 : 0;
}
