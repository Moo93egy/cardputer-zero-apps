// Beyond Earth - screens and navigation. Original code, MIT licence.
// Cardputer Zero version: same screens and rules as the AI Passport game, with keyboard texts and shortcuts.
#include "be_view.h"
#include "be_art.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

enum {
    A_NONE = 0, A_OPEN, A_BACK, A_FOCUS, A_ATTACK, A_GIFT, A_WAR, A_PEACE, A_HELP, A_FOLLOW, A_TITLE,
    A_SPACE, A_TAB, A_PERSON, A_COLONY, A_DECIDE, A_SPEED, A_BRIGHT, A_VOLUME, A_ASLEEP, A_SAVE, A_NEW_YES, A_SLEEP, A_NEWOPT, A_LEAVE,
    A_STUDY, A_LAW, A_BUILD, A_WORK, A_RUSH, A_CHART, A_RECRUIT, A_PACT, A_ALLY,
    A_KEEP, A_ENDNEW,
};
#define OPEN(scr, param) (((scr) << 8) | ((param) & 0xFF))

/* ------------------------------------------------------------------ */
static bev_row_t *row(bev_view_t *v, int kind, const char *fmt, ...)
{
    if (v->n_rows >= BEV_ROWS) return &v->rows[BEV_ROWS - 1];
    bev_row_t *r = &v->rows[v->n_rows++];
    memset(r, 0, sizeof(*r));
    r->bar = -1;
    r->kind = (uint8_t)kind;
    r->color = kind == BEV_ROW_HEAD ? BEV_C_ACCENT : BEV_C_TEXT;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->text, sizeof(r->text), fmt, ap);
    va_end(ap);
    return r;
}
static bev_row_t *stat(bev_view_t *v, const char *label, const char *fmt, ...)
{
    bev_row_t *r = row(v, BEV_ROW_STAT, "%s", label);
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->value, sizeof(r->value), fmt, ap);
    va_end(ap);
    return r;
}
static bev_row_t *bar(bev_view_t *v, const char *label, int pct, int good)
{
    bev_row_t *r = row(v, BEV_ROW_STAT, "%s", label);
    r->bar = (int8_t)(pct < 0 ? 0 : pct > 100 ? 100 : pct);
    r->vcolor = good ? (pct >= 50 ? BEV_C_GOOD : pct >= 25 ? BEV_C_ACCENT : BEV_C_BAD) : BEV_C_SPACE;
    snprintf(r->value, sizeof(r->value), "%d", pct);
    return r;
}
static bev_row_t *act(bev_view_t *v, int a, int arg, const char *fmt, ...)
{
    bev_row_t *r = row(v, BEV_ROW_ACTION, "%s", "");
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(r->text, sizeof(r->text), fmt, ap);
    va_end(ap);
    r->act = (int16_t)a;
    r->arg = (int16_t)arg;
    return r;
}
static int ncolor(int n) { return BEV_C_N0 + (n & 3); }

static void player_flows(const be_game_t *g, int32_t *f, int32_t *gd, int32_t *s, int32_t *m)
{
    *f = *gd = *s = *m = 0;
    for (int i = 0; i < BE_CITIES; i++) {
        if (!g->city[i].used || g->city[i].owner != BE_PLAYER) continue;
        int32_t a, b, c, d;
        be_city_flows(g, i, &a, &b, &c, &d);
        *f += a; *gd += b; *s += c; *m += d;
    }
    *gd -= g->nation[0].army / 25;
}

/* ------------------------------------------------------------------ */
/* world                                                               */
/* ------------------------------------------------------------------ */
// world items: 0 realm, then your cities left-to-right, your colonies, then other nations' cities
static int world_items(const be_game_t *g, int16_t *items)
{
    int k = 0;
    items[k++] = -1;
    for (int pass = 0; pass < 2; pass++) {
        for (int x = 0; x < BE_MAP_W; x++)
            for (int y = 0; y < BE_MAP_H; y++)
                for (int i = 0; i < BE_CITIES; i++)
                    if (g->city[i].used && g->city[i].site == BE_SITE_EARTH && g->city[i].x == x && g->city[i].y == y &&
                        (g->city[i].owner == BE_PLAYER) == (pass == 0))
                        items[k++] = (int16_t)i;
        if (pass == 0) {
            if (g->moon_city) items[k++] = (int16_t)(g->moon_city - 1);
            if (g->mars_city) items[k++] = (int16_t)(g->mars_city - 1);
        }
    }
    return k;
}

static void build_world(const be_game_t *g, bev_view_t *v)
{
    int16_t items[BE_CITIES + 2];
    int n = world_items(g, items);
    if (v->sel >= n) v->sel = n - 1;
    if (v->sel < 0) v->sel = 0;
    v->is_map = true;
    snprintf(v->title, sizeof(v->title), "World");
    int it = items[v->sel];
    v->cur_x = v->cur_y = -1;
    for (int i = 0; i < 4; i++) { v->info[i][0] = 0; v->info_color[i] = BEV_C_TEXT; }
    if (it < 0) {
        const be_nation_t *P = &g->nation[0];
        v->cur_kind = 1;
        snprintf(v->info[0], 48, "%s", P->name);
        v->info_color[0] = BEV_C_N0;
        char goal[40];
        int pct;
        be_goal(g, goal, sizeof(goal), &pct);
        snprintf(v->info[1], 48, "%.32s %d%%", goal, pct);
        v->info_color[1] = BEV_C_ACCENT;
        int32_t sv[3];
        art_stat_values(g, 0, sv);
        char pop[12];
        if (sv[0] >= 10000) snprintf(pop, sizeof(pop), "%ldk", (long)(sv[0] / 1000 % 100000));
        else snprintf(pop, sizeof(pop), "%ld", (long)(sv[0] % 100000));
        snprintf(v->info[2], 48, "Pop %s  Army %ld  Food %ld", pop, (long)(sv[1] % 1000000), (long)(P->food % 1000000));
        (void)P;
        v->info_color[2] = BEV_C_DIM;
        bool urgent;
        snprintf(v->info[3], 48, "%s", be_advice(g, &urgent));
        v->info_color[3] = urgent ? BEV_C_BAD : BEV_C_SPACE;
        return;
    } else {
        const be_city_t *c = &g->city[it];
        if (c->site == BE_SITE_EARTH) {
            v->cur_kind = 0;
            v->cur_x = c->x * BEV_TILE + BEV_TILE / 2;
            v->cur_y = c->y * BEV_TILE + BEV_TILE / 2;
        } else {
            v->cur_kind = c->site == BE_SITE_MOON ? 2 : 3;
        }
        snprintf(v->info[0], 48, "%s", c->name);
        v->info_color[0] = ncolor(c->owner);
        if (c->site == BE_SITE_EARTH)
            if (c->owner == BE_PLAYER) snprintf(v->info[1], 48, "Your %s city - %s", be_focus_name(c->focus), be_terrain_name(be_terrain(g, c->x, c->y)));
            else if ((g->nation[0].war >> c->owner) & 1) {
                snprintf(v->info[1], 48, "%s - at WAR with you", g->nation[c->owner].name);
                v->info_color[1] = BEV_C_BAD;
            }
            else snprintf(v->info[1], 48, "%s - %s", g->nation[c->owner].name, be_terrain_name(be_terrain(g, c->x, c->y)));
        else
            snprintf(v->info[1], 48, "Colony on %s", be_site_name(c->site));
        snprintf(v->info[2], 48, "Pop %ld  Mood %d  Families %d", (long)c->pop, c->happy, be_city_families(g, it));
        v->info_color[2] = BEV_C_DIM;
    }
    const be_log_t *l = be_log_get(g, 0);
    if (l) {
        snprintf(v->info[3], 48, "%.47s", l->text);
        v->info_color[3] = l->kind == BE_LOG_BAD || l->kind == BE_LOG_WAR ? BEV_C_BAD :
                           l->kind == BE_LOG_GOOD ? BEV_C_GOOD : l->kind == BE_LOG_SPACE ? BEV_C_SPACE : BEV_C_ACCENT;
    }
}


/* ------------------------------------------------------------------ */
/* living town                                                         */
/* ------------------------------------------------------------------ */
int bev_residents(const be_game_t *g, int city, int16_t *out, int max)
{
    int k = 0;
    // followed people first, then everyone else
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < BE_CITIZENS && k < max; i++)
            if (g->cit[i].used && g->cit[i].city == city && (g->cit[i].fav ? 0 : 1) == pass) out[k++] = (int16_t)i;
    return k;
}

static void town_info(const be_game_t *g, bev_view_t *v, int ci, int n)
{
    const be_city_t *c = &g->city[ci];
    for (int i = 0; i < 4; i++) { v->info[i][0] = 0; v->info_color[i] = BEV_C_TEXT; }
    if (v->focus < 0) {
        snprintf(v->info[0], 48, "%s", c->name);
        v->info_color[0] = ncolor(c->owner);
        if (c->site == BE_SITE_EARTH) {
            if (c->owner == BE_PLAYER) snprintf(v->info[1], 48, "%s city - %ld people", be_focus_name(c->focus), (long)c->pop);
            else snprintf(v->info[1], 48, "%s - %ld people", g->nation[c->owner].name, (long)c->pop);
            int32_t f;
            be_city_flows(g, ci, &f, NULL, NULL, NULL);
            snprintf(v->info[2], 48, "Food %+ld   Mood %d   Health %d", (long)f, c->happy, c->health);
            v->info_color[2] = f < 0 || c->happy < 30 ? BEV_C_BAD : BEV_C_DIM;
        } else {
            snprintf(v->info[1], 48, "Colony on %s - %ld colonists", be_site_name(c->site), (long)c->pop);
            int mo = be_colony_months_of_o2(g, ci);
            if (mo >= 99) snprintf(v->info[2], 48, "Air steady   Food %d   Power %+d", c->cfood, c->power);
            else snprintf(v->info[2], 48, "Air for %d months!   Food %d", mo, c->cfood);
            v->info_color[2] = mo < 6 ? BEV_C_BAD : BEV_C_DIM;
        }
        snprintf(v->info[3], 48, n ? "Down: meet %d people    Esc: the map" : "Esc: back to the map", n);
        v->info_color[3] = BEV_C_SPACE;
        for (int i = 0; i < g->log_count && i < 8; i++) {
            const be_log_t *l = be_log_get(g, i);
            if (strstr(l->text, c->name)) {
                snprintf(v->info[3], 48, "%.47s", l->text);
                v->info_color[3] = l->kind == BE_LOG_BAD || l->kind == BE_LOG_WAR ? BEV_C_BAD : BEV_C_ACCENT;
                break;
            }
        }
    } else {
        const be_citizen_t *p = &g->cit[v->focus];
        snprintf(v->info[0], 48, "%s%s %s, %d", p->fav ? "* " : "", p->first, g->fam[p->family].name, p->age);
        v->info_color[0] = p->fav ? BEV_C_ACCENT : BEV_C_TEXT;
        if (p->title) snprintf(v->info[1], 48, "%s - %s", be_title_name(p->title), be_activity(g, v->focus));
        else snprintf(v->info[1], 48, "%s - %s", p->age < 16 ? "Child" : be_role_name(p->role), be_activity(g, v->focus));
        v->info_color[1] = BEV_C_SPACE;
        snprintf(v->info[2], 48, "%s - person %d of %d", be_trait_name(p, v->focus), v->sel, n);
        v->info_color[2] = BEV_C_DIM;
        int worst = p->food < p->health ? p->food : p->health;
        if (p->mood < worst) worst = p->mood;
        snprintf(v->info[3], 48, "Food %d   Health %d   Mood %d", p->food, p->health, p->mood);
        v->info_color[3] = worst < 25 ? BEV_C_BAD : worst < 50 ? BEV_C_ACCENT : BEV_C_GOOD;
    }
}

