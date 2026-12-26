// Host tests for screens: walk every screen with random key presses.
#include "be_view.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int fails;
#define CHECK(c) do { if (!(c)) { printf("FAIL %s:%d %s\n", __FILE__, __LINE__, #c); fails++; } } while (0)
int main(void)
{
    static be_game_t g; static bev_nav_t nav; static bev_view_t v;
    be_init(&g, 99); bev_init(&nav);
    int seen[32] = {0};
    srand(7);
    for (int i = 0; i < 200000; i++) {
        int key = rand() % 3 ? rand() % 5 : rand() % BEV_KEY_COUNT;    // mostly arrows and Enter
        if (key == BEV_KEY_OK && rand() % 3 == 0) key = rand() % 2;    // move more than select
        bev_key(&nav, &g, key);
        if (nav.cmd == BEV_CMD_NEW) { be_init(&g, (uint32_t)i); }
        nav.cmd = BEV_CMD_NONE;
        if (i % 7 == 0) be_step(&g);
        if (rand() % 400 == 0) { nav.depth = 0; }
        bev_build(&nav, &g, &v);
        seen[v.screen]++;
        CHECK(v.n_rows <= BEV_ROWS);
        CHECK(v.sel < v.n_rows || v.is_map || v.is_scene);
        CHECK(nav.depth >= 0 && nav.depth < BEV_DEPTH - 1);
        if (v.sel >= 0 && !v.is_map && (!v.is_scene || v.scene_menu)) CHECK(v.rows[v.sel].kind == BEV_ROW_ACTION);
        if (v.scene_menu) CHECK(v.n_rows <= 4);                 // fits under the town scene
        if (!v.is_map && !(v.is_scene && !v.scene_menu) && v.screen != BEV_DECISION && v.screen != BEV_GAMEOVER && v.screen != BEV_ENDING) {
            int back = 0;                                       // every menu can be left with a short press
            for (int r = 0; r < v.n_rows; r++) back |= !strcmp(v.rows[r].text, "Back") || !strncmp(v.rows[r].text, "No,", 3);
            CHECK(back);
        }
        if (fails > 10) break;
    }
    // direct walk: world -> realm -> back; city -> town -> person menu -> back row
    bev_init(&nav); be_init(&g, 5);
    bev_build(&nav, &g, &v); CHECK(v.is_map && v.help[0] && nav.help_open);   // first visit shows help
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_WORLD && !v.help[0]);  // a press closes it
    bev_key(&nav, &g, BEV_KEY_HELP); bev_build(&nav, &g, &v); CHECK(v.help[0]);        // H opens it again
    bev_key(&nav, &g, BEV_KEY_UP);
    nav.help_seen = ~0u;
    bev_build(&nav, &g, &v); CHECK(v.is_map && v.cur_kind == 1);
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_REALM && v.rows[0].act != 0);
    for (int t = 1; t <= 4; t++) {   // OK on the tab row walks the 4 tabs and wraps
        bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_REALM && nav.arg[nav.depth] == (t & 3) && v.sel == 0);
    }
    bev_key(&nav, &g, BEV_KEY_BACK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_WORLD);
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_TOWN && v.focus < 0);
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_build(&nav, &g, &v); CHECK(v.is_scene && v.focus >= 0);
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_PERSON_MENU && v.scene_menu);
    bev_key(&nav, &g, BEV_KEY_UP); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_TOWN);  // UP wraps to Back
    bev_key(&nav, &g, BEV_KEY_UP); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_CITY_MENU);
    bev_key(&nav, &g, BEV_KEY_BACK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_TOWN && v.focus < 0);
    bev_key(&nav, &g, BEV_KEY_UP); bev_build(&nav, &g, &v); CHECK(v.town_back);         // UP from the town = back to map
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_WORLD);
    // keyboard shortcuts
    nav.speed = 3;
    bev_key(&nav, &g, BEV_KEY_PAUSE); CHECK(nav.speed == 0);
    bev_key(&nav, &g, BEV_KEY_PAUSE); CHECK(nav.speed == 3);                      // resumes at the same speed
    bev_key(&nav, &g, BEV_KEY_1); CHECK(nav.speed == 1);
    bev_key(&nav, &g, BEV_KEY_REALM); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_REALM);
    bev_key(&nav, &g, BEV_KEY_3); CHECK(nav.arg[nav.depth] == 2 && nav.speed == 1); // here digits are tabs
    bev_key(&nav, &g, BEV_KEY_RIGHT); CHECK(nav.arg[nav.depth] == 3);
    bev_key(&nav, &g, BEV_KEY_RIGHT); CHECK(nav.arg[nav.depth] == 0);
    bev_key(&nav, &g, BEV_KEY_LEFT); CHECK(nav.arg[nav.depth] == 3);
    bev_key(&nav, &g, BEV_KEY_MAP); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_WORLD);
    nav.cmd = BEV_CMD_NONE; bev_key(&nav, &g, BEV_KEY_BACK); CHECK(nav.cmd == BEV_CMD_QUIT);
    nav.cmd = BEV_CMD_NONE;
    // arrows on the map: every place can be reached, on every kind of map, and Right ends at your realm
    for (int kind = 0; kind < BE_MAPK_COUNT; kind++)
        for (uint32_t seed = 1; seed <= 50; seed++) {
            static be_game_t w; bev_nav_t m;
            be_init_world(&w, seed, 0, kind, 0);
            bev_init(&m); m.help_seen = ~0u;
            bool hit[BE_CITIES + 2] = { true };
            for (int again = 1; again;) {
                again = 0;
                for (int from = 0; from < 15; from++) {
                    if (!hit[from]) continue;
                    for (int k = 0; k < 4; k++) {
                        static const int arrows[4] = { BEV_KEY_UP, BEV_KEY_DOWN, BEV_KEY_LEFT, BEV_KEY_RIGHT };
                        if (from == 0 && k < 2) continue;          // only the arrows that go by position
                        m.sel[0] = (int16_t)from;
                        bev_key(&m, &w, arrows[k]);
                        if (!hit[m.sel[0]]) { hit[m.sel[0]] = true; again = 1; }
                    }
                }
            }
            for (int i = 0; i < 15; i++) CHECK(hit[i]);
            for (int i = 0; i < 20 && m.sel[0]; i++) bev_key(&m, &w, BEV_KEY_RIGHT);
            CHECK(m.sel[0] == 0);
        }
    // help screen and a colony: priority, orders, settlers, evacuation needs two presses
    nav.depth = 1; nav.scr[1] = BEV_HELP; nav.arg[1] = 0; nav.sel[1] = 0;
    bev_build(&nav, &g, &v); seen[v.screen]++; CHECK(v.screen == BEV_HELP);
    int col = -1;
    for (int i = 0; i < BE_CITIES && col < 0; i++) if (!g.city[i].used) col = i;
    CHECK(col >= 0);
    be_city_t *c = &g.city[col];
    memset(c, 0, sizeof(*c));
    c->used = 1; c->site = BE_SITE_MARS; snprintf(c->name, BE_NAME, "Test Base");
    c->lvl[BE_B_HABITAT] = 2; c->lvl[BE_B_OXYGEN] = 1; c->lvl[BE_B_SOLAR] = 1; c->lvl[BE_B_ICE] = 1;
    c->pop = 12; c->o2 = 100; c->water = 60; c->happy = 70; c->health = 80;
    g.mars_city = (uint8_t)(col + 1);
    g.nation[0].gold = 1000; g.nation[0].fuel = 1000; g.nation[0].metal = 1000;
    nav.depth = 1; nav.scr[1] = BEV_CITY_MENU; nav.arg[1] = (int16_t)col; nav.sel[1] = 0;
    bev_build(&nav, &g, &v); CHECK(v.scene_menu && v.n_rows == 4 && !strncmp(v.rows[0].text, "Priority: Air", 13));
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(!strncmp(v.rows[0].text, "Priority: Food", 14));
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_COLONY);
    seen[v.screen]++;
    int o2 = c->o2;
    bev_key(&nav, &g, BEV_KEY_OK); CHECK(c->o2 > o2 && g.nation[0].gold == 970);          // supplies
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK);
    CHECK(c->pop == 15 && be_settlers(&g, col, NULL, NULL) == 1);                     // settler flight brings one we know
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK);
    CHECK(c->used && nav.armed == col + 1);                                           // first OK only arms
    bev_key(&nav, &g, BEV_KEY_OK); CHECK(!c->used && g.mars_city == 0 && nav.depth == 0);   // second OK evacuates
    c->used = 1; c->pop = 15; g.mars_city = (uint8_t)(col + 1);
    for (int i = 0; i < BE_CITIZENS; i++) if (g.cit[i].used && (g.cit[i].flags & BE_CF_SETTLER)) g.cit[i].city = (uint8_t)col;
    nav.depth = 1; nav.scr[1] = BEV_SETTLERS; nav.arg[1] = (int16_t)col; nav.sel[1] = 0;
    bev_build(&nav, &g, &v); seen[v.screen]++; CHECK(v.screen == BEV_SETTLERS && v.n_rows == 2);
    // list screens reached directly
    {
        static const int direct[] = { BEV_ACHIEVEMENTS, BEV_HEROES, BEV_CHRONICLE, BEV_SETTINGS, BEV_RIVAL,
                                      BEV_RESEARCH, BEV_LAWS, BEV_WORKS, BEV_CHART, BEV_FAMILIES, BEV_DEAL, BEV_WAYS };
        for (unsigned k = 0; k < sizeof(direct) / sizeof(direct[0]); k++) {
            nav.depth = 1; nav.scr[1] = (bev_screen_t)direct[k]; nav.arg[1] = direct[k] == BEV_RIVAL || direct[k] == BEV_DEAL ? 1 : 0; nav.sel[1] = 0;
            bev_build(&nav, &g, &v); seen[v.screen]++; CHECK(v.screen == direct[k] && v.n_rows > 0);
        }
    }
    // a new world: cycle the era to dragons, the map to islands, then begin
    be_init(&g, 11); bev_init(&nav); nav.help_seen = ~0u;
    nav.depth = 1; nav.scr[1] = BEV_CONFIRM_NEW; nav.sel[1] = 0;
    bev_build(&nav, &g, &v); seen[v.screen]++; CHECK(!strcmp(v.rows[0].text, "Era: Space Age"));
    bev_key(&nav, &g, BEV_KEY_RIGHT); bev_key(&nav, &g, BEV_KEY_LEFT); bev_build(&nav, &g, &v); CHECK(!strcmp(v.rows[0].text, "Era: Space Age"));
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(!strcmp(v.rows[0].text, "Era: Age of Dragons"));
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(!strcmp(v.rows[1].text, "Map: Archipelago"));
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK); CHECK(nav.cmd == BEV_CMD_NEW);
    be_init_world(&g, 11, nav.new_opt[0], nav.new_opt[1], nav.new_opt[2]);
    CHECK(g.era == BE_ERA_DRAGONS && g.map_kind == BE_MAPK_ISLANDS && g.year == 830);
    // the dragon era speaks its own words everywhere
    nav.cmd = BEV_CMD_NONE; nav.depth = 1; nav.scr[1] = BEV_REALM; nav.arg[1] = 0; nav.sel[1] = 0;
    for (int t = 0; t < 4; t++) {
        nav.arg[1] = (int16_t)t;
        bev_build(&nav, &g, &v);
        for (int r = 0; r < v.n_rows; r++) {
            CHECK(!strstr(v.rows[r].text, "Rocket") && !strstr(v.rows[r].hint, "rocket") && !strstr(v.rows[r].text, "Mars"));
            if (strstr(v.rows[r].text, "Rocket") || strstr(v.rows[r].hint, "rocket")) printf("  era leak: %s | %s\n", v.rows[r].text, v.rows[r].hint);
        }
    }
    { char t[64] = "Launch a rocket to Mars, air for 3 months"; be_era_text(BE_ERA_DRAGONS, t, sizeof(t));
      printf("dragons: %s\n", t); CHECK(!strcmp(t, "Fly a dragon to Skyhold, wards for 3 months")); }
    // a victory: its screen covers everything, the run is listed once, and the world can go on
    for (int kind = 1; kind < BE_END_COUNT; kind++) {
        be_init(&g, 21); bev_init(&nav); nav.help_seen = ~0u;
        for (int k = 0; k < 12; k++) { g.decision = 0; be_step(&g); }
        g.decision = 0; g.ext.ended = 1; g.ext2.ending = (uint8_t)kind; g.ext2.won = (uint8_t)(1u << (kind - 1));
        CHECK(bev_check_run(&nav, &g) && !bev_check_run(&nav, &g) && nav.runs[0].score && nav.runs[0].won == g.ext2.won && !nav.runs[1].score);
        bev_build(&nav, &g, &v); seen[v.screen]++;
        CHECK(v.screen == BEV_ENDING && v.ending == kind && v.n_rows == 3 && v.sel == 0 && strstr(v.info[3], "#1") && v.body[0] && (v.is_map || v.picture));
        uint32_t before = g.months;
        be_step(&g); CHECK(g.months == before);                         // time waits
        bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); seen[v.screen]++;
        CHECK(v.screen == BEV_RUNS && v.n_rows == 2);
        bev_key(&nav, &g, BEV_KEY_BACK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_ENDING);
        bev_key(&nav, &g, BEV_KEY_UP); bev_build(&nav, &g, &v); CHECK(v.sel == 2);   // all three rows can be reached
        bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v);
        CHECK(v.screen == BEV_WORLD && g.ext.ended == 2);
        be_step(&g); CHECK(g.months == before + 1);
        g.decision = 0; g.ext.ended = 1; nav.sel[BEV_DEPTH - 1] = 2;
        bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(v.screen == BEV_CONFIRM_NEW);
    }
    // talks: a drastic step waits for a second Enter, and moving away calls it off
    be_init(&g, 31); bev_init(&nav); nav.help_seen = ~0u;
    nav.depth = 1; nav.scr[1] = BEV_DEAL; nav.arg[1] = (int16_t)(1 | be_deal_group(BE_X_WAR) << 2); nav.sel[1] = 0;
    bev_build(&nav, &g, &v);
    for (int i = 0; i < v.n_rows && v.rows[v.sel].arg != (1 | BE_X_WAR << 2); i++) { bev_key(&nav, &g, BEV_KEY_DOWN); bev_build(&nav, &g, &v); }
    CHECK(v.ruler == 1 && v.rows[v.sel].arg == (1 | BE_X_WAR << 2));
    bev_key(&nav, &g, BEV_KEY_OK); bev_build(&nav, &g, &v); CHECK(!g.nation[0].war && strstr(v.rows[v.sel].hint, "again"));
    bev_key(&nav, &g, BEV_KEY_DOWN); bev_key(&nav, &g, BEV_KEY_UP); bev_key(&nav, &g, BEV_KEY_OK); CHECK(!g.nation[0].war);
    bev_key(&nav, &g, BEV_KEY_OK); CHECK(g.nation[0].war == 2);
    g.nation[1].alive = 0; bev_build(&nav, &g, &v); CHECK(v.screen == BEV_WORLD);       // that people is gone
    // every question has a picture or a face
    be_init(&g, 32); nav.depth = 0;
    for (int d = 1; d < BE_D_COUNT; d++) { g.decision = (uint8_t)d; g.d_a = 1; g.d_b = 0; bev_build(&nav, &g, &v); CHECK(v.screen == BEV_DECISION && v.question && (v.picture || v.ruler) && v.n_rows == 2); }
    // nothing on any screen still talks about the Passport's three buttons, and help fits its popup
    for (int s = 0; s < BEV_SCREEN_COUNT; s++) {
        const char *h = bev_help_text(s);
        CHECK(!strstr(h, "OK") && !strstr(h, "old ") && !strstr(h, "button") && strlen(h) + 20 < sizeof(v.help));
    }
    printf("screens seen:");
    for (int s = 0; s < BEV_SCREEN_COUNT; s++) printf(" %d:%d", s, seen[s]);
    printf("\nyear reached %d\n", g.year);
    for (int s = 0; s < BEV_SCREEN_COUNT; s++) if (s != BEV_GAMEOVER && s != BEV_CONFIRM_NEW) CHECK(seen[s] > 0);
    printf(fails ? "%d FAILURES\n" : "view tests passed\n", fails);
    return fails != 0;
}