static void build_town(const be_game_t *g, bev_view_t *v, int ci)
{
    int16_t res[BE_CITIZENS];
    int n = bev_residents(g, ci, res, BE_CITIZENS);
    if (v->sel > n + 1) v->sel = 0;
    if (v->sel < 0) v->sel = 0;
    v->is_scene = true;
    v->scene_city = ci;
    v->town_back = v->sel == n + 1;
    v->focus = (v->sel && !v->town_back) ? res[v->sel - 1] : -1;
    snprintf(v->title, sizeof(v->title), "%s", g->city[ci].name);
    town_info(g, v, ci, n);
    if (v->town_back) {
        snprintf(v->info[0], 48, "< Back");
        v->info_color[0] = BEV_C_ACCENT;
        snprintf(v->info[1], 48, "Enter: leave %s", g->city[ci].name);
        v->info_color[1] = BEV_C_TEXT;
        v->info[2][0] = 0;
        snprintf(v->info[3], 48, "Up / Down: stay in town");
        v->info_color[3] = BEV_C_DIM;
    }
}

/* ------------------------------------------------------------------ */
/* short menus under the scene                                         */
/* ------------------------------------------------------------------ */
static void back_row(bev_view_t *v) { act(v, A_BACK, 0, "Back")->color = BEV_C_DIM; }

static void build_city_menu(const be_game_t *g, bev_view_t *v, int ci)
{
    const be_city_t *c = &g->city[ci];
    v->is_scene = v->scene_menu = true;
    v->scene_city = ci;
    v->focus = -1;
    snprintf(v->title, sizeof(v->title), "%s", c->name);
    bev_row_t *r;
    if (c->owner == BE_PLAYER && c->site == BE_SITE_EARTH) {
        r = act(v, A_FOCUS, ci, "Work on: %s", be_focus_name(c->focus));
        snprintf(r->value, sizeof(r->value), ">");
        r->color = BEV_C_ACCENT;
        snprintf(r->hint, sizeof(r->hint), "%s", be_focus_desc(c->focus));
        r = act(v, A_OPEN, OPEN(BEV_BUILD, ci), "Build");
        snprintf(r->value, sizeof(r->value), ">");
        snprintf(r->hint, sizeof(r->hint), "Choose a building yourself and pay for it now");
        int w = be_city_wonder(g, ci);
        bool here = g->ext2.work[0] && g->ext2.work_city[0] == ci;
        r = act(v, A_OPEN, OPEN(BEV_WORKS, ci), w >= 0 ? "%s" : "Great work", w >= 0 ? be_wonder_name(g->era, w) : "");
        if (here) snprintf(r->value, sizeof(r->value), "%d%%", g->ext2.work_done[0] * 100 / BE_WORK_MONTHS);
        else snprintf(r->value, sizeof(r->value), ">");
        if (w >= 0) r->color = BEV_C_ACCENT;
        if (w >= 0) snprintf(r->hint, sizeof(r->hint), "%s", be_wonder_desc(w));
        else snprintf(r->hint, sizeof(r->hint), here ? "Under construction here" : "One of eight wonders. The first nation to finish it keeps it");
    } else if (c->owner == BE_PLAYER) {
        r = act(v, A_COLONY, BE_C_PRIORITY, "Priority: %s", be_colony_prio_name(g, ci));
        snprintf(r->value, sizeof(r->value), ">");
        r->color = BEV_C_ACCENT;
        snprintf(r->hint, sizeof(r->hint), "%s", be_colony_prio_desc(g, ci));
        int mo = be_colony_months_of_o2(g, ci);
        r = act(v, A_OPEN, OPEN(BEV_COLONY, ci), "Colony orders");
        snprintf(r->value, sizeof(r->value), ">");
        if (mo < 6) r->color = BEV_C_BAD;
        snprintf(r->hint, sizeof(r->hint), "Supplies, rush build, settlers, ship home, evacuate");
        int e, b, n = be_settlers(g, ci, &e, &b);
        r = act(v, A_OPEN, OPEN(BEV_SETTLERS, ci), "Settlers");
        snprintf(r->value, sizeof(r->value), "%d >", n);
        snprintf(r->hint, sizeof(r->hint), "%d from Earth, %d born here, of %ld colonists", e, b, (long)c->pop);
    } else {
        r = act(v, A_OPEN, OPEN(BEV_RIVAL, c->owner), "%s", g->nation[c->owner].name);
        r->color = ncolor(c->owner);
        snprintf(r->value, sizeof(r->value), ">");
        if (c->site == BE_SITE_EARTH) {
            int32_t f;
            be_city_flows(g, ci, &f, NULL, NULL, NULL);
            snprintf(r->hint, sizeof(r->hint), "Pop %ld  Food %+ld  Defenders %ld", (long)c->pop, (long)f, (long)be_city_garrison(g, ci));
        }
        if (c->site == BE_SITE_EARTH) {
            r = stat(v, "Win chance", "%d%%", be_attack_odds(g, ci));
            int o = be_attack_odds(g, ci);
            r->vcolor = o >= 60 ? BEV_C_GOOD : o >= 40 ? BEV_C_ACCENT : BEV_C_BAD;
        }
        if ((g->nation[0].war >> c->owner) & 1 && c->site == BE_SITE_EARTH) {
            r = act(v, A_ATTACK, ci, "Attack!");
            r->color = BEV_C_BAD;
            snprintf(r->value, sizeof(r->value), "%ld gold", (long)be_attack_cost(g));
            snprintf(r->hint, sizeof(r->hint), "Our strength %d vs theirs %d",
                     be_military_strength(g, 0), be_military_strength(g, c->owner));
        }
    }
    back_row(v);
}

static void build_person_menu(const be_game_t *g, bev_view_t *v, int i)
{
    const be_citizen_t *p = &g->cit[i];
    v->is_scene = v->scene_menu = true;
    v->scene_city = p->city;
    v->focus = i;
    snprintf(v->title, sizeof(v->title), "%s", p->first);
    bool mine = g->city[p->city].owner == BE_PLAYER;
    bev_row_t *r;
    if (mine) {
        r = act(v, A_HELP, i, "Help %s", p->first);
        snprintf(r->value, sizeof(r->value), "15g 10f");
        snprintf(r->hint, sizeof(r->hint), "Food %d  Health %d  Mood %d", p->food, p->health, p->mood);
    }
    if (mine) {
        r = act(v, A_OPEN, OPEN(BEV_PERSON_DECIDE, i), "Decide for %s", p->first);
        snprintf(r->value, sizeof(r->value), ">");
        snprintf(r->hint, sizeof(r->hint), "Job, school, wedding, a title, a move to space");
    }
    r = act(v, A_FOLLOW, i, p->fav ? "Stop following" : "Follow %s", p->first);
    snprintf(r->hint, sizeof(r->hint), "Followed people come first when you browse a town");
    back_row(v);
}

static void build_person_decide(const be_game_t *g, bev_view_t *v, int i)
{
    const be_citizen_t *p = &g->cit[i];
    snprintf(v->title, sizeof(v->title), "%s %s", p->first, g->fam[p->family].name);
    snprintf(v->body, sizeof(v->body), "%d, %s in %s. Skill %d, mood %d.%s%s", p->age,
             p->age < 16 ? "child" : be_role_name(p->role), g->city[p->city].name, p->skill, p->mood,
             (p->flags & BE_CF_MARRIED) ? " Married." : "", (p->flags & BE_CF_SCHOOLED) ? " Schooled." : "");
    bev_row_t *r;
    const char *why;
    int t = be_title_for(g, i);
    if (t && p->title != t) {
        r = act(v, A_TITLE, t, "Make %s", be_title_name(t));
        static const char *const what[5] = { "", "Governor: more gold and a happier city", "General: the army fights better",
                                             "Chief Scientist: faster research", "Commander: safer crewed flights" };
        snprintf(r->hint, sizeof(r->hint), "%s. Replaces the current one.", what[t]);
    }
    static const char *const cost[BE_P_COUNT] = { "20 sci", "30 gold", "20 gold", "40 fuel", "25 gold" };
    for (int k = 0; k < BE_P_COUNT; k++) {
        bool can = be_person_can(g, i, k, &why);
        if (!can && (k == BE_P_EMIGRATE || k == BE_P_RETRAIN)) continue;   // hide what makes no sense here
        switch (k) {
        case BE_P_RETRAIN: r = act(v, A_PERSON, k, "Retrain as %s", be_role_name(be_retrain_role(g, i)));
            snprintf(r->hint, sizeof(r->hint), "The job %s needs. Skill drops at first.", g->city[p->city].name); break;
        case BE_P_ACADEMY: r = act(v, A_PERSON, k, "Go to academy");
            snprintf(r->hint, sizeof(r->hint), can ? "Skill +25, once in a life" : "%s", why); break;
        case BE_P_WEDDING: r = act(v, A_PERSON, k, "Wedding");
            snprintf(r->hint, sizeof(r->hint), can ? "Mood up, the %s family grows" : "%s", can ? g->fam[p->family].name : why); break;
        case BE_P_EMIGRATE: r = act(v, A_PERSON, k, "Move to space");
            snprintf(r->hint, sizeof(r->hint), "Moves to %s as a colonist", g->city[be_person_colony(g, i)].name); break;
        default: r = act(v, A_PERSON, k, "Reward them");
            snprintf(r->hint, sizeof(r->hint), "Mood +30, their family gets richer"); break;
        }
        snprintf(r->value, sizeof(r->value), "%s", cost[k]);
        if (!can) r->color = BEV_C_DIM;
    }
    back_row(v);
}

/* ------------------------------------------------------------------ */
/* colonies                                                            */
/* ------------------------------------------------------------------ */
static void build_colony(const be_game_t *g, const bev_nav_t *nav, bev_view_t *v, int ci)
{
    const be_city_t *c = &g->city[ci];
    int cap = c->lvl[BE_B_HABITAT] * 20, mo = be_colony_months_of_o2(g, ci);
    snprintf(v->title, sizeof(v->title), "%s", c->name);
    char air[24];
    if (mo >= 99) snprintf(air, sizeof(air), "steady"); else snprintf(air, sizeof(air), "%d months", mo);
    snprintf(v->body, sizeof(v->body), "%ld / %d colonists. Air %s.\nFood %d  Water %d  Power %+d  Mood %d\nSelf-sufficient %d months.",
             (long)c->pop, cap, air, c->cfood, c->water, c->power, c->happy, c->selfsuff);
    static const char *const label[BE_C_COUNT] = { "", "Send supplies", "Rush build", "Settler flight", "Ship goods home", "Evacuate all" };
    for (int k = BE_C_SUPPLY; k < BE_C_COUNT; k++) {
        const char *why;
        bool can = be_colony_can(g, ci, k, &why);
        int32_t cg, cf;
        be_colony_cost(g, ci, k, &cg, &cf);
        bev_row_t *r = act(v, A_COLONY, k, "%s", label[k]);
        if (cg && cf) snprintf(r->value, sizeof(r->value), "%ldg %ldf", (long)cg, (long)cf);
        else if (cg) snprintf(r->value, sizeof(r->value), "%ld gold", (long)cg);
        else if (cf) snprintf(r->value, sizeof(r->value), "%ld fuel", (long)cf);
        else snprintf(r->value, sizeof(r->value), "mood -15");
        int b = be_colony_next_build(g, ci);
        switch (k) {
        case BE_C_SUPPLY:
            snprintf(r->hint, sizeof(r->hint), "Air and food +%d, water +30 right away", 40 + (int)c->pop * 3);
            if (mo < 6) r->color = BEV_C_GOOD;
            break;
        case BE_C_RUSH: snprintf(r->hint, sizeof(r->hint), "Build the next %s now", b >= 0 ? be_building_name(b) : "module"); break;
        case BE_C_SETTLERS: snprintf(r->hint, sizeof(r->hint), "3 more colonists, one you can follow"); break;
        case BE_C_SHIP: snprintf(r->hint, sizeof(r->hint), c->site == BE_SITE_MOON ? "Metal and fuel for Earth" : "Science for Earth"); break;
        default: snprintf(r->hint, sizeof(r->hint), nav->armed == ci + 1 ? "Press Enter again: the colony is lost" : "Everyone comes home, the colony is lost");
            r->color = BEV_C_BAD; break;
        }
        if (!can) { r->color = BEV_C_DIM; snprintf(r->hint, sizeof(r->hint), "%s", why); }
    }
    back_row(v);
}

static int hero_score(const be_game_t *g, int i)
{
    const be_citizen_t *p = &g->cit[i];
    if (!p->used || g->city[p->city].owner != BE_PLAYER) return -1;
    return p->skill + p->age / 2 + (p->title ? 40 : 0) + (p->fav ? 30 : 0) + ((p->flags & BE_CF_SPACEBORN) ? 40 : 0) +
           ((p->flags & BE_CF_SETTLER) ? 25 : 0) + ((p->flags & BE_CF_SCHOOLED) ? 10 : 0);
}

static void build_heroes(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Heroes of the realm");
    bool used[BE_CITIZENS] = {0};
    for (int k = 0; k < 12; k++) {
        int best = -1, bs = -1;
        for (int i = 0; i < BE_CITIZENS; i++) { int sc = used[i] ? -1 : hero_score(g, i); if (sc > bs) { bs = sc; best = i; } }
        if (best < 0) break;
        used[best] = true;
        const be_citizen_t *p = &g->cit[best];
        const be_city_t *c = &g->city[p->city];
        bev_row_t *r = act(v, A_OPEN, OPEN(BEV_PERSON_MENU, best), "%s%s %s", p->fav ? "* " : "", p->first, g->fam[p->family].name);
        snprintf(r->value, sizeof(r->value), "%s", p->title ? be_title_name(p->title) : p->age < 16 ? "Child" :
                 c->site == BE_SITE_EARTH ? be_role_name(p->role) : be_colony_job(p->role));
        r->vcolor = p->title ? BEV_C_ACCENT : BEV_C_DIM;
        if (p->flags & BE_CF_SPACEBORN) r->color = BEV_C_SPACE;
        snprintf(r->hint, sizeof(r->hint), "%d, %s %s. Skill %d.%s%s%s", p->age,
                 (p->flags & BE_CF_SPACEBORN) ? "born in" : (p->flags & BE_CF_SETTLER) ? "settler of" : "of", c->name, p->skill,
                 (p->flags & BE_CF_MARRIED) ? " Married." : "", (p->flags & BE_CF_SCHOOLED) ? " Schooled." : "",
                 p->title ? " Holds a title." : "");
    }
    back_row(v);
}

static void build_settlers(const be_game_t *g, bev_view_t *v, int ci)
{
    const be_city_t *c = &g->city[ci];
    int e, b, n = be_settlers(g, ci, &e, &b);
    int jobs[BE_R_COUNT] = {0};
    for (int i = 0; i < BE_CITIZENS; i++)
        if (g->cit[i].used && g->cit[i].city == ci && g->cit[i].age >= 16 && g->cit[i].role < BE_R_COUNT) jobs[g->cit[i].role]++;
    snprintf(v->title, sizeof(v->title), "Settlers of %s", c->name);
    char jl[96] = "";
    for (int r = 0; r < BE_R_COUNT; r++)
        if (jobs[r]) { size_t l = strlen(jl); snprintf(jl + l, sizeof(jl) - l, "%s%d %s", l ? ", " : "", jobs[r], be_colony_job(r)); }
    snprintf(v->body, sizeof(v->body), "We know %d of %ld colonists: %d from Earth, %d born here.%s%s",
             n, (long)c->pop, e, b, jl[0] ? "\n" : "", jl);
    for (int pass = 0; pass < 2; pass++)
        for (int i = 0; i < BE_CITIZENS && v->n_rows < BEV_ROWS - 1; i++) {
            const be_citizen_t *p = &g->cit[i];
            if (!p->used || p->city != ci || (p->fav ? 0 : 1) != pass) continue;
            bev_row_t *r = act(v, A_OPEN, OPEN(BEV_PERSON_MENU, i), "%s%s %s", p->fav ? "* " : "", p->first, g->fam[p->family].name);
            snprintf(r->value, sizeof(r->value), "%s", p->age < 16 ? "Child" : be_colony_job(p->role));
            int worst = p->health < p->mood ? p->health : p->mood;
            r->vcolor = worst < 30 ? BEV_C_BAD : worst < 55 ? BEV_C_ACCENT : BEV_C_GOOD;
            if (p->flags & BE_CF_SPACEBORN) r->color = BEV_C_SPACE;
            snprintf(r->hint, sizeof(r->hint), "%d, %s. Health %d, mood %d. %s", p->age,
                     (p->flags & BE_CF_SPACEBORN) ? "born here" : "from Earth", p->health, p->mood, be_activity(g, i));
        }
    if (!n) row(v, BEV_ROW_HEAD, "No one we know yet. Send a settler flight.");
    back_row(v);
}

/* ------------------------------------------------------------------ */
/* the ruler's desk: science, laws, buildings, great works, charts     */
/* ------------------------------------------------------------------ */
static void build_research(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Science  %d/%d", __builtin_popcount(g->techs), BE_T_COUNT);
    int32_t f, gd, sci, m;
    player_flows(g, &f, &gd, &sci, &m);
    if (g->research >= 0)
        snprintf(v->body, sizeof(v->body), "Now: %s, %d%%, about %ld months left.\nAim: %s.", be_tech_name(g->research), be_research_progress_pct(g),
                 (long)((be_tech_cost(g->research) - g->nation[0].science + (sci > 0 ? sci : 1) - 1) / (sci > 0 ? sci : 1)),
                 g->ext2.research_goal ? be_tech_name(g->ext2.research_goal - 1) : "the road to Mars");
    else snprintf(v->body, sizeof(v->body), g->techs == (1u << BE_T_COUNT) - 1 ? "Every science is known." : "Our scholars wait for a new subject.");
    for (int pass = 0; pass < 3; pass++)          // ready to study, further away, known
        for (int t = 0; t < BE_T_COUNT; t++) {
            int p = be_has_tech(g, t) ? 2 : be_tech_available(g, t) ? 0 : 1;
            if (p != pass) continue;
            bool now = g->research == t, aim = g->ext2.research_goal == t + 1;
            bev_row_t *r = act(v, p == 2 ? A_NONE : A_STUDY, t, "%s", be_tech_name(t));
            if (p == 2) snprintf(r->value, sizeof(r->value), "known");
            else if (now) snprintf(r->value, sizeof(r->value), "%d%%", be_research_progress_pct(g));
            else if (p == 0) snprintf(r->value, sizeof(r->value), "%d", be_tech_cost(t));
            else snprintf(r->value, sizeof(r->value), "%d steps", be_goal_steps(g, t));
            r->color = p == 2 ? BEV_C_GOOD : aim ? BEV_C_ACCENT : p == 0 ? BEV_C_TEXT : BEV_C_DIM;
            r->vcolor = now ? BEV_C_SPACE : BEV_C_DIM;
            int w = -1;
            for (int k = 0; k < BE_W_COUNT; k++) if (be_wonder_tech(k) == t) w = k;
            if (w >= 0) snprintf(r->hint, sizeof(r->hint), "%s. Opens the %s", be_tech_desc(t), be_wonder_name(g->era, w));
            else snprintf(r->hint, sizeof(r->hint), "%s", be_tech_desc(t));
        }
    back_row(v);
}

static void build_laws(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Laws  %d/%d", be_law_count(g), BE_MAX_LAWS);
    for (int l = 0; l < BE_L_COUNT; l++) {
        bool on = be_has_law(g, l);
        bev_row_t *r = act(v, A_LAW, l, "%s", be_law_name(l));
        snprintf(r->value, sizeof(r->value), on ? "in force" : "");
        r->vcolor = BEV_C_GOOD;
        r->color = on ? BEV_C_GOOD : BEV_C_TEXT;
        snprintf(r->hint, sizeof(r->hint), "%s. Enter: %s", be_law_desc(l), on ? "repeal it" : "pass it");
    }
    back_row(v);
}

static void build_build(const be_game_t *g, bev_view_t *v, int ci)
{
    const be_city_t *c = &g->city[ci];
    snprintf(v->title, sizeof(v->title), "Build in %s", c->name);
    const be_nation_t *P = &g->nation[0];
    snprintf(v->body, sizeof(v->body), "Treasury: %ld gold, %ld metal", (long)P->gold, (long)P->metal);
    for (int b = 0; b < BE_B_COUNT; b++) {
        if (!be_building_allowed(g, ci, b)) continue;
        int32_t cg, cm;
        be_building_cost(g, ci, b, &cg, &cm);
        bool top = c->lvl[b] >= 9;
        bev_row_t *r = act(v, A_BUILD, b, "%s  %d", be_building_name(b), c->lvl[b]);
        if (top) snprintf(r->value, sizeof(r->value), "full");
        else snprintf(r->value, sizeof(r->value), "%ldg %ldm", (long)cg, (long)cm);
        if (top || P->gold < cg || P->metal < cm) r->color = BEV_C_DIM;
        snprintf(r->hint, sizeof(r->hint), "%s for each level", be_building_desc(b));
    }
    back_row(v);
}

static int works_city(const be_game_t *g, int arg)
{
    if (arg != BEV_ANY_CITY) return arg;
    int best = -1;
    for (int i = 0; i < BE_CITIES; i++) {
        const be_city_t *c = &g->city[i];
        if (!c->used || c->owner != BE_PLAYER || c->site != BE_SITE_EARTH || be_city_wonder(g, i) >= 0) continue;
        if (best < 0 || c->pop > g->city[best].pop) best = i;
    }
    return best;
}
static void build_works(const be_game_t *g, bev_view_t *v, int arg)
{
    int ci = works_city(g, arg);
    snprintf(v->title, sizeof(v->title), "Great works");
    if (g->ext2.work[0]) {
        int32_t cg, cm;
        be_wonder_cost(g, g->ext2.work[0] - 1, &cg, &cm);
        snprintf(v->body, sizeof(v->body), "%s in %s: %d of %d months.\nEach month: %ld gold, %ld metal.", be_wonder_name(g->era, g->ext2.work[0] - 1),
                 g->city[g->ext2.work_city[0]].name, g->ext2.work_done[0], BE_WORK_MONTHS, (long)(cg / BE_WORK_MONTHS), (long)(cm / BE_WORK_MONTHS));
        bev_row_t *r = act(v, A_RUSH, 0, "Hire more builders");
        snprintf(r->value, sizeof(r->value), "%ld gold", (long)be_rush_cost(g));
        r->color = g->nation[0].gold >= be_rush_cost(g) ? BEV_C_GOOD : BEV_C_DIM;
        snprintf(r->hint, sizeof(r->hint), "Five months of work at once. Another nation may finish first");
    } else snprintf(v->body, sizeof(v->body), "Each can stand only once in the world.%s%s", ci >= 0 ? " Building site: " : "", ci >= 0 ? g->city[ci].name : "");
    for (int w = 0; w < BE_W_COUNT; w++) {
        const char *why = "";
        bool can = ci >= 0 && be_wonder_can(g, ci, w, &why);
        int o = be_wonder_owner(g, w);
        bev_row_t *r = act(v, o >= 0 || ci < 0 ? A_NONE : A_WORK, w, "%s", be_wonder_name(g->era, w));
        int32_t cg, cm;
        be_wonder_cost(g, w, &cg, &cm);
        if (o >= 0) { snprintf(r->value, sizeof(r->value), "%s", g->city[g->ext2.wonder_city[w] - 1].name); r->vcolor = ncolor(o); r->color = ncolor(o); }
        else {
            int rival = 0;
            for (int n = 1; n < BE_NATIONS; n++) if (g->ext2.work[n] == w + 1) rival = n;
            snprintf(r->value, sizeof(r->value), "%ldg %ldm", (long)cg, (long)cm);
            r->color = can ? BEV_C_TEXT : BEV_C_DIM;
            if (rival) { snprintf(r->value, sizeof(r->value), "rival %d%%", g->ext2.work_done[rival] * 100 / BE_WORK_MONTHS); r->vcolor = BEV_C_BAD; }
        }
        if (o >= 0) snprintf(r->hint, sizeof(r->hint), "%s. %s, since %d", be_wonder_desc(w), g->nation[o].name, g->ext2.wonder_year[w]);
        else if (!be_has_tech(g, be_wonder_tech(w))) snprintf(r->hint, sizeof(r->hint), "%s. Needs %s", be_wonder_desc(w), be_tech_name(be_wonder_tech(w)));
        else snprintf(r->hint, sizeof(r->hint), "%s", be_wonder_desc(w));
    }
    back_row(v);
}

static const char *const k_chart[BE_H_COUNT] = { "People", "Army strength", "Science a month", "Cities" };
static void build_chart(const be_game_t *g, bev_view_t *v, int what)
{
    what = (what % BE_H_COUNT + BE_H_COUNT) % BE_H_COUNT;
    v->chart = what + 1;
    snprintf(v->title, sizeof(v->title), "%s  %d/%d", k_chart[what], what + 1, BE_H_COUNT);
    bev_row_t *r = act(v, A_CHART, what, "%s", k_chart[what]);
    snprintf(r->hint, sizeof(r->hint), g->zero.hist_n < 2 ? "The first lines appear after two years" : "Left / Right: another chart      Esc: back");
    r = act(v, A_BACK, 0, "Back");
    snprintf(r->hint, sizeof(r->hint), "Enter: back");
}

static void build_families(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Families");
    bool done[BE_FAMILIES] = { false };
    for (int k = 0; k < 40; k++) {
        int best = -1;
        for (int i = 0; i < BE_FAMILIES; i++) {
            const be_family_t *f = &g->fam[i];
            if (!f->used || done[i] || g->city[f->city].owner != BE_PLAYER) continue;
            if (best < 0 || f->wealth > g->fam[best].wealth) best = i;
        }
        if (best < 0) break;
        done[best] = true;
        const be_family_t *f = &g->fam[best];
        int who = -1;
        for (int i = 0; i < BE_CITIZENS; i++)
            if (g->cit[i].used && g->cit[i].family == best && (who < 0 || g->cit[i].age > g->cit[who].age)) who = i;
        bev_row_t *r = act(v, who >= 0 ? A_OPEN : A_NONE, who >= 0 ? OPEN(BEV_PERSON_MENU, who) : 0, "%s", f->name);
        snprintf(r->value, sizeof(r->value), "%d people", f->members);
        if (f->feud) r->color = BEV_C_BAD;
        char head[32] = "";
        if (who >= 0) snprintf(head, sizeof(head), " %s, %d, leads them.", g->cit[who].first, g->cit[who].age);
        snprintf(r->hint, sizeof(r->hint), "%s, wealth %d, generation %d.%s%s%s", g->city[f->city].name, f->wealth, f->gen,
                        f->feud ? " Feud: " : "", f->feud ? g->fam[f->feud - 1].name : "", f->feud ? "" : head);
    }
    back_row(v);
}

/* ------------------------------------------------------------------ */
/* your realm                                                          */
/* ------------------------------------------------------------------ */
static const char *rival_state(const be_game_t *g, int n)
{
    const be_nation_t *P = &g->nation[0];
    if ((P->war >> n) & 1) return "WAR";
    if ((P->ally >> n) & 1) return "ally";
    if ((P->pact >> n) & 1) return "pact";
    int r = g->nation[n].rel[0];
    return r >= 15 ? "friendly" : r <= -30 ? "hostile" : "wary";
}

static const char *const k_tabs[4] = { "Goal", "Realm", "Rivals", "More" };

static void build_realm(const bev_nav_t *nav, const be_game_t *g, bev_view_t *v, int tab)
{
    tab &= 3;
    snprintf(v->title, sizeof(v->title), "Your realm: %s  %d/4", k_tabs[tab], tab + 1);
    bev_row_t *r = act(v, A_TAB, 0, "%s", k_tabs[tab]);
    r->color = BEV_C_ACCENT;
    snprintf(r->value, sizeof(r->value), "1 2 3 4");
    snprintf(r->hint, sizeof(r->hint), "Left / Right or 1-4: change tab. Next: %s", k_tabs[(tab + 1) & 3]);
    const be_nation_t *P = &g->nation[0];

    if (tab == 0) {
        char goal[48];
        int pct, st = be_goal(g, goal, sizeof(goal), &pct);
        r = row(v, BEV_ROW_STAT, "%s", goal);
        r->color = BEV_C_TEXT;
        r = bar(v, "Goal", pct, 0);
        snprintf(r->text, sizeof(r->text), "Goal %d of 5", st < 5 ? st + 1 : 5);
        bool urgent;
        const char *adv = be_advice(g, &urgent);
        if (strncmp(adv, "Space is ready", 14)) {          // the GO row below already says that
            r = row(v, BEV_ROW_STAT, "%s", adv);
            r->color = urgent ? BEV_C_BAD : BEV_C_SPACE;
        }
        char lab[40], hint[96];
        bool ready = be_space_next(g, lab, sizeof(lab), hint, sizeof(hint));
        r = act(v, A_SPACE, 0, "%s", lab);
        r->color = ready ? BEV_C_GOOD : BEV_C_DIM;
        snprintf(r->value, sizeof(r->value), ready ? "GO" : "");
        r->vcolor = BEV_C_GOOD;
        snprintf(r->hint, sizeof(r->hint), "%s", hint);
        r = act(v, A_OPEN, OPEN(BEV_RESEARCH, 0), g->research >= 0 ? "Study: %s" : "Science", g->research >= 0 ? be_tech_name(g->research) : "");
        snprintf(r->value, sizeof(r->value), g->research >= 0 ? "%d%% >" : ">", be_research_progress_pct(g));
        snprintf(r->hint, sizeof(r->hint), "Choose what your scholars learn. %d of %d sciences known", __builtin_popcount(g->techs), BE_T_COUNT);
        r = act(v, A_OPEN, OPEN(BEV_WORKS, BEV_ANY_CITY), "Great works");
        if (g->ext2.work[0]) snprintf(r->value, sizeof(r->value), "%d%% >", g->ext2.work_done[0] * 100 / BE_WORK_MONTHS);
        else snprintf(r->value, sizeof(r->value), ">");
        int mine = 0, all = 0;
        for (int w = 0; w < BE_W_COUNT; w++) { mine += be_has_wonder(g, 0, w); all += g->ext2.wonder_city[w] != 0; }
        snprintf(r->hint, sizeof(r->hint), "Eight wonders of the world: %d stand, %d are ours", all, mine);
        stat(v, "Launches", "%d", g->launches);
    } else if (tab == 1) {
        int32_t f, gd, s, m;
        player_flows(g, &f, &gd, &s, &m);
        r = stat(v, "Gold", "%ld (%+ld)", (long)P->gold, (long)gd);
        r = stat(v, "Food", "%ld (%+ld)", (long)P->food, (long)f);
        r->vcolor = f < 0 ? BEV_C_BAD : BEV_C_TEXT;
        stat(v, "Metal / fuel", "%ld / %ld", (long)P->metal, (long)P->fuel);
        stat(v, "People", "%ld", (long)be_nation_pop(g, 0));
        stat(v, "Army strength", "%d", be_military_strength(g, 0));
        r = act(v, A_OPEN, OPEN(BEV_LAWS, 0), "Laws");
        snprintf(r->value, sizeof(r->value), "%d/%d >", be_law_count(g), BE_MAX_LAWS);
        snprintf(r->hint, sizeof(r->hint), "Up to three laws shape the whole realm");
        r = act(v, A_RECRUIT, 0, "Recruit 60 soldiers");
        snprintf(r->value, sizeof(r->value), "%ldg 10m", (long)be_recruit_gold(g));
        snprintf(r->hint, sizeof(r->hint), "Army now %ld. Every 25 soldiers cost 1 gold a month", (long)g->nation[0].army);
        row(v, BEV_ROW_HEAD, "Your cities (Enter: visit)");
        for (int i = 0; i < BE_CITIES; i++) {
            const be_city_t *c = &g->city[i];
            if (!c->used || c->owner != BE_PLAYER) continue;
            r = act(v, A_OPEN, OPEN(BEV_TOWN, i), "%s", c->name);
            snprintf(r->value, sizeof(r->value), "%s", c->site == BE_SITE_EARTH ? be_focus_name(c->focus) : be_site_name(c->site));
            r->vcolor = BEV_C_SPACE;
            snprintf(r->hint, sizeof(r->hint), "%ld people, mood %d, health %d", (long)c->pop, c->happy, c->health);
        }
    } else if (tab == 2) {
        for (int n = 1; n < BE_NATIONS; n++) {
            if (!g->nation[n].alive) continue;
            r = act(v, A_OPEN, OPEN(BEV_RIVAL, n), "%s", g->nation[n].name);
            r->color = ncolor(n);
            snprintf(r->value, sizeof(r->value), "%s", rival_state(g, n));
            r->vcolor = (P->war >> n) & 1 ? BEV_C_BAD : BEV_C_DIM;
            static const char *const sp[4] = { "no space flights yet", "has satellites", "is on the Moon", "is on Mars" };
            snprintf(r->hint, sizeof(r->hint), "Space race: %s. Enter: gift, war or peace", sp[g->nation[n].space_stage & 3]);
        }
    } else {
        r = act(v, A_OPEN, OPEN(BEV_CHART, 0), "Charts");
        snprintf(r->value, sizeof(r->value), ">");
        snprintf(r->hint, sizeof(r->hint), "People, army, science and cities of every nation over time");
        r = act(v, A_OPEN, OPEN(BEV_FAMILIES, 0), "Families");
        snprintf(r->value, sizeof(r->value), ">");
        snprintf(r->hint, sizeof(r->hint), "The great houses of your realm: wealth, heirs and feuds");
        r = act(v, A_OPEN, OPEN(BEV_HEROES, 0), "Heroes");
        snprintf(r->value, sizeof(r->value), ">");
        snprintf(r->hint, sizeof(r->hint), "Your most remarkable people and their stories");
        r = act(v, A_OPEN, OPEN(BEV_ACHIEVEMENTS, 0), "Achievements");
        snprintf(r->value, sizeof(r->value), "%d/%d >", be_ach_total(g), BE_ACH_COUNT);
        r = act(v, A_OPEN, OPEN(BEV_RUNS, 0), "Best runs");
        snprintf(r->value, sizeof(r->value), ">");
        snprintf(r->hint, sizeof(r->hint), "Your five highest scores, over all worlds");
        r = act(v, A_OPEN, OPEN(BEV_CHRONICLE, 0), "Chronicle");
        snprintf(r->value, sizeof(r->value), ">");
        static const char *const spd[4] = { "paused", "slow", "normal", "fast" };
        r = act(v, A_SPEED, 0, "Speed");
        snprintf(r->value, sizeof(r->value), "%s", spd[nav->speed & 3]);
        r = act(v, A_OPEN, OPEN(BEV_SETTINGS, 0), "Settings");
        snprintf(r->value, sizeof(r->value), ">");
        stat(v, "Score", "%d", be_score(g));
        r = stat(v, be_era_name(g->era), "%s", be_map_kind_name(g->map_kind));
        r->vcolor = BEV_C_SPACE;
        if (g->plot_step < 4) stat(v, "Story", "%d of 4", g->plot_step);
        else stat(v, "Story", "told");
        if (be_tale_current(g) >= 0 && g->ext2.tale_step) stat(v, "Tales", "%d of %d, part %d", g->ext2.tale_n, BE_TALES_PER_WORLD, g->ext2.tale_step + 1);
        else stat(v, "Tales", "%d of %d", g->ext2.tale_n, BE_TALES_PER_WORLD);
    }
    back_row(v);
}

static void build_rival(const be_game_t *g, bev_view_t *v, int n)
{
    const be_nation_t *T = &g->nation[n], *P = &g->nation[0];
    snprintf(v->title, sizeof(v->title), "%s", T->name);
    bool war = (P->war >> n) & 1;
    int32_t th[3], us[3];
    art_stat_values(g, n, th);
    art_stat_values(g, 0, us);
    snprintf(v->body, sizeof(v->body), "%s %s, %d. %s. Opinion of us %d.\nPeople %ld (ours %ld)   Army %ld (ours %ld)\nFood %ld/mo (ours %ld)",
             be_leader_title(g->era, T->leader_trait), T->leader, T->leader_age,
             war ? "At WAR with us" : (P->pact >> n) & 1 ? "Trade partner" : "At peace", T->rel[0],
             (long)th[0], (long)us[0], (long)th[1], (long)us[1], (long)th[2], (long)us[2]);
    bev_row_t *r = act(v, A_GIFT, n, "Send a gift");
    snprintf(r->value, sizeof(r->value), "60 gold");
    snprintf(r->hint, sizeof(r->hint), "Opinion 30+ and they sign a trade pact by themselves");
    if (!war) {
        bool pact = (P->pact >> n) & 1, ally = (P->ally >> n) & 1;
        if (!pact) {
            r = act(v, A_PACT, n, "Trade pact");
            snprintf(r->hint, sizeof(r->hint), "+7 gold a month. Needs an opinion of 20");
            if (T->rel[0] < 20) r->color = BEV_C_DIM;
        }
        r = act(v, A_ALLY, n, ally ? "End the alliance" : "Form an alliance");
        snprintf(r->hint, sizeof(r->hint), ally ? "They stand by us in every war" : "Needs a trade pact and an opinion of 55");
        if (!ally && (!pact || T->rel[0] < 55)) r->color = BEV_C_DIM;
    }
    if (war) {
        r = act(v, A_PEACE, n, "Offer peace");
        snprintf(r->hint, sizeof(r->hint), "They accept if tired of war or losing it");
    } else {
        r = act(v, A_WAR, n, "Declare war");
        r->color = BEV_C_BAD;
        snprintf(r->hint, sizeof(r->hint), "Then pick one of their cities below to attack it");
    }
    row(v, BEV_ROW_HEAD, "Their cities (Enter: look, attack)");
    for (int ci = 0; ci < BE_CITIES; ci++) {
        const be_city_t *c = &g->city[ci];
        if (!c->used || c->owner != n || c->site != BE_SITE_EARTH) continue;
        int odds = be_attack_odds(g, ci);
        r = act(v, A_OPEN, OPEN(BEV_CITY_MENU, ci), "%s", c->name);
        r->color = ncolor(n);
        snprintf(r->value, sizeof(r->value), "win %d%%", odds);
        r->vcolor = odds >= 60 ? BEV_C_GOOD : odds >= 40 ? BEV_C_ACCENT : BEV_C_BAD;
        int32_t f;
        be_city_flows(g, ci, &f, NULL, NULL, NULL);
        snprintf(r->hint, sizeof(r->hint), "Pop %ld, food %+ld/mo, defenders %ld. Win %d%% with half our army.",
                 (long)c->pop, (long)f, (long)be_city_garrison(g, ci), odds);
    }
    back_row(v);
}

static void build_chronicle(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Chronicle");
    back_row(v);
    for (int i = 0; i < g->log_count && v->n_rows < BEV_ROWS; i++) {
        const be_log_t *l = be_log_get(g, i);
        bev_row_t *r = act(v, A_NONE, 0, "%s", l->text);
        snprintf(r->value, sizeof(r->value), "%d", l->year);
        r->vcolor = BEV_C_DIM;
        r->color = l->kind == BE_LOG_BAD ? BEV_C_BAD : l->kind == BE_LOG_WAR ? BEV_C_BAD :
                   l->kind == BE_LOG_GOOD ? BEV_C_GOOD : l->kind == BE_LOG_SPACE ? BEV_C_SPACE :
                   l->kind == BE_LOG_FAMILY ? BEV_C_ACCENT : BEV_C_TEXT;
        snprintf(r->hint, sizeof(r->hint), "%s %d: %s", be_month_name(l->month), l->year, l->text);
    }
}

static void build_achievements(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Achievements %d/%d", be_ach_total(g), BE_ACH_COUNT);
    back_row(v);
    for (int pass = 0; pass < 2; pass++)          // earned first
        for (int i = 0; i < BE_ACH_COUNT; i++) {
            bool got = be_has_ach(g, i);
            if (got != (pass == 0)) continue;
            bev_row_t *r = act(v, A_NONE, 0, "%s", be_ach_name(i));
            r->color = got ? BEV_C_GOOD : BEV_C_DIM;
            snprintf(r->value, sizeof(r->value), got ? "\xEF\x80\x8C" : "");   // LV_SYMBOL_OK
            r->vcolor = BEV_C_GOOD;
            snprintf(r->hint, sizeof(r->hint), "%s", be_ach_desc(i));
        }
}

static void build_settings(const bev_nav_t *nav, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Settings");
    bev_row_t *r;
    if (nav->has_backlight) { r = act(v, A_BRIGHT, 0, "Brightness"); snprintf(r->value, sizeof(r->value), "%d%%", nav->bright); }
    r = act(v, A_VOLUME, 0, "Sound"); snprintf(r->value, sizeof(r->value), nav->volume ? "%d%%" : "off", nav->volume);
    r = act(v, A_ASLEEP, 0, "Auto sleep"); snprintf(r->value, sizeof(r->value), nav->autosleep == 2 ? "5 min" : nav->autosleep ? "1 min" : "off");
    snprintf(r->hint, sizeof(r->hint), "The world keeps living slowly while the screen sleeps");
    r = act(v, A_SLEEP, 0, "Sleep now");
    r = act(v, A_SAVE, 0, "Save now");
    snprintf(r->hint, sizeof(r->hint), "The game also saves itself every minute and when you leave");
    r = act(v, A_OPEN, OPEN(BEV_HELP, 0), "How to play"); snprintf(r->value, sizeof(r->value), ">");
    r = act(v, A_OPEN, OPEN(BEV_CONFIRM_NEW, 0), "New world"); r->color = BEV_C_BAD;
    r = act(v, A_LEAVE, 0, "Save and leave");
    back_row(v);
}

static void build_help(bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "How to play");
    static const char *const lines[] = {
        "Arrows (F X Z C): move        Enter: open, choose",
        "Esc: back. On the map: save and leave",
        "Spacebar: pause    1 2 3: slow, normal, fast",
        "H: help for the screen you are on",
        "R: your realm    M: the map    P: sleep",
        "",
        "Map: pick a city with the arrows, Enter to watch",
        "its town. Tab steps through every place.",
        "Town: Down meets its people one by one.",
        "Enter on the town: choose what it works on.",
        "It builds what it needs by itself.",
        "Enter on a person: help, follow, give a title.",
        "",
        "To rule in detail: choose sciences (Goal tab),",
        "laws (Realm tab), buildings and great works",
        "(Enter on a town), pacts and alliances (Rivals).",
        "",
        "Your realm: the goal, the space row and rivals.",
        "Goal: a Mars base that lives on its own,",
        "before your rivals do it.",
    };
    back_row(v);
    for (unsigned i = 0; i < sizeof(lines) / sizeof(lines[0]); i++) act(v, A_NONE, 0, "%s", lines[i]);
}

bool bev_check_run(bev_nav_t *nav, be_game_t *g)
{
    uint8_t won = (uint8_t)(g->ext2.won ? g->ext2.won : g->ext.ended ? 1 : 0);
    if (!(g->ext.ended || g->game_over)) return false;
    if (g->ext.recorded && g->ext.recorded == won + 1) return false;    // already in the list with these wins
    bool again = g->ext.recorded != 0;
    g->ext.recorded = (uint8_t)(won + 1);
    bev_run_t r = { (uint32_t)be_final_score(g), g->year, g->era, won };
    if (again && g->ext2.run_score)   // a second win: this run's old entry makes way
        for (int i = 0; i < BEV_NRUNS; i++)
            if (nav->runs[i].score == g->ext2.run_score && nav->runs[i].era == g->era) {
                memmove(&nav->runs[i], &nav->runs[i + 1], (size_t)(BEV_NRUNS - 1 - i) * sizeof(r));
                memset(&nav->runs[BEV_NRUNS - 1], 0, sizeof(r));
                break;
            }
    g->ext2.run_score = r.score;
    int k = BEV_NRUNS;
    while (k > 0 && nav->runs[k - 1].score < r.score) k--;
    if (k >= BEV_NRUNS) return false;
    memmove(&nav->runs[k + 1], &nav->runs[k], (size_t)(BEV_NRUNS - 1 - k) * sizeof(r));
    nav->runs[k] = r;
    nav->settings_changed = true;
    return true;
}

int bev_run_rank(const bev_nav_t *nav, uint32_t score)
{
    for (int i = 0; i < BEV_NRUNS; i++) if (nav->runs[i].score && nav->runs[i].score == score) return i + 1;
    return 0;
}

static void build_ending(const bev_nav_t *nav, const be_game_t *g, bev_view_t *v)
{
    bool conquest = g->ext2.ending == 2;
    int colony = g->mars_city ? g->mars_city - 1 : 0;
    v->scene_menu = true;
    v->focus = -1;
    v->ending = conquest ? 2 : 1;
    v->is_map = conquest;
    v->is_scene = !conquest;
    v->scene_city = colony;
    v->cur_kind = 1;
    snprintf(v->title, sizeof(v->title), conquest ? "The world is yours" : "You did it, ruler!");
    snprintf(v->info[3], sizeof(v->info[3]), conquest ? "Every rival has fallen" : "%s lives on its own", g->city[colony].name);
    v->info_color[3] = BEV_C_GOOD;
    int sc = be_final_score(g), rank = bev_run_rank(nav, (uint32_t)sc);
    char score[56];
    if (rank) snprintf(score, sizeof(score), "Score %d, best run #%d.", sc, rank);
    else snprintf(score, sizeof(score), "Score %d after %d years.", sc, (int)(g->months / 12));
    bev_row_t *r = act(v, A_KEEP, 0, "Keep playing");
    snprintf(r->hint, sizeof(r->hint), "%s %s", score, conquest ? (g->ext2.won & 1 ? "Your world goes on." : "The colony goal is still open.") : "Your world goes on.");
    r = act(v, A_OPEN, OPEN(BEV_RUNS, 0), "Best runs");
    snprintf(r->value, sizeof(r->value), ">");
    snprintf(r->hint, sizeof(r->hint), "%s See your five highest scores.", score);
    r = act(v, A_ENDNEW, 0, "New world");
    snprintf(r->hint, sizeof(r->hint), "%s Choose an era, a map and rivals.", score);
}
static void build_runs(const bev_nav_t *nav, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "Best runs");
    int n = 0;
    for (int i = 0; i < BEV_NRUNS; i++) {
        const bev_run_t *r = &nav->runs[i];
        if (!r->score) continue;
        bev_row_t *row = stat(v, "", "%lu", (unsigned long)r->score);
        snprintf(row->text, sizeof(row->text), "#%d %s", i + 1, be_era_name(r->era % BE_ERA_COUNT));
        row->kind = BEV_ROW_ACTION;   // selectable, so the hint shows
        row->act = A_NONE;
        row->vcolor = r->won ? BEV_C_GOOD : BEV_C_BAD;
        snprintf(row->hint, sizeof(row->hint), r->won == 3 ? "Conquered all and reached the stars, %d" : r->won == 2 ? "Conquered the world, %d" : r->won ? "Won in %d" : "Fell in %d", r->year);
        n++;
    }
    if (!n) snprintf(v->body, sizeof(v->body), "No finished runs yet. Reach the colony goal, conquer every rival, or fall trying.");
    else snprintf(v->body, sizeof(v->body), "A run scores when the colony lives on its own, every rival falls (faster is better) or the realm falls.");
    back_row(v);
}
static void build_decision(const be_game_t *g, bev_view_t *v)
{
    snprintf(v->title, sizeof(v->title), "%s", g->decision == BE_D_ECHO ? "Years later..." : "A decision, ruler");
    be_decision_text(g, v->body, sizeof(v->body));
    act(v, A_DECIDE, 0, "%s", be_decision_option(g, 0));
    act(v, A_DECIDE, 1, "%s", be_decision_option(g, 1));
}

/* ------------------------------------------------------------------ */
void bev_init(bev_nav_t *nav)
{
    memset(nav, 0, sizeof(*nav));
    nav->scr[0] = BEV_WORLD;
    nav->speed = 2;
    nav->bright = 80;
    nav->volume = 50;
    nav->autosleep = 2;
}

static bev_screen_t top(const bev_nav_t *nav) { return nav->scr[nav->depth]; }

const char *bev_help_text(int s)
{
    switch (s) {
    case BEV_WORLD:
        return "THE MAP\nArrows: pick a city, a colony or your realm\nEnter: open it      Tab: next place\n"
               "Spacebar: pause      1 2 3: speed      Esc: leave\n\nRight: your people, army and food a month.\n"
               "#1 = best of all nations. Red border: war.";
    case BEV_TOWN:
        return "A TOWN\nDown / Up: meet its people one by one\nEnter on the town: what the city works on\n"
               "Enter on a person: help, follow, title\nEsc: back to the map";
    case BEV_CONFIRM_NEW:
        return "A NEW WORLD\nUp / Down: move\nLeft / Right on Era, Map, Rivals: change\nEnter on Begin: start it\n\n"
               "Every era (Space, Dragons, Sail, After the Fall) has its own words, raids and story.";
    case BEV_COLONY:
        return "COLONY ORDERS\nUp / Down: pick an order\nEnter: do it (cost on the right)\n"
               "Grey: not possible now, see why below\nEvacuate needs Enter twice\nEsc: the colony";
    case BEV_SETTLERS:
        return "SETTLERS\nThe colonists we know by name.\nEach one works a dome job: botanists grow food, "
               "ice miners water, engineers and pilots air.\nEnter on a person: their menu";
    case BEV_CITY_MENU: case BEV_PERSON_MENU:
        return "A MENU\nUp / Down: move\nEnter: choose\nEsc: back to the town";
    case BEV_REALM:
        return "YOUR REALM: 4 TABS\nLeft / Right or 1-4: change tab\n(Goal, Realm, Rivals, More)\n"
               "Up / Down: move      Enter: choose\nSpace row says GO: Enter launches\nEsc: the map";
    case BEV_DECISION:
        return "A DECISION\nThe world waits for your answer.\nUp / Down: pick an answer\nEnter: decide";
    case BEV_RESEARCH:
        return "SCIENCE\nEnter on a science: your scholars learn it,\nand first everything it needs.\n"
               "Yellow: your aim. Grey: more steps away.\nEnter on the aim again: back to the road to Mars.";
    case BEV_LAWS:
        return "LAWS\nUp to three at a time. Most of them help one\nthing and hurt another.\nEnter: pass or repeal a law";
    case BEV_BUILD:
        return "BUILD\nCities build by themselves. Here you choose\nand pay at once: g is gold, m is metal.\nThe number is the level, 9 is the top.";
    case BEV_WORKS:
        return "GREAT WORKS\nEight wonders, each only once in the world.\nA work takes 30 months and is paid monthly.\n"
               "Rivals build too: whoever is first keeps it.\nTake the city and its wonder is yours.";
    case BEV_CHART:
        return "CHARTS\nLeft / Right: people, army, science, cities\nOne line for each nation, one dot a year.\nEsc: back";
    default:
        return "Up / Down: move      Left / Right: page\nEnter: choose\nEsc: go back\nSpacebar: pause      1 2 3: speed";
    }
}

static void build_view(bev_nav_t *nav, const be_game_t *g, bev_view_t *v);

// every screen speaks the words of the world's era (rocket -> dragon, Mars -> Skyhold)
void bev_build(bev_nav_t *nav, const be_game_t *g, bev_view_t *v)
{
    build_view(nav, g, v);
    if (g->era == BE_ERA_SPACE || v->screen == BEV_CONFIRM_NEW) return;
    int e = g->era;
    be_era_text(e, v->title, sizeof(v->title));
    be_era_text(e, v->body, sizeof(v->body));
    be_era_text(e, v->help, sizeof(v->help));
    for (int i = 0; i < 4; i++) be_era_text(e, v->info[i], sizeof(v->info[i]));
    for (int i = 0; i < v->n_rows; i++) {
        be_era_text(e, v->rows[i].text, sizeof(v->rows[i].text));
        be_era_text(e, v->rows[i].value, sizeof(v->rows[i].value));
        be_era_text(e, v->rows[i].hint, sizeof(v->rows[i].hint));
    }
}

// screens that cover whatever was open and must be answered
static bool is_modal(int s) { return s == BEV_DECISION || s == BEV_GAMEOVER || s == BEV_ENDING; }

static void build_view(bev_nav_t *nav, const be_game_t *g, bev_view_t *v)
{
    memset(v, 0, sizeof(*v));
    v->cur_x = v->cur_y = -1;
    bev_screen_t s = top(nav);
    int arg = nav->arg[nav->depth];
    if (g->game_over && s != BEV_RUNS) s = BEV_GAMEOVER;
    else if (g->decision != BE_D_NONE && !g->game_over) s = BEV_DECISION;
    else if (g->ext.ended == 1 && s != BEV_RUNS && s != BEV_CONFIRM_NEW) s = BEV_ENDING;
    // a person or city can vanish while its menu is open
    if (((s == BEV_PERSON_MENU || s == BEV_PERSON_DECIDE) && !g->cit[arg].used) || ((s == BEV_TOWN || s == BEV_CITY_MENU || s == BEV_COLONY || s == BEV_SETTLERS || s == BEV_BUILD || (s == BEV_WORKS && arg != BEV_ANY_CITY)) && !g->city[arg].used)) {
        nav->depth = 0;
        s = BEV_WORLD;
    }
    if (s == BEV_BUILD && (g->city[arg].owner != BE_PLAYER)) { nav->depth = 0; s = BEV_WORLD; }   // the city fell
    v->screen = s;
    if (s != BEV_ENDING && s != BEV_RUNS && !((nav->help_seen >> s) & 1u)) {   // first visit: show how this screen works
        nav->help_seen |= 1u << s;
        nav->help_open = true;
        nav->settings_changed = true;
    }
    if (nav->help_open) snprintf(v->help, sizeof(v->help), "%s\n\nPress any key", bev_help_text(s));
    v->sel = is_modal(s) ? nav->sel[BEV_DEPTH - 1] : nav->sel[nav->depth];
    switch (s) {
    case BEV_WORLD: build_world(g, v); nav->sel[nav->depth] = (int16_t)v->sel; return;
    case BEV_TOWN: build_town(g, v, arg); nav->sel[nav->depth] = (int16_t)v->sel; return;
    case BEV_CITY_MENU: build_city_menu(g, v, arg); break;
    case BEV_COLONY: build_colony(g, nav, v, arg); break;
    case BEV_SETTLERS: build_settlers(g, v, arg); break;
    case BEV_HEROES: build_heroes(g, v); break;
    case BEV_PERSON_MENU: build_person_menu(g, v, arg); break;
    case BEV_REALM: build_realm(nav, g, v, arg); break;
    case BEV_RESEARCH: build_research(g, v); break;
    case BEV_LAWS: build_laws(g, v); break;
    case BEV_BUILD: build_build(g, v, arg); break;
    case BEV_WORKS: build_works(g, v, arg); break;
    case BEV_CHART: build_chart(g, v, arg); break;
    case BEV_FAMILIES: build_families(g, v); break;
    case BEV_RIVAL: build_rival(g, v, arg); break;
    case BEV_CHRONICLE: build_chronicle(g, v); break;
    case BEV_ACHIEVEMENTS: build_achievements(g, v); break;
    case BEV_PERSON_DECIDE: build_person_decide(g, v, arg); break;
    case BEV_SETTINGS: build_settings(nav, v); break;
    case BEV_HELP: build_help(v); break;
    case BEV_CONFIRM_NEW: {
        snprintf(v->title, sizeof(v->title), "A new world");
        snprintf(v->body, sizeof(v->body), "Left / Right changes a row. This world and its people will be lost.");
        static const char *const lbl[3] = { "Era", "Map", "Rivals" };
        for (int k = 0; k < 3; k++) {
            int o = nav->new_opt[k];
            bev_row_t *r = act(v, A_NEWOPT, k, "%s: %s", lbl[k], k == 0 ? be_era_name(o) : k == 1 ? be_map_kind_name(o) : be_rival_kind_name(o));
            snprintf(r->value, sizeof(r->value), "change");
            snprintf(r->hint, sizeof(r->hint), "%s", k == 0 ? be_era_desc(o) : k == 1 ? be_map_kind_desc(o) : be_rival_kind_desc(o));
        }
        bev_row_t *r = act(v, A_NEW_YES, 0, "Begin this world");
        r->color = BEV_C_BAD;
        snprintf(r->hint, sizeof(r->hint), "%s, %s, %s rivals", be_era_name(nav->new_opt[0]), be_map_kind_name(nav->new_opt[1]),
                 be_rival_kind_name(nav->new_opt[2]));
        back_row(v);
        break;
    }
    case BEV_DECISION: build_decision(g, v); break;
    case BEV_ENDING: build_ending(nav, g, v); break;
    case BEV_RUNS: build_runs(nav, v); break;
    case BEV_GAMEOVER:
        snprintf(v->title, sizeof(v->title), "The end of an age");
        snprintf(v->body, sizeof(v->body), "Your civilization has fallen in %d. Final score %d%s. The chronicle remembers.",
                 g->year, be_final_score(g), bev_run_rank(nav, (uint32_t)be_final_score(g)) ? ", a best run" : "");
        act(v, A_NEW_YES, 0, "Begin a new world");
        act(v, A_OPEN, OPEN(BEV_RUNS, 0), "Best runs");
        break;
    default: break;
    }
    // keep the selection on a selectable row
    if (v->n_rows == 0) { v->sel = -1; return; }
    if (v->sel < 0) v->sel = 0;
    if (v->sel >= v->n_rows) v->sel = v->n_rows - 1;
    if (v->rows[v->sel].kind != BEV_ROW_ACTION) {
        int found = -1;
        for (int i = v->sel; i < v->n_rows && found < 0; i++) if (v->rows[i].kind == BEV_ROW_ACTION) found = i;
        for (int i = v->sel; i >= 0 && found < 0; i--) if (v->rows[i].kind == BEV_ROW_ACTION) found = i;
        v->sel = found;
    }
    if (!is_modal(s) && v->sel >= 0) nav->sel[nav->depth] = (int16_t)v->sel;
}

static void push(bev_nav_t *nav, bev_screen_t s, int arg)
{
    if (nav->depth >= BEV_DEPTH - 2) return;
    nav->depth++;
    nav->scr[nav->depth] = s;
    nav->arg[nav->depth] = (int16_t)arg;
    nav->sel[nav->depth] = 0;
}
static void pop(bev_nav_t *nav) { if (nav->depth > 0) nav->depth--; }

static int s_era;          // era of the world the last key acted on

static void say(bev_nav_t *nav, const char *msg, bool ok)
{
    snprintf(nav->toast, sizeof(nav->toast), "%s", msg ? msg : "");
    be_era_text(s_era, nav->toast, sizeof(nav->toast));
    nav->sfx = ok ? BEV_SFX_OK : BEV_SFX_DENY;
}

static int16_t s_armed;   // evacuation armed before this key

static void activate(bev_nav_t *nav, be_game_t *g, const bev_row_t *r)
{
    int16_t armed = s_armed;
    const char *msg = NULL;
    bool ok;
    switch (r->act) {
    case A_OPEN:
        if ((r->arg >> 8) == BEV_CONFIRM_NEW) { nav->new_opt[0] = g->era; nav->new_opt[1] = g->map_kind; nav->new_opt[2] = g->rival_kind; }
        push(nav, (bev_screen_t)(r->arg >> 8), r->arg & 0xFF); nav->sfx = BEV_SFX_OK; break;
    case A_NEWOPT: {
        static const uint8_t cnt[3] = { BE_ERA_COUNT, BE_MAPK_COUNT, BE_RIV_COUNT };
        nav->new_opt[r->arg] = (uint8_t)((nav->new_opt[r->arg] + 1) % cnt[r->arg]);
        nav->sfx = BEV_SFX_MOVE;
        break;
    }
    case A_BACK: pop(nav); nav->sfx = BEV_SFX_BACK; break;
    case A_FOCUS: ok = be_act_focus(g, r->arg, &msg); say(nav, msg, ok); break;
    case A_ATTACK:
        ok = be_act_attack(g, r->arg, &msg); say(nav, msg, ok);
        if (ok) { nav->sfx = BEV_SFX_WAR; if (g->city[r->arg].owner == BE_PLAYER) pop(nav); }
        break;
    case A_GIFT: ok = be_act_diplo(g, r->arg, 0, &msg); say(nav, msg, ok); break;
    case A_WAR: ok = be_act_diplo(g, r->arg, 3, &msg); say(nav, msg, ok); if (ok) nav->sfx = BEV_SFX_WAR; break;
    case A_PEACE: ok = be_act_diplo(g, r->arg, 4, &msg); say(nav, msg, ok); break;
    case A_HELP: ok = be_act_help(g, r->arg, &msg); say(nav, msg, ok); break;
    case A_FOLLOW: ok = be_act_care(g, r->arg, 4, &msg); say(nav, msg, ok); break;
    case A_TITLE: ok = be_act_appoint(g, nav->arg[nav->depth], r->arg, &msg); say(nav, msg, ok); break;
    case A_PERSON: ok = be_act_person(g, nav->arg[nav->depth], r->arg, &msg); say(nav, msg, ok); break;
    case A_COLONY: {
        int ci = nav->arg[nav->depth];
        if (r->arg == BE_C_EVACUATE && be_colony_can(g, ci, BE_C_EVACUATE, NULL) && armed != ci + 1) {
            nav->armed = (int16_t)(ci + 1);
            say(nav, "Enter again to evacuate", true);
            break;
        }
        ok = be_act_colony(g, ci, r->arg, &msg); say(nav, msg, ok);
        if (ok && r->arg == BE_C_EVACUATE) { nav->depth = 0; nav->sfx = BEV_SFX_WAR; }
        else if (ok && r->arg != BE_C_PRIORITY) nav->sfx = BEV_SFX_SPACE;
        break;
    }
    case A_STUDY: ok = be_act_goal(g, r->arg, &msg); say(nav, msg, ok); nav->sel[nav->depth] = 0; break;
    case A_LAW: ok = be_act_toggle_law(g, r->arg, &msg); say(nav, msg, ok); break;
    case A_BUILD: ok = be_act_build(g, nav->arg[nav->depth], r->arg, &msg); say(nav, msg, ok); break;
    case A_WORK: ok = be_act_wonder(g, works_city(g, nav->arg[nav->depth]), r->arg, &msg); say(nav, msg, ok); if (ok) nav->sel[nav->depth] = 0; break;
    case A_RUSH: ok = be_act_rush_wonder(g, &msg); say(nav, msg, ok); if (ok && !g->ext2.work[0]) nav->sfx = BEV_SFX_FANFARE; break;
    case A_RECRUIT: ok = be_act_recruit(g, &msg); say(nav, msg, ok); break;
    case A_PACT: ok = be_act_diplo(g, r->arg, 1, &msg); say(nav, msg, ok); break;
    case A_ALLY: ok = be_act_diplo(g, r->arg, 2, &msg); say(nav, msg, ok); break;
    case A_CHART: nav->arg[nav->depth] = (int16_t)((nav->arg[nav->depth] + 1) % BE_H_COUNT); nav->sfx = BEV_SFX_MOVE; break;
    case A_SPACE:
        ok = be_act_space(g, &msg); say(nav, msg, ok);
        if (ok && g->launch_fx) nav->sfx = BEV_SFX_LAUNCH;
        break;
    case A_DECIDE: ok = be_act_decide(g, r->arg, &msg); say(nav, msg, ok); if (ok && (!msg || !strcmp(msg, "Done"))) nav->toast[0] = 0; break;
    case A_TAB: nav->arg[nav->depth] = (int16_t)((nav->arg[nav->depth] + 1) & 3); nav->sel[nav->depth] = 0; nav->sfx = BEV_SFX_MOVE; break;
    case A_SPEED: nav->speed = (nav->speed + 1) & 3; nav->settings_changed = true; nav->sfx = BEV_SFX_OK; break;
    case A_BRIGHT: nav->bright = nav->bright >= 100 ? 20 : nav->bright + 20; nav->settings_changed = true; nav->sfx = BEV_SFX_OK; break;
    case A_VOLUME: nav->volume = nav->volume >= 80 ? 0 : nav->volume + 20; nav->settings_changed = true; nav->sfx = BEV_SFX_OK; break;
    case A_ASLEEP: nav->autosleep = (nav->autosleep + 1) % 3; nav->settings_changed = true; nav->sfx = BEV_SFX_OK; break;
    case A_SAVE: nav->cmd = BEV_CMD_SAVE; nav->sfx = BEV_SFX_OK; break;
    case A_SLEEP: nav->cmd = BEV_CMD_SLEEP; break;
    case A_LEAVE: nav->cmd = BEV_CMD_LEAVE; break;
    case A_KEEP: g->ext.ended = 2; nav->sfx = BEV_SFX_OK; break;
    case A_ENDNEW:
        g->ext.ended = 2;
        nav->new_opt[0] = g->era; nav->new_opt[1] = g->map_kind; nav->new_opt[2] = g->rival_kind;
        nav->depth = 0; push(nav, BEV_CONFIRM_NEW, 0); nav->sfx = BEV_SFX_OK; break;
    case A_NEW_YES: nav->cmd = BEV_CMD_NEW; nav->depth = 0; nav->sel[0] = 0; nav->sfx = BEV_SFX_OK; break;
    default: break;
    }
}

/* ------------------------------------------------------------------ */
/* keyboard                                                            */
/* ------------------------------------------------------------------ */
// where a world item is on the map, in half tiles; the realm (item -1) has no place
static void item_pos(const be_game_t *g, int it, int *x, int *y)
{
    const be_city_t *c = &g->city[it];
    if (c->site == BE_SITE_EARTH) { *x = c->x * 2 + 1; *y = c->y * 2 + 1; }
    else { *x = 57; *y = c->site == BE_SITE_MOON ? 2 : 7; }        // the Moon and Mars in the corner
}

// The nearest place in the direction of an arrow. Your realm is the panel right of the map.
static int world_step(const be_game_t *g, const int16_t *items, int n, int sel, int key)
{
    int dx = key == BEV_KEY_LEFT ? -1 : key == BEV_KEY_RIGHT ? 1 : 0;
    int dy = key == BEV_KEY_UP ? -1 : key == BEV_KEY_DOWN ? 1 : 0;
    int x = BE_MAP_W * 2 + 8, y = BE_MAP_H;
    if (items[sel] < 0) { if (!dx) return (sel + dy + n) % n; }    // from the realm, up and down walk the list
    else item_pos(g, items[sel], &x, &y);
    int best = -1, bd = 1 << 30;
    for (int i = 0; i < n; i++) {
        if (i == sel || items[i] < 0) continue;
        int ix, iy;
        item_pos(g, items[i], &ix, &iy);
        int along = (ix - x) * dx + (iy - y) * dy, side = (ix - x) * dy + (iy - y) * dx;
        if (side < 0) side = -side;
        if (along <= 0) continue;                                  // only what lies that way
        int d = along + side + (side > along ? 1000 : 0);          // more sideways than ahead: only when nothing else is there
        if (d < bd) { bd = d; best = i; }
    }
    if (best >= 0) return best;
    return key == BEV_KEY_RIGHT ? 0 : sel;
}

static void set_speed(bev_nav_t *nav, int speed)
{
    if (speed) nav->last_speed = speed;
    else if (nav->speed) nav->last_speed = nav->speed;
    nav->speed = speed;
    nav->settings_changed = true;
    nav->sfx = BEV_SFX_OK;
}

static int next_action(const bev_view_t *v, int i, int dir)
{
    for (int k = 0; k < v->n_rows; k++) {
        i = (i + dir + v->n_rows) % v->n_rows;
        if (v->rows[i].kind == BEV_ROW_ACTION) break;
    }
    return i;
}

// Left / Right on a row that holds a value. Returns false when the row has none.
static bool change_value(bev_nav_t *nav, be_game_t *g, const bev_row_t *r, int dir)
{
    static const uint8_t cnt[3] = { BE_ERA_COUNT, BE_MAPK_COUNT, BE_RIV_COUNT };
    switch (r->act) {
    case A_NEWOPT: nav->new_opt[r->arg] = (uint8_t)((nav->new_opt[r->arg] + dir + cnt[r->arg]) % cnt[r->arg]); break;
    case A_CHART: nav->arg[nav->depth] = (int16_t)((nav->arg[nav->depth] + dir + BE_H_COUNT) % BE_H_COUNT); nav->sfx = BEV_SFX_MOVE; return true;
    case A_SPEED: set_speed(nav, (nav->speed + dir + 4) & 3); break;
    case A_BRIGHT: nav->bright += dir * 20; if (nav->bright > 100) nav->bright = 100; if (nav->bright < 20) nav->bright = 20; break;
    case A_VOLUME: nav->volume += dir * 20; if (nav->volume > 100) nav->volume = 100; if (nav->volume < 0) nav->volume = 0; break;
    case A_ASLEEP: nav->autosleep = (nav->autosleep + dir + 3) % 3; break;
    case A_FOCUS: case A_COLONY: if (dir > 0 && (r->act == A_FOCUS || r->arg == BE_C_PRIORITY)) { activate(nav, g, r); return true; } return false;
    default: return false;
    }
    if (r->act != A_NEWOPT) nav->settings_changed = true;
    nav->sfx = BEV_SFX_MOVE;
    return true;
}

void bev_key(bev_nav_t *nav, be_game_t *g, int key)
{
    static bev_view_t v;
    nav->sfx = BEV_SFX_NONE;
    s_armed = nav->armed;
    s_era = g->era;
    nav->armed = 0;
    bev_build(nav, g, &v);
    bool modal = is_modal(v.screen);
    int dsel = nav->sel[nav->depth];

    if (nav->help_open) {   // any key closes the help popup
        nav->help_open = false;
        nav->sfx = BEV_SFX_BACK;
        return;
    }
    if (v.screen == BEV_REALM && key >= BEV_KEY_1 && key <= BEV_KEY_4) {
        nav->arg[nav->depth] = (int16_t)(key - BEV_KEY_1);
        nav->sel[nav->depth] = 0;
        nav->sfx = BEV_SFX_MOVE;
        return;
    }
    switch (key) {          // keys that work on every screen
    case BEV_KEY_HELP: nav->help_open = true; nav->sfx = BEV_SFX_OK; return;
    case BEV_KEY_PAUSE:
        if (nav->speed) set_speed(nav, 0);
        else set_speed(nav, nav->last_speed ? nav->last_speed : 2);
        return;
    case BEV_KEY_1: case BEV_KEY_2: case BEV_KEY_3: set_speed(nav, key - BEV_KEY_1 + 1); return;
    case BEV_KEY_4: return;
    case BEV_KEY_SLEEP: nav->cmd = BEV_CMD_SLEEP; return;
    case BEV_KEY_BACK:
        if (!modal && nav->depth) { pop(nav); nav->sfx = BEV_SFX_BACK; }
        else nav->cmd = BEV_CMD_QUIT;                              // the app asks for a second Esc
        return;
    case BEV_KEY_MAP: case BEV_KEY_REALM:
        if (modal) return;
        nav->depth = 0;
        if (key == BEV_KEY_REALM) push(nav, BEV_REALM, 0);
        nav->sfx = BEV_SFX_OK;
        return;
    default: break;
    }
    if (v.screen == BEV_WORLD || v.screen == BEV_TOWN) {
        int16_t items[BE_CITIES + 2], res[BE_CITIZENS];
        bool world = v.screen == BEV_WORLD;
        int n = world ? world_items(g, items) : bev_residents(g, v.scene_city, res, BE_CITIZENS) + 2;
        if (key == BEV_KEY_OK) {
            if (world) {
                int it = items[v.sel];
                if (it < 0) push(nav, BEV_REALM, 0);
                else push(nav, BEV_TOWN, it);
            } else if (v.town_back) {
                pop(nav);
                nav->sfx = BEV_SFX_BACK;
                return;
            } else if (v.focus >= 0) {
                push(nav, BEV_PERSON_MENU, v.focus);
            } else {
                push(nav, BEV_CITY_MENU, v.scene_city);
            }
            nav->sfx = BEV_SFX_OK;
            return;
        }
        if (key == BEV_KEY_TAB) dsel = (dsel + 1) % n;
        else if (world) dsel = world_step(g, items, n, v.sel, key);
        else dsel = (dsel + (key == BEV_KEY_UP || key == BEV_KEY_LEFT ? n - 1 : 1)) % n;
        if (dsel != v.sel) nav->sfx = BEV_SFX_MOVE;
        nav->sel[nav->depth] = (int16_t)dsel;
        return;
    }
    if (v.sel < 0) return;
    if (key == BEV_KEY_OK) {
        if (v.sel < v.n_rows) activate(nav, g, &v.rows[v.sel]);
        if (modal) nav->sel[BEV_DEPTH - 1] = 0;
        return;
    }
    int i = v.sel;
    if (key == BEV_KEY_LEFT || key == BEV_KEY_RIGHT) {
        int dir = key == BEV_KEY_LEFT ? -1 : 1;
        if (change_value(nav, g, &v.rows[v.sel], dir)) return;
        if (v.screen == BEV_REALM) {
            nav->arg[nav->depth] = (int16_t)((nav->arg[nav->depth] + dir) & 3);
            nav->sel[nav->depth] = 0;
            nav->sfx = BEV_SFX_MOVE;
            return;
        }
        if (v.scene_menu || modal) return;
        for (int k = 0; k < 6; k++) {                               // a page, stopping at the ends
            int t = next_action(&v, i, dir);
            if ((dir > 0) != (t > i)) break;
            i = t;
        }
    } else {
        i = next_action(&v, i, key == BEV_KEY_UP ? -1 : 1);
    }
    if (i != v.sel) nav->sfx = BEV_SFX_MOVE;
    if (modal) nav->sel[BEV_DEPTH - 1] = (int16_t)i;
    else nav->sel[nav->depth] = (int16_t)i;
}
