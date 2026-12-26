// Beyond Earth - simulation core. Original code, MIT licence (see the LICENSE file at the repo root).
#include "be_int.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define BE_MAGIC 0x42454152u   // "BEAR"

/* ------------------------------------------------------------------ */
/* random numbers                                                      */
/* ------------------------------------------------------------------ */
static uint32_t rnext(be_game_t *g)
{
    uint32_t x = g->rng ? g->rng : 0x9E3779B9u;
    x ^= x << 13; x ^= x >> 17; x ^= x << 5;
    g->rng = x;
    return x;
}
int rnd(be_game_t *g, int n) { return n <= 1 ? 0 : (int)(rnext(g) % (uint32_t)n); }
bool chance(be_game_t *g, int pct_x10) { return rnd(g, 1000) < pct_x10; } // per-mille
static void tale_text(const be_game_t *g, char *buf, size_t n);
static const char *tale_option(const be_game_t *g, int opt);
static bool tale_decide(be_game_t *g, int opt, const char **msg);
static void tale_order_new(be_game_t *g, int keep);

/* ------------------------------------------------------------------ */
/* static data                                                         */
/* ------------------------------------------------------------------ */
static const char *const k_bld[BE_B_COUNT] = {
    "Farm", "Mine", "Lab", "Market", "Barracks", "Refinery",
    "Habitat", "Oxygen plant", "Ice drill", "Greenhouse", "Solar array",
    "Hospital", "Theatre",
};
static const int16_t k_bld_gold[BE_B_COUNT]  = { 80, 80, 120, 100, 100, 140, 120, 100, 80, 100, 80, 130, 110 };
static const int16_t k_bld_metal[BE_B_COUNT] = { 10,  5, 20, 10, 25, 40, 60, 50, 40, 30, 40, 20, 15 };

typedef struct { const char *name, *desc; int16_t cost; int8_t req1, req2; } tech_def_t;
static const tech_def_t k_tech[BE_T_COUNT] = {
    { "Irrigation",      "Farms +25% food",                 120, -1, -1 },
    { "Medicine",        "Health rises in every city",      140, -1, -1 },
    { "Metallurgy",      "Mines +30% metal",                130, -1, -1 },
    { "Banking",         "Markets +30% gold",               150, -1, -1 },
    { "Education",       "Labs +25% science",               150, -1, -1 },
    { "Tactics",         "Armies fight 25% better",         160, BE_T_METALLURGY, -1 },
    { "Electricity",     "All output +10%",                 300, BE_T_METALLURGY, BE_T_EDUCATION },
    { "Rocketry",        "Rockets, refineries, satellites", 420, BE_T_ELECTRICITY, -1 },
    { "Computing",       "Science +30%, launches safer",    450, BE_T_ELECTRICITY, -1 },
    { "Treaties",        "Relations improve faster",        260, BE_T_BANKING, -1 },
    { "Orbital Station", "Launch success +8%",              560, BE_T_ROCKETRY, -1 },
    { "Life Support",    "Crewed flights, Moon base",       600, BE_T_ROCKETRY, BE_T_MEDICINE },
    { "Lunar Mining",    "Moon mines make rocket fuel",     650, BE_T_LIFE_SUPPORT, -1 },
    { "Nuclear Drive",   "Mars trip 4 months, less fuel",   800, BE_T_ORBITAL, BE_T_COMPUTING },
    { "Mars Habitat",    "Crewed flights to Mars",          900, BE_T_LIFE_SUPPORT, BE_T_NUCLEAR_DRIVE },
    { "Hydroponics",     "Greenhouses +50% food",           520, BE_T_IRRIGATION, BE_T_LIFE_SUPPORT },
    { "Terraforming",    "Colony oxygen +40%, mood up",    1300, BE_T_MARS_HABITAT, BE_T_HYDROPONICS },
    { "Fusion Power",    "Power x2, all output +15%",      1400, BE_T_COMPUTING, BE_T_NUCLEAR_DRIVE },
    { "Genetics",        "Food +20%, healthier people",     700, BE_T_MEDICINE, BE_T_COMPUTING },
    { "Robotics",        "Metal +30%, buildings cheaper",   650, BE_T_COMPUTING, BE_T_METALLURGY },
    { "Asteroid Mining", "Fuel and metal from space",       900, BE_T_ORBITAL, BE_T_ROBOTICS },
    { "Space Elevator",  "Rockets cost half, build fast",  1500, BE_T_ORBITAL, BE_T_FUSION },
};

static const char *const k_law[BE_L_COUNT] = {
    "Conscription", "High Taxes", "Rationing", "Science Mandate", "Free Trade",
    "Space Act", "Healthcare", "Open Borders",
};
static const char *const k_law_desc[BE_L_COUNT] = {
    "Army grows 2x, mood -8",
    "Gold +40%, mood -10",
    "Food use -25%, mood -6",
    "Science +30%, gold -15%",
    "Pacts and markets pay more",
    "Rockets build faster, fuel +50%",
    "Health +10, gold -10%",
    "More migrants, mood +3",
};
static const char *const k_role[BE_R_COUNT] = { "Farmer", "Miner", "Scholar", "Merchant", "Soldier", "Astronaut" };
static const char *const k_mission[BE_M_COUNT] = { "Satellite", "Moon crew", "Mars crew", "Moon cargo", "Mars cargo" };
static const char *const k_title[5] = { "", "Governor", "General", "Chief Scientist", "Flight Commander" };
static const char *const k_site[3] = { "Earth", "Moon", "Mars" };
static const char *const k_month[12] = { "Jan","Feb","Mar","Apr","May","Jun","Jul","Aug","Sep","Oct","Nov","Dec" };

static const char *const k_nation_names[BE_NATIONS] = { "Solaran Union", "Kesh Dominion", "Tarvo League", "Isrene Realm" };
static const char *const k_city_a[] = { "Nor","Vel","Ash","Kor","Bel","Tam","Sol","Rin","Ost","Cal","Dra","Eri","Hal","Ven","Mira","Quel" };
static const char *const k_city_b[] = { "haven","ford","mere","port","gate","holm","dale","ridge","wick","stead","burg","ton" };
static const char *const k_fam_a[] = { "Ar","Bel","Cor","Dun","Ell","Fen","Gar","Hol","Ivo","Jas","Kal","Lor","Mor","Nev","Oka","Pell","Quin","Ros","Sav","Tor","Ulm","Var","Wen","Yar" };
static const char *const k_fam_b[] = { "ane","ford","ley","sen","ova","ari","ton","dez","mir","ett","ock","ius" };
static const char *const k_first[] = { "Ada","Bo","Cyra","Dev","Esi","Finn","Gala","Hiro","Ines","Jon","Kaya","Lev","Mira","Nils","Oona","Pax",
                                       "Rhea","Sami","Tova","Ugo","Vera","Wren","Xan","Yuki","Zara","Omar","Lina","Teo","Nia","Arlo","Suri","Kofi" };
#define NELEM(a) ((int)(sizeof(a) / sizeof((a)[0])))
const char *random_name(be_game_t *g) { return k_first[rnd(g, NELEM(k_first))]; }

const char *be_building_name(int b) { return (b >= 0 && b < BE_B_COUNT) ? k_bld[b] : "?"; }
const char *be_tech_name(int t) { return (t >= 0 && t < BE_T_COUNT) ? k_tech[t].name : "?"; }
const char *be_tech_desc(int t) { return (t >= 0 && t < BE_T_COUNT) ? k_tech[t].desc : ""; }
int be_tech_cost(int t) { return (t >= 0 && t < BE_T_COUNT) ? k_tech[t].cost * 7 : 0; }
const char *be_law_name(int l) { return (l >= 0 && l < BE_L_COUNT) ? k_law[l] : "?"; }
const char *be_law_desc(int l) { return (l >= 0 && l < BE_L_COUNT) ? k_law_desc[l] : ""; }
const char *be_role_name(int r) { return (r >= 0 && r < BE_R_COUNT) ? k_role[r] : "Child"; }
const char *be_mission_name(int m) { return (m >= 0 && m < BE_M_COUNT) ? k_mission[m] : "?"; }
const char *be_title_name(int t) { return (t >= 0 && t < 5) ? k_title[t] : ""; }
const char *be_site_name(int s) { return (s >= 0 && s < 3) ? k_site[s] : "?"; }
const char *be_month_name(int m) { return k_month[clampi(m, 0, 11)]; }

const char *be_trait_name(const be_citizen_t *c, int idx)
{
    static const char *const t[16] = {
        "Dreams of the stars", "Loves the sea", "Quick to laugh", "Stubborn as stone",
        "Collects old maps", "Sings while working", "Afraid of the dark", "Never forgets a face",
        "A restless wanderer", "Kind to strangers", "Hungry for glory", "Quietly brave",
        "Tells tall tales", "Up before the sun", "Keeps to themselves", "Fond of feasts",
    };
    int k = c->trait ? c->trait - 1 : (c->first[0] + idx) % 16;
    return t[k & 15];
}

const char *be_activity(const be_game_t *g, int i)
{
    const be_citizen_t *c = &g->cit[i];
    if (c->health < 30) return "Unwell, resting";
    if (c->food < 25) return "Hungry";
    if (c->mood < 25) return "Unhappy";
    if (c->age < 16) return "Playing near home";
    if (g->city[c->city].site != BE_SITE_EARTH) {
        static const char *const d[BE_R_COUNT] = { "In the greenhouse", "Cutting ice", "Experimenting",
                                                   "Keeping the stores", "Fixing the air", "Flying the shuttle" };
        return d[c->role < BE_R_COUNT ? c->role : 0];
    }
    if (c->title == 1) return "Governing the town";
    if (c->title == 2) return "Inspecting the troops";
    if (c->title == 3) return "Leading the research";
    static const char *const r[BE_R_COUNT] = { "Tending the fields", "Digging in the mine", "Studying at the lab",
                                               "At the market", "At the barracks", "Training for space" };
    return r[c->role < BE_R_COUNT ? c->role : 0];
}

bool be_tech_available(const be_game_t *g, int t)
{
    if (t < 0 || t >= BE_T_COUNT || be_has_tech(g, t)) return false;
    const tech_def_t *d = &k_tech[t];
    if (d->req1 >= 0 && !be_has_tech(g, d->req1)) return false;
    if (d->req2 >= 0 && !be_has_tech(g, d->req2)) return false;
    return true;
}

/* ------------------------------------------------------------------ */
/* log                                                                 */
/* ------------------------------------------------------------------ */
void be_log(be_game_t *g, int kind, const char *fmt, ...)
{
    be_log_t *e = &g->log[g->log_head];
    e->year = g->year;
    e->month = g->month;
    e->kind = (uint8_t)kind;
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(e->text, sizeof(e->text), fmt, ap);
    va_end(ap);
    be_era_text(g->era, e->text, sizeof(e->text));
    g->log_head = (uint8_t)((g->log_head + 1) % BE_LOG);
    if (g->log_count < BE_LOG) g->log_count++;
    g->log_total++;
}

const be_log_t *be_log_get(const be_game_t *g, int i)
{
    if (i < 0 || i >= g->log_count) return NULL;
    int idx = (g->log_head - 1 - i + BE_LOG * 2) % BE_LOG;
    return &g->log[idx];
}


/* ------------------------------------------------------------------ */
/* world map                                                           */
/* ------------------------------------------------------------------ */
static int lat_hash(uint32_t seed, int x, int y)
{
    uint32_t h = seed ^ ((uint32_t)x * 374761393u) ^ ((uint32_t)y * 668265263u);
    h = (h ^ (h >> 13)) * 1274126177u;
    h ^= h >> 16;
    return (int)(h & 255);
}
static int vnoise(uint32_t seed, int x, int y, int cell)
{
    int gx = x / cell, gy = y / cell, fx = (x % cell) * 256 / cell, fy = (y % cell) * 256 / cell;
    int a = lat_hash(seed, gx, gy), b = lat_hash(seed, gx + 1, gy);
    int c = lat_hash(seed, gx, gy + 1), d = lat_hash(seed, gx + 1, gy + 1);
    int top = a + (b - a) * fx / 256, bot = c + (d - c) * fx / 256;
    return top + (bot - top) * fy / 256;
}
static int height_at(uint32_t seed, int x, int y)
{
    int h = (vnoise(seed, x * 4 + 3, y * 4 + 3, 28) * 2 + vnoise(seed ^ 0x5bd1e995u, x * 4, y * 4, 13)) / 3;
    // oceans around the map edges
    int ex = x < BE_MAP_W - 1 - x ? x : BE_MAP_W - 1 - x;
    int ey = y < BE_MAP_H - 1 - y ? y : BE_MAP_H - 1 - y;
    int e = ex < ey ? ex : ey;
    if (e < 3) h -= (3 - e) * 28;
    return h;
}
static int terrain(const be_game_t *g, int x, int y)
{
    int h = height_at(g->map_seed, x, y) - g->ext4.sea;                                   // ages move the coast
    static const uint8_t sea[BE_MAPK_COUNT] = { 112, 126, 98, 110 };
    int k = g->map_kind < BE_MAPK_COUNT ? g->map_kind : 0, pole = (k == BE_MAPK_FROZEN ? 3 : 1) + (g->ext4.age == BE_AGE_WINTER ? 2 : 0);
    if (h < sea[k]) return BE_TER_SEA;
    if (h < sea[k] + 10) return BE_TER_COAST;
    if (y <= pole || y >= BE_MAP_H - 1 - pole) return BE_TER_SNOW;
    if (h + g->ext4.sea > 172) return BE_TER_HILL;
    int m = vnoise(g->map_seed ^ 0xa5a5a5a5u, x * 4, y * 4, 20);
    if (m < 95) return k == BE_MAPK_FROZEN ? BE_TER_PLAIN : BE_TER_DESERT;
    if (m > 150) return BE_TER_FOREST;
    return BE_TER_PLAIN;
}
int be_terrain(const be_game_t *g, int x, int y)
{
    if (x < 0 || y < 0 || x >= BE_MAP_W || y >= BE_MAP_H) return BE_TER_SEA;
    int t = terrain(g, x, y);
    if (t < BE_TER_PLAIN || t == BE_TER_SNOW)        // a city keeps the ground it stands on
        for (int i = 0; i < BE_CITIES; i++)
            if (g->city[i].used && g->city[i].site == BE_SITE_EARTH && g->city[i].x == x && g->city[i].y == y) return BE_TER_PLAIN;
    return t;
}
const char *be_terrain_name(int t)
{
    static const char *const n[] = { "Ocean", "Shallows", "Plains", "Forest", "Hills", "Desert", "Tundra" };
    return (t >= 0 && t <= BE_TER_SNOW) ? n[t] : "?";
}
static bool settle_ok(const be_game_t *g, int x, int y, int mind, int upto)
{
    int t = be_terrain(g, x, y);
    if (t == BE_TER_SEA || t == BE_TER_COAST || t == BE_TER_SNOW) return false;
    for (int i = 0; i < upto; i++) {
        int dx = g->city[i].x - x, dy = g->city[i].y - y;
        if (dx * dx + dy * dy < mind * mind) return false;
    }
    return true;
}
int be_city_families(const be_game_t *g, int ci)
{
    int k = 0;
    for (int i = 0; i < BE_FAMILIES; i++) k += g->fam[i].used && g->fam[i].city == ci;
    return k;
}
int be_city_citizens(const be_game_t *g, int ci)
{
    int k = 0;
    for (int i = 0; i < BE_CITIZENS; i++) k += g->cit[i].used && g->cit[i].city == ci;
    return k;
}

/* ------------------------------------------------------------------ */
/* helpers                                                             */
/* ------------------------------------------------------------------ */
void make_city_name(be_game_t *g, char *out)
{
    for (int tries = 0; tries < 20; tries++) {
        snprintf(out, BE_NAME, "%s%s", k_city_a[rnd(g, NELEM(k_city_a))], k_city_b[rnd(g, NELEM(k_city_b))]);
        bool dup = false;
        for (int i = 0; i < BE_CITIES; i++)
            if (g->city[i].used && g->city[i].name != out && !strcmp(g->city[i].name, out)) dup = true;
        if (!dup) return;
    }
}
static void make_family_name(be_game_t *g, char *out)
{
    for (int tries = 0; tries < 20; tries++) {
        snprintf(out, BE_NAME, "%s%s", k_fam_a[rnd(g, NELEM(k_fam_a))], k_fam_b[rnd(g, NELEM(k_fam_b))]);
        bool dup = false;
        for (int i = 0; i < BE_FAMILIES; i++)
            if (g->fam[i].used && g->fam[i].name != out && !strcmp(g->fam[i].name, out)) dup = true;
        if (!dup) return;
    }
}

int32_t be_nation_pop(const be_game_t *g, int n)
{
    int32_t p = 0;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == n) p += g->city[i].pop;
    return p;
}
int be_nation_cities(const be_game_t *g, int n)
{
    int k = 0;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == n && g->city[i].site == BE_SITE_EARTH) k++;
    return k;
}
int be_law_count(const be_game_t *g)
{
    int k = 0;
    for (int i = 0; i < BE_L_COUNT; i++) k += be_has_law(g, i);
    return k;
}
static int titled(const be_game_t *g, int title, int city)
{
    for (int i = 0; i < BE_CITIZENS; i++) {
        const be_citizen_t *c = &g->cit[i];
        if (c->used && c->title == title && (city < 0 || c->city == city)) return i;
    }
    return -1;
}
static int title_skill(const be_game_t *g, int title)
{
    int i = titled(g, title, -1);
    return i < 0 ? 0 : g->cit[i].skill;
}
static int ai_tech_bonus(const be_game_t *g, int n, int pts) { return g->nation[n].tech_pts >= pts; }
// does nation n benefit from tech t (AI nations get techs by research points)
static bool ntech(const be_game_t *g, int n, int t)
{
    if (n == BE_PLAYER) return be_has_tech(g, t);
    return ai_tech_bonus(g, n, k_tech[t].cost * 2);
}
static bool nlaw(const be_game_t *g, int n, int l)
{
    if (n == BE_PLAYER) return be_has_law(g, l);
    int p = g->nation[n].personality;
    if (p == 0) return l == BE_L_CONSCRIPTION;
    if (p == 1) return l == BE_L_FREE_TRADE;
    return l == BE_L_SCIENCE;
}

/* ------------------------------------------------------------------ */
/* great works                                                         */
/* ------------------------------------------------------------------ */
static const struct { const char *desc; int8_t tech; int16_t gold, metal; } k_wonder[BE_W_COUNT] = {
    { "Science +20% in all your cities",         BE_T_EDUCATION,    540, 90 },
    { "Gold +20% in all your cities",            BE_T_BANKING,      480, 90 },
    { "Food +20% in all your cities",            BE_T_IRRIGATION,   420, 60 },
    { "Your cities defend 40% better",           BE_T_TACTICS,      480, 210 },
    { "Mood +8 in all your cities",              BE_T_MEDICINE,     600, 120 },
    { "Rockets cost a third less, flights +6%",  BE_T_ROCKETRY,     840, 300 },
    { "Every nation likes you more each month",  BE_T_TREATIES,     660, 120 },
    { "Colonies get air and food every month",   BE_T_LIFE_SUPPORT, 900, 300 },
};
const char *be_wonder_desc(int w) { return (w >= 0 && w < BE_W_COUNT) ? k_wonder[w].desc : ""; }
int be_wonder_tech(int w) { return (w >= 0 && w < BE_W_COUNT) ? k_wonder[w].tech : 0; }
void be_wonder_cost(const be_game_t *g, int w, int32_t *gold, int32_t *metal)
{
    int pct = be_has_tech(g, BE_T_ROBOTICS) ? 80 : 100;
    *gold = k_wonder[w].gold * pct / 100;
    *metal = k_wonder[w].metal * pct / 100;
}
int be_wonder_owner(const be_game_t *g, int w)
{
    int c = g->ext2.wonder_city[w];
    return c && c <= BE_CITIES && g->city[c - 1].used ? g->city[c - 1].owner : -1;
}
bool be_has_wonder(const be_game_t *g, int n, int w) { return be_wonder_owner(g, w) == n; }
int be_city_wonder(const be_game_t *g, int city)
{
    for (int w = 0; w < BE_W_COUNT; w++) if (g->ext2.wonder_city[w] == city + 1) return w;
    return -1;
}
int be_rivals_alive(const be_game_t *g)
{
    int k = 0;
    for (int n = 1; n < BE_NATIONS; n++) k += g->nation[n].alive ? 1 : 0;
    return k;
}

int be_army_cap(const be_game_t *g, int n)
{
    int cap = 0;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == n && g->city[i].site == BE_SITE_EARTH)
            cap += g->city[i].pop / 12 + g->city[i].lvl[BE_B_BARRACKS] * 60;
    return cap;
}

int be_military_strength(const be_game_t *g, int n)
{
    int s = g->nation[n].army;
    int pct = 100 + (ntech(g, n, BE_T_TACTICS) ? 25 : 0);
    if (n == BE_PLAYER) pct += title_skill(g, 2) / 2;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == n) s += g->city[i].lvl[BE_B_BARRACKS] * 30;
    return s * pct / 100;
}

/* ------------------------------------------------------------------ */
/* economy                                                             */
/* ------------------------------------------------------------------ */
static int out_pct(const be_game_t *g, int n)
{
    int p = 100;
    if (ntech(g, n, BE_T_ELECTRICITY)) p += 10;
    if (ntech(g, n, BE_T_FUSION)) p += 15;
    return p;
}

void be_city_flows(const be_game_t *g, int ci, int32_t *food, int32_t *gold, int32_t *sci, int32_t *metal)
{
    const be_city_t *c = &g->city[ci];
    int n = c->owner;
    int op = out_pct(g, n);
    int32_t f = 0, gd = 0, s = 0, m = 0;
    if (c->site == BE_SITE_EARTH) {
        f = 4 + c->lvl[BE_B_FARM] * (g->map_kind == BE_MAPK_FROZEN ? 20 : 24) * (ntech(g, n, BE_T_IRRIGATION) ? 125 : 100) / 100 * op / 100
              * (ntech(g, n, BE_T_GENETICS) ? 120 : 100) / 100 * (be_has_wonder(g, n, BE_W_GARDENS) ? 120 : 100) / 100;
        int use = c->pop / 40;
        if (nlaw(g, n, BE_L_RATIONING)) use = use * 3 / 4;
        if (g->ext4.age == BE_AGE_WINTER) f = f * 3 / 4;
        if (g->ext4.age == BE_AGE_SEAS) f = f * 9 / 10;
        f -= use;
        gd = c->pop / 250 + c->lvl[BE_B_MARKET] * 6 * (ntech(g, n, BE_T_BANKING) ? 130 : 100) / 100
                                              * (nlaw(g, n, BE_L_FREE_TRADE) ? 125 : 100) / 100;
        gd = gd * op / 100;
        if (g->ext4.age == BE_AGE_TRADE) gd = gd * 4 / 3;
        if (nlaw(g, n, BE_L_HIGH_TAXES)) gd = gd * 140 / 100;
        if (be_has_wonder(g, n, BE_W_HARBOUR)) gd = gd * 120 / 100;
        if (n == BE_PLAYER && titled(g, 1, ci) >= 0) gd = gd * 110 / 100;
        m = c->lvl[BE_B_MINE] * 8 * (ntech(g, n, BE_T_METALLURGY) ? 130 : 100) / 100 * op / 100
              * (ntech(g, n, BE_T_ROBOTICS) ? 130 : 100) / 100;
        s = c->pop / 800 + c->lvl[BE_B_LAB] * 5;
    } else {
        // colonies send research and (moon) metal home; their food is local
        s = 2 + c->lvl[BE_B_LAB] * 7;
        m = c->lvl[BE_B_MINE] * 10;
    }
    int sp = 100;
    if (ntech(g, n, BE_T_EDUCATION)) sp += 25;
    if (ntech(g, n, BE_T_COMPUTING)) sp += 30;
    if (nlaw(g, n, BE_L_SCIENCE)) sp += 30;
    if (be_has_wonder(g, n, BE_W_LIBRARY)) sp += 20;
    if (g->ext4.age == BE_AGE_GOLDEN) sp += 20;
    if (n == BE_PLAYER) sp += title_skill(g, 3) / 3;
    s = s * sp / 100 * op / 100;
    if (food) *food = f;
    if (gold) *gold = gd;
    if (sci) *sci = s;
    if (metal) *metal = m;
}

static void kill_citizen(be_game_t *g, int i, const char *why)
{
    be_citizen_t *c = &g->cit[i];
    if (!c->used) return;
    if (why && (c->fav || g->city[c->city].owner == BE_PLAYER))
        be_log(g, BE_LOG_FAMILY, "%s %s %s, aged %d", c->first, g->fam[c->family].name, why, c->age);
    c->used = 0;
    g->died++;
}

// a child born in a colony, from one of the tracked settler families there
static void spaceborn(be_game_t *g, int ci)
{
    int fam = -1;
    for (int i = 0; i < BE_CITIZENS && fam < 0; i++)
        if (g->cit[i].used && g->cit[i].city == ci && g->cit[i].age >= 18) fam = g->cit[i].family;
    if (fam < 0) return;
    int k = new_citizen(g, fam, ci, 0);
    if (k < 0) return;
    g->cit[k].flags |= BE_CF_SPACEBORN;
    be_log(g, BE_LOG_FAMILY, "%s %s is born on %s", g->cit[k].first, g->fam[fam].name, g->city[ci].name);
}

static void colony_step(be_game_t *g, int ci)
{
    be_city_t *c = &g->city[ci];
    bool mars = c->site == BE_SITE_MARS;
    int power = c->lvl[BE_B_SOLAR] * (mars ? 9 : 12) * (be_has_tech(g, BE_T_FUSION) ? 2 : 1);
    int need = c->lvl[BE_B_OXYGEN] * 2 + c->lvl[BE_B_GREENHOUSE] + c->lvl[BE_B_HABITAT];
    c->power = (int16_t)(power - need);
    int eff = need ? clampi(power * 100 / need, 0, 100) : 100;

    int water = c->lvl[BE_B_ICE] * 10 * eff / 100;
    int o2 = c->lvl[BE_B_OXYGEN] * 12 * eff / 100 * (be_has_tech(g, BE_T_TERRAFORMING) ? 140 : 100) / 100;
    int food = c->lvl[BE_B_GREENHOUSE] * 10 * eff / 100 * (be_has_tech(g, BE_T_HYDROPONICS) ? 150 : 100) / 100;
    // the tracked settlers each do their job in the domes
    for (int i = 0; i < BE_CITIZENS; i++) {
        const be_citizen_t *p = &g->cit[i];
        if (!p->used || p->city != ci || p->age < 16 || p->health < 40) continue;
        int b = 2 + p->skill / 25;
        switch (p->role) {
        case BE_R_FARMER: food += b; break;
        case BE_R_MINER: water += b; break;
        case BE_R_SCHOLAR: g->nation[c->owner].science += 1 + p->skill / 40; break;
        case BE_R_MERCHANT: if (chance(g, 300)) c->happy = (uint8_t)clampi(c->happy + 1, 0, 100); break;
        default: o2 += b; break;
        }
    }
    int pop = c->pop;
    int w = c->water + water - c->lvl[BE_B_OXYGEN] * 2 - c->lvl[BE_B_GREENHOUSE] - pop / 2;
    if (w < 0) { o2 = o2 / 2; food = food / 2; w = 0; }
    c->water = (int16_t)clampi(w, 0, 3000);
    int o = c->o2 + o2 - pop;
    int f = c->cfood + food - pop;
    bool ok = o2 >= pop && food >= pop && water >= pop / 2 + c->lvl[BE_B_OXYGEN] * 2 + c->lvl[BE_B_GREENHOUSE];
    c->selfsuff = ok ? (uint8_t)clampi(c->selfsuff + 1, 0, 250) : 0;

    if (o < 0) {
        int lost = (pop + 4) / 5;
        if (lost < 1 && pop > 0) lost = 1;
        c->pop -= lost;
        g->died += (uint32_t)lost;
        be_log(g, BE_LOG_BAD, "Oxygen ran out on %s: %d lost", c->name, lost);
        o = 0;
        for (int i = 0; i < BE_CITIZENS; i++)
            if (g->cit[i].used && g->cit[i].city == ci) g->cit[i].health = (uint8_t)clampi(g->cit[i].health - 30, 0, 100);
    }
    if (f < 0) {
        int lost = (pop + 9) / 10;
        c->pop -= lost;
        g->died += (uint32_t)lost;
        be_log(g, BE_LOG_BAD, "Hunger on %s: %d colonists lost", c->name, lost);
        f = 0;
    }
    c->o2 = (int16_t)clampi(o, 0, 3000);
    c->cfood = (int16_t)clampi(f, 0, 3000);

    int cap = c->lvl[BE_B_HABITAT] * 20;
    int happy = 55 + (be_has_tech(g, BE_T_TERRAFORMING) ? 10 : 0) - (c->pop > cap ? 25 : 0) - (c->power < 0 ? 10 : 0);
    c->happy = (uint8_t)clampi(c->happy + (happy > c->happy ? 2 : -2), 0, 100);
    c->health = (uint8_t)clampi(c->health + ((ok || (c->o2 > c->pop && c->cfood > c->pop)) && c->o2 > 0 ? 1 : -2), 0, 100);  // stores keep people well too
    // slow natural growth once the colony is stable
    if (c->pop > 0 && c->pop < cap && c->selfsuff > 6 && chance(g, c->focus == BE_CP_GROWTH ? 120 : 60)) {
        c->pop++; g->born++;
        if (chance(g, 350)) spaceborn(g, ci);
    }

    // fuel from lunar mines
    if (!mars && be_has_tech(g, BE_T_LUNAR_MINING))
        g->nation[c->owner].fuel += c->lvl[BE_B_MINE] * (c->focus == BE_CP_WORK ? 9 : 6);

    if (c->pop <= 0) {
        c->pop = 0;
        be_log(g, BE_LOG_BAD, "%s has been abandoned", c->name);
        for (int i = 0; i < BE_CITIZENS; i++)
            if (g->cit[i].used && g->cit[i].city == ci) kill_citizen(g, i, "perished with the colony");
        c->used = 0;
        if (g->moon_city == ci + 1) g->moon_city = 0;
        if (g->mars_city == ci + 1) g->mars_city = 0;
    }
}

static void earth_city_step(be_game_t *g, int ci)
{
    be_city_t *c = &g->city[ci];
    int n = c->owner;
    be_nation_t *N = &g->nation[n];
    int32_t f, gd, s, m;
    be_city_flows(g, ci, &f, &gd, &s, &m);
    N->food += f;
    N->gold += gd;
    N->science += s;
    N->metal += m;
    N->fuel += c->lvl[BE_B_REFINERY] * 6 * (nlaw(g, n, BE_L_SPACE_ACT) ? 150 : 100) / 100;
    if (N->army < be_army_cap(g, n)) N->army += c->lvl[BE_B_BARRACKS] * 2 * (nlaw(g, n, BE_L_CONSCRIPTION) ? 2 : 1);

    // happiness and health targets
    int ht = 58 + c->lvl[BE_B_MARKET] * 2 + c->lvl[BE_B_THEATRE] * 3;
    if (nlaw(g, n, BE_L_CONSCRIPTION)) ht -= 8;
    if (nlaw(g, n, BE_L_HIGH_TAXES)) ht -= 10;
    if (nlaw(g, n, BE_L_RATIONING)) ht -= 6;
    if (nlaw(g, n, BE_L_OPEN_BORDERS)) ht += 3;
    if (be_has_wonder(g, n, BE_W_CATHEDRAL)) ht += 8;
    if (N->war) ht -= 6 + clampi(N->war_months / 6, 0, 10);
    if (n == BE_PLAYER && titled(g, 1, ci) >= 0) ht += 5;
    if (N->food <= 0) ht -= 15;
    if (g->ext4.age == BE_AGE_GOLDEN) ht += 10;
    if (n == BE_PLAYER) ht += N->prestige / 40;
    int hl = 60 + (ntech(g, n, BE_T_MEDICINE) ? 12 : 0) + (nlaw(g, n, BE_L_HEALTHCARE) ? 10 : 0) - c->pop / 1000
             + c->lvl[BE_B_HOSPITAL] * 4 + (ntech(g, n, BE_T_GENETICS) ? 5 : 0)
             - (g->ext4.age == BE_AGE_FEVER ? 14 : 0);
    c->happy = (uint8_t)clampi(c->happy + (ht > c->happy ? 1 : ht < c->happy ? -1 : 0) + rnd(g, 3) - 1, 0, 100);
    c->health = (uint8_t)clampi(c->health + (hl > c->health ? 1 : hl < c->health ? -1 : 0), 0, 100);

    if (N->food > 0) {
        int grow = (c->happy + c->health - 60);
        if (nlaw(g, n, BE_L_OPEN_BORDERS)) grow += 15;
        c->pop += c->pop * grow / 24000;
        if (grow > 0) g->born += (uint32_t)(c->pop * grow / 24000);
    } else {
        int lost = c->pop / 40;
        c->pop -= lost;
        g->died += (uint32_t)lost;
        c->health = (uint8_t)clampi(c->health - 3, 0, 100);
    }
    if (c->pop < 50) c->pop = 50;

    if (c->happy < 25) {
        c->unrest++;
        if (c->unrest > 4 && chance(g, 150)) {
            int lost = N->gold / 10;
            N->gold -= lost;
            c->pop -= c->pop / 30;
            if (n == BE_PLAYER) be_log(g, BE_LOG_BAD, "Riots in %s cost %d gold", c->name, lost);
            c->unrest = 0;
        }
    } else if (c->unrest) {
        c->unrest--;
    }
}

/* ------------------------------------------------------------------ */
/* families and citizens                                               */
/* ------------------------------------------------------------------ */
static int player_city_any(be_game_t *g)
{
    int best = -1, bp = -1;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site == BE_SITE_EARTH && g->city[i].pop > bp) {
            bp = g->city[i].pop; best = i;
        }
    return best;
}
int player_city_random(be_game_t *g)
{
    int list[BE_CITIES], k = 0;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site == BE_SITE_EARTH) list[k++] = i;
    return k ? list[rnd(g, k)] : -1;
}

int new_citizen(be_game_t *g, int fam, int city, int age)
{
    for (int i = 0; i < BE_CITIZENS; i++) {
        if (g->cit[i].used) continue;
        be_citizen_t *c = &g->cit[i];
        memset(c, 0, sizeof(*c));
        c->used = 1;
        snprintf(c->first, sizeof(c->first), "%s", k_first[rnd(g, NELEM(k_first))]);
        c->family = (uint8_t)fam;
        c->city = (uint8_t)city;
        c->age = (uint8_t)age;
        c->birth_month = (uint8_t)rnd(g, 12);
        c->role = age >= 16 ? g->fam[fam].trade : 0xFF;
        c->food = (uint8_t)(70 + rnd(g, 25));
        c->health = (uint8_t)(70 + rnd(g, 25));
        c->mood = (uint8_t)(55 + rnd(g, 30));
        c->skill = (uint8_t)(age >= 16 ? 10 + rnd(g, 40) : 0);
        c->trait = (uint8_t)(1 + rnd(g, 16));
        return i;
    }
    return -1;
}

int new_family(be_game_t *g, int city, int trade)
{
    for (int i = 0; i < BE_FAMILIES; i++) {
        if (g->fam[i].used) continue;
        be_family_t *f = &g->fam[i];
        memset(f, 0, sizeof(*f));
        make_family_name(g, f->name);
        f->used = 1;
        f->city = (uint8_t)city;
        f->trade = (uint8_t)trade;
        f->gen = 1;
        f->members = (uint16_t)(3 + rnd(g, 6));
        f->wealth = (int16_t)(20 + rnd(g, 60));
        return i;
    }
    return -1;
}

static void family_step(be_game_t *g, int fi)
{
    be_family_t *f = &g->fam[fi];
    be_city_t *c = &g->city[f->city];
    if (!c->used) { f->used = 0; return; }
    bool mine = c->owner == BE_PLAYER;
    // wealth follows trade and city prosperity
    int earn = (f->trade == BE_R_MERCHANT ? 3 : 1) + (c->happy > 60) - (g->nation[c->owner].food <= 0) * 3;
    f->wealth = (int16_t)clampi(f->wealth + earn + rnd(g, 3) - 1, -50, 2000);
    // births and deaths
    if (chance(g, 25 + c->health / 4)) { f->members++; g->born++; }
    if (f->members > 1 && chance(g, 18 + (100 - c->health) / 3)) f->members--;
    if (f->members >= 14 && chance(g, 80)) {
        int nf = new_family(g, f->city, rnd(g, 3) ? f->trade : rnd(g, BE_R_COUNT - 1));
        if (nf >= 0) {
            char base[BE_NAME];
            memcpy(base, f->name, BE_NAME);
            snprintf(g->fam[nf].name, BE_NAME, "%.9s-%s", base, k_fam_b[rnd(g, NELEM(k_fam_b))]);
            g->fam[nf].members = (uint16_t)(f->members / 2);
            g->fam[nf].gen = (uint8_t)(f->gen + 1);
            f->members = (uint16_t)(f->members - g->fam[nf].members);
            if (mine) be_log(g, BE_LOG_FAMILY, "A new branch: the %s family", g->fam[nf].name);
        }
    }
    if (f->members == 0 || (f->members <= 1 && chance(g, 10))) {
        if (mine) be_log(g, BE_LOG_FAMILY, "The %s line has ended", f->name);
        f->used = 0;
        return;
    }
    if (chance(g, 6)) f->gen++;
    // feuds and marriages
    if (chance(g, 8)) {
        int o = rnd(g, BE_FAMILIES);
        if (o != fi && g->fam[o].used && g->city[g->fam[o].city].owner == c->owner) {
            if (f->feud == o + 1) {
                if (chance(g, 300)) { f->feud = 0; if (mine) be_log(g, BE_LOG_FAMILY, "%s and %s end their feud", f->name, g->fam[o].name); }
            } else if (chance(g, 600)) {
                if (mine) be_log(g, BE_LOG_FAMILY, "A %s weds a %s", f->name, g->fam[o].name);
                f->members++;
            } else {
                f->feud = (uint8_t)(o + 1);
                if (mine) be_log(g, BE_LOG_FAMILY, "Feud between %s and %s", f->name, g->fam[o].name);
            }
        }
    }
    if (f->feud) c->happy = (uint8_t)clampi(c->happy - (chance(g, 300) ? 1 : 0), 0, 100);
    // migration
    if (chance(g, 4)) {
        int to = random_city_of(g, c->owner);
        if (to >= 0 && to != f->city) {
            if (mine) be_log(g, BE_LOG_FAMILY, "The %s family moved to %s", f->name, g->city[to].name);
            f->city = (uint8_t)to;
            for (int i = 0; i < BE_CITIZENS; i++)
                if (g->cit[i].used && g->cit[i].family == fi && g->cit[i].city != to && g->city[g->cit[i].city].site == BE_SITE_EARTH && g->cit[i].title != 1)
                    g->cit[i].city = (uint8_t)to;
        }
    }
    // a child of a big family becomes a notable citizen now and then
    if (f->members >= 4 && chance(g, 8)) {
        int ci = new_citizen(g, fi, f->city, 0);
        if (ci >= 0 && mine) be_log(g, BE_LOG_FAMILY, "%s %s is born in %s", g->cit[ci].first, f->name, g->city[f->city].name);
    }
}

static void citizen_step(be_game_t *g, int i)
{
    be_citizen_t *c = &g->cit[i];
    be_city_t *home = &g->city[c->city];
    if (!home->used) { c->used = 0; g->died++; return; }
    if (home->owner != BE_PLAYER) c->title = 0;
    bool colony = home->site != BE_SITE_EARTH;
    bool fed = colony ? home->cfood > home->pop : g->nation[home->owner].food > 0;
    c->food = (uint8_t)clampi(c->food + (fed ? (c->food < 85 ? 4 : 0) : -6), 0, 100);   // fed people stay fed
    int ht = home->health;
    if (c->food < 20) ht -= 30;
    if (colony && home->o2 <= 0) ht -= 40;
    c->health = (uint8_t)clampi(c->health + (ht > c->health ? 2 : -3), 0, 100);
    int mt = home->happy - 8 + (c->title ? 10 : 0) + (g->fam[c->family].wealth > 100 ? 5 : 0);
    if (c->food < 20) mt -= 20;
    if (g->fam[c->family].feud) mt -= 5;
    c->mood = (uint8_t)clampi(c->mood + (mt > c->mood ? 2 : -3), 0, 100);

    if (g->month == c->birth_month) {
        c->age++;
        if (c->age == 16) {
            c->role = g->fam[c->family].trade;
            c->skill = (uint8_t)(10 + rnd(g, 20));
            if (c->fav || home->owner == BE_PLAYER)
                be_log(g, BE_LOG_FAMILY, "%s %s comes of age as a %s", c->first, g->fam[c->family].name, be_role_name(c->role));
        }
    }
    if (c->age >= 16 && c->mood > 50 && chance(g, 180)) c->skill = (uint8_t)clampi(c->skill + 1, 0, 100);
    if (c->health == 0) { kill_citizen(g, i, "died of illness"); return; }
    int frail = (c->age - 60) * 3 - g->city[c->city].lvl[BE_B_HOSPITAL] * 2;
    if (c->age > 62 && chance(g, frail < 2 ? 2 : frail)) { kill_citizen(g, i, "passed away"); return; }
    // a citizen who is miserable for too long may leave the realm
    if (c->mood < 8 && !c->fav && chance(g, 60)) {
        if (home->owner == BE_PLAYER) be_log(g, BE_LOG_FAMILY, "%s %s emigrated in despair", c->first, g->fam[c->family].name);
        c->used = 0;
    }
}

/* ------------------------------------------------------------------ */
/* war and diplomacy                                                   */
/* ------------------------------------------------------------------ */
void rel_add(be_game_t *g, int a, int b, int d)
{
    if (a == b) return;
    g->nation[a].rel[b] = (int8_t)clampi(g->nation[a].rel[b] + d, -100, 100);
}

void make_peace(be_game_t *g, int a, int b)
{
    g->nation[a].war &= (uint8_t)~(1u << b);
    g->nation[b].war &= (uint8_t)~(1u << a);
    if (!g->nation[a].war) g->nation[a].war_months = 0;
    if (!g->nation[b].war) g->nation[b].war_months = 0;
    rel_add(g, a, b, 25);
    rel_add(g, b, a, 25);
    be_log(g, BE_LOG_GOOD, "Peace: %s and %s", g->nation[a].name, g->nation[b].name);
    if (a == BE_PLAYER || b == BE_PLAYER) { unlock(g, 10); g->ext.attacks = 0; }
}

void declare_war(be_game_t *g, int a, int b)
{
    if ((g->nation[a].war >> b) & 1) return;
    g->nation[a].war |= (uint8_t)(1u << b);
    g->nation[b].war |= (uint8_t)(1u << a);
    g->nation[a].pact &= (uint8_t)~(1u << b); g->nation[b].pact &= (uint8_t)~(1u << a);
    g->nation[a].ally &= (uint8_t)~(1u << b); g->nation[b].ally &= (uint8_t)~(1u << a);
    rel_add(g, b, a, -50);
    be_log(g, BE_LOG_WAR, "WAR: %s attacks %s", g->nation[a].name, g->nation[b].name);
    // allies of the defender join
    for (int k = 0; k < BE_NATIONS; k++) {
        if (k == a || k == b || !g->nation[k].alive) continue;
        if ((g->nation[b].ally >> k) & 1) {
            g->nation[k].war |= (uint8_t)(1u << a);
            g->nation[a].war |= (uint8_t)(1u << k);
            g->nation[k].ally &= (uint8_t)~(1u << a); g->nation[a].ally &= (uint8_t)~(1u << k);
            be_log(g, BE_LOG_WAR, "%s honours its alliance", g->nation[k].name);
        }
        rel_add(g, k, a, -10);
    }
}

void capture_city(be_game_t *g, int ci, int to)
{
    be_city_t *c = &g->city[ci];
    int from = c->owner;
    c->owner = (uint8_t)to;
    if (to == BE_PLAYER) unlock(g, 9);
    c->pop -= c->pop / 10;
    c->happy = 30;
    c->unrest = 0;
    if (c->lvl[BE_B_BARRACKS]) c->lvl[BE_B_BARRACKS]--;
    if (from == BE_PLAYER) g->ext4.lost_to = (uint8_t)(to + 1);
    if (be_nation_cities(g, from) == 0) {
        g->nation[from].alive = 0;
        for (int k = 0; k < BE_NATIONS; k++) {
            g->nation[k].war &= (uint8_t)~(1u << from);
            g->nation[k].pact &= (uint8_t)~(1u << from);
            g->nation[k].ally &= (uint8_t)~(1u << from);
        }
        g->nation[from].war = 0;
        be_log(g, BE_LOG_WAR, "%s has fallen", g->nation[from].name);
        // colonies of a fallen nation pass to the conqueror
        for (int i = 0; i < BE_CITIES; i++)
            if (g->city[i].used && g->city[i].owner == from) g->city[i].owner = (uint8_t)to;
    }
}

/* echoes: a decision comes back years later */
void echo_add(be_game_t *g, int kind, int a, int b, int min_years, int max_years)
{
    for (int i = 0; i < BE_ECHOES; i++) {
        be_echo_t *e = &g->ext.echo[i];
        if (e->kind) continue;
        e->kind = (uint8_t)kind; e->a = (uint8_t)a; e->b = (uint8_t)b;
        e->year = g->year;
        e->due = (uint16_t)(g->months + (uint32_t)(min_years * 12 + rnd(g, (max_years - min_years) * 12 + 1)));
        return;
    }
}

// the defenders of a city: its share of the army, walls and townsfolk, plus help from the rest of the realm
static int32_t defenders(const be_game_t *g, int ci)
{
    const be_city_t *c = &g->city[ci];
    const be_nation_t *D = &g->nation[c->owner];
    int cities = be_nation_cities(g, c->owner);
    int32_t base = D->army / (cities ? cities : 1) + c->lvl[BE_B_BARRACKS] * 60 + c->pop / 30;
    if (cities > 1) base += D->army / 6;   // reinforcements march in from the other cities
    return base;
}
static int attack_bonus(const be_game_t *g, int att)
{
    return 100 + (ntech(g, att, BE_T_TACTICS) ? 25 : 0) + (att == BE_PLAYER ? title_skill(g, 2) / 2 : 0);
}
static int defend_bonus(const be_game_t *g, int def)
{
    return 120 + (ntech(g, def, BE_T_TACTICS) ? 25 : 0) + (def == BE_PLAYER ? title_skill(g, 2) / 2 : 0)
           + (be_has_wonder(g, def, BE_W_FORTRESS) ? 48 : 0);
}
#define LUCK_PCT 10      // storms, ambushes, bad scouting: one attack in ten goes wrong whatever the odds

// chance in percent that strength a beats d when both sides roll 50..150%, after the bad-luck chance
static int win_chance(int64_t a, int64_t d)
{
    if (a <= 0) return 0;
    if (d <= 0) d = 1;
    int win = 0;
    for (int ra = 50; ra <= 150; ra += 5)
        for (int rd = 50; rd <= 150; rd += 5)
            if (a * ra > d * rd) win++;
    return win * (100 - LUCK_PCT) / (21 * 21);
}

static int nearest_city_of(const be_game_t *g, int n, int to)
{
    int best = -1, bd = 1 << 30;
    for (int i = 0; i < BE_CITIES; i++) {
        const be_city_t *c = &g->city[i];
        if (!c->used || c->owner != n || c->site != BE_SITE_EARTH || i == to) continue;
        int dx = c->x - g->city[to].x, dy = c->y - g->city[to].y, dd = dx * dx + dy * dy;
        if (dd < bd) { bd = dd; best = i; }
    }
    return best;
}

// remember a battle so the map can show the march and the fire
static void battle_fx(be_game_t *g, int att, int ci, bool win)
{
    int from = nearest_city_of(g, att, ci);
    g->ext.burn[ci] = (uint8_t)(win ? 5 : 2);
    if (from < 0) return;
    int slot = 0;
    for (int i = 1; i < BE_BATTLES; i++) if (g->ext.battle[i].months < g->ext.battle[slot].months) slot = i;
    g->ext.battle[slot] = (be_battle_t){ (uint8_t)from, (uint8_t)ci, (uint8_t)att, 3 };
}

// returns true if the attacker won
static bool battle(be_game_t *g, int att, int def, int ci, int pct)
{
    be_nation_t *A = &g->nation[att], *D = &g->nation[def];
    be_city_t *c = &g->city[ci];
    int commit = A->army * pct / 100;
    if (commit < 10) return false;
    int garrison = (int)defenders(g, ci);
    int64_t a = (int64_t)commit * attack_bonus(g, att) * (50 + rnd(g, 101)) / 10000;
    int64_t d = (int64_t)garrison * defend_bonus(g, def) * (50 + rnd(g, 101)) / 10000;
    bool luck = rnd(g, 100) < LUCK_PCT;
    if (d < 1) d = 1;
    if (a < 1) a = 1;
    bool win = a > d && !luck;
    int al, dl;
    if (win) {
        al = (int)(commit * d / (a * 2)) + commit / 10;
        dl = garrison / 2;
    } else {
        al = commit / 2;
        dl = (int)(garrison * a / (d * 3));
    }
    A->army = clampi(A->army - al, 0, 1000000);
    D->army = clampi(D->army - clampi(dl, 0, D->army), 0, 1000000);
    g->died += (uint32_t)(al + dl);
    battle_fx(g, att, ci, win);
    if (win) {
        be_log(g, BE_LOG_WAR, "%s takes %s from %s", A->name, c->name, D->name);
        A->prestige = (uint16_t)clampi(A->prestige + 15, 0, 60000);
        capture_city(g, ci, att);
        // a conqueror is often sated for a while
        A->war_months += 8;
        if (att == BE_PLAYER) echo_add(g, BE_E_REVOLT, ci, def, 2, 6);
    } else if (luck) {
        be_log(g, BE_LOG_WAR, "Storms break the %s attack on %s", A->name, c->name);
    } else {
        be_log(g, BE_LOG_WAR, "%s holds %s against %s", D->name, c->name, A->name);
    }
    return win;
}

int random_city_of(be_game_t *g, int n)
{
    int list[BE_CITIES], k = 0;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == n && g->city[i].site == BE_SITE_EARTH) list[k++] = i;
    return k ? list[rnd(g, k)] : -1;
}

static void diplomacy_step(be_game_t *g)
{
    for (int a = 0; a < BE_NATIONS; a++) {
        be_nation_t *A = &g->nation[a];
        if (!A->alive) continue;
        if (A->war) A->war_months++;
        for (int b = 0; b < BE_NATIONS; b++) {
            if (b == a || !g->nation[b].alive) continue;
            int r = A->rel[b];
            int drift = (r > 0 ? -1 : r < 0 ? 1 : 0);
            if (((A->pact >> b) & 1) && r < 60) drift = 1;
            if (be_has_tech(g, BE_T_TREATIES) && b == BE_PLAYER && r < 40 && chance(g, 500)) drift += 1;
            if (chance(g, 300)) rel_add(g, a, b, drift);
            if (g->ext4.age == BE_AGE_DRUMS && chance(g, 150)) rel_add(g, a, b, -1);
            if (chance(g, 20)) rel_add(g, a, b, rnd(g, 21) - 10);   // border incidents and gestures
        }
    }
    // AI decisions
    for (int a = 1; a < BE_NATIONS; a++) {
        be_nation_t *A = &g->nation[a];
        if (!A->alive) continue;
        for (int b = 0; b < BE_NATIONS; b++) {
            if (b == a || !g->nation[b].alive) continue;
            bool at_war = (A->war >> b) & 1;
            int sa = be_military_strength(g, a), sb = be_military_strength(g, b);
            if (!at_war && !((A->ally >> b) & 1)) {
                int thresh = (A->personality == 0 ? -35 : -60) + (g->ext4.age == BE_AGE_DRUMS ? 25 : 0);
                if (b == BE_PLAYER && (be_is_vassal(g, a) || be_is_wed(g, a))) continue;      // bound to us
                if (A->rel[b] < thresh && sa * 10 > sb * 12 && chance(g, g->rival_kind == BE_RIV_WARLORDS ? 70 : g->rival_kind == BE_RIV_MERCHANTS ? 15 : 40)) declare_war(g, a, b);
            } else if (at_war) {
                bool tired = A->war_months > 18 || sa * 10 < sb * 7;
                if (tired && chance(g, 80)) {
                    if (b == BE_PLAYER) {
                        if (g->decision == BE_D_NONE) { g->decision = BE_D_PEACE_OFFER; g->d_a = (uint8_t)a; }
                    } else {
                        make_peace(g, a, b);
                    }
                }
            }
            // trade pacts among AIs
            if (b != BE_PLAYER && !at_war && A->rel[b] > 30 && !((A->pact >> b) & 1) && chance(g, 20)) {
                A->pact |= (uint8_t)(1u << b);
                g->nation[b].pact |= (uint8_t)(1u << a);
            }
        }
    }
    // battles
    for (int a = 0; a < BE_NATIONS; a++) {
        for (int b = a + 1; b < BE_NATIONS; b++) {
            if (!g->nation[a].alive || !g->nation[b].alive || !((g->nation[a].war >> b) & 1)) continue;
            if (!chance(g, 150)) continue;
            int sa = be_military_strength(g, a), sb = be_military_strength(g, b);
            int att = rnd(g, sa + sb + 1) < sa ? a : b;
            int def = att == a ? b : a;
            if (att == BE_PLAYER) continue;   // the player chooses their own offensives
            if (def == BE_PLAYER && !chance(g, 400)) continue;   // give the player time to react
            int ci = random_city_of(g, def);
            if (ci >= 0 && battle(g, att, def, ci, 40) && def == BE_PLAYER && g->decision == BE_D_NONE && be_nation_cities(g, 0)) {
                g->decision = BE_D_PEACE_OFFER; g->d_a = (uint8_t)att;   // a conqueror offers terms
            }
        }
    }
}

/* ------------------------------------------------------------------ */
/* AI nations                                                          */
/* ------------------------------------------------------------------ */
static void ai_step(be_game_t *g, int n)
{
    be_nation_t *N = &g->nation[n];
    N->tech_pts += N->science;
    N->science = 0;
    int ci = random_city_of(g, n);
    if (ci >= 0 && chance(g, 500)) {
        be_city_t *c = &g->city[ci];
        int b;
        int32_t fl; be_city_flows(g, ci, &fl, NULL, NULL, NULL);
        if (N->food < 100 || fl < 0) b = BE_B_FARM;
        else {
            static const uint8_t pref[3][5] = {
                { BE_B_BARRACKS, BE_B_MINE, BE_B_BARRACKS, BE_B_FARM, BE_B_MARKET },
                { BE_B_MARKET, BE_B_MARKET, BE_B_FARM, BE_B_MINE, BE_B_LAB },
                { BE_B_LAB, BE_B_LAB, BE_B_MARKET, BE_B_FARM, BE_B_MINE },
            };
            b = pref[N->personality][rnd(g, 5)];
        }
        int32_t cg = k_bld_gold[b] * (c->lvl[b] + 1), cm = k_bld_metal[b] * (c->lvl[b] + 1);
        if (c->lvl[b] < 9 && N->gold >= cg + 40 && N->metal >= cm) {
            N->gold -= cg; N->metal -= cm; c->lvl[b]++;
        }
    }
    if (N->war && N->gold > 150 && N->metal > 20 && N->army < be_army_cap(g, n) * 3 / 2) { N->gold -= 40; N->metal -= 10; N->army += 60; }
    // space race milestones
    static const int32_t stage_pts[3] = { 30000, 55000, 90000 };
    if (N->space_stage < 3 && N->tech_pts >= stage_pts[N->space_stage] && chance(g, 100)) {
        N->space_stage++;
        N->prestige = (uint16_t)clampi(N->prestige + 40, 0, 60000);
        static const char *const what[3] = { "launched its first satellite", "landed a crew on the Moon", "landed a crew on Mars" };
        be_log(g, BE_LOG_SPACE, "%s %s", N->name, what[N->space_stage - 1]);
        if (N->space_stage == 3 && !(g->achievements & BE_ACH_MARS)) g->achievements |= 0x80; // rival reached Mars first
        static const uint8_t ours[3] = { BE_ACH_SATELLITE, BE_ACH_MOON, BE_ACH_MARS };
        if (g->decision == BE_D_NONE && !(g->achievements & ours[N->space_stage - 1])) {
            g->decision = BE_D_RACE; g->d_a = (uint8_t)n; g->d_b = N->space_stage;
        }
    }
}

/* ------------------------------------------------------------------ */
/* events                                                              */
/* ------------------------------------------------------------------ */
static void random_event(be_game_t *g)
{
    int ci = player_city_random(g);
    if (ci < 0) return;
    be_city_t *c = &g->city[ci];
    int roll = rnd(g, 100);
    if (g->decision == BE_D_NONE && chance(g, 120)) {
        // decisions
        static const uint8_t pick[] = { BE_D_DROUGHT, BE_D_REFUGEES, BE_D_INVENTOR, BE_D_LEAK, BE_D_TRIBUTE,
                                        BE_D_STRIKE, BE_D_DUST_STORM, BE_D_PRODIGY, BE_D_PRODIGY, BE_D_FEUD,
                                        BE_D_FEUD, BE_D_VOLUNTEER, BE_D_EPIDEMIC, BE_D_COMET, BE_D_SPY,
                                        BE_D_FESTIVAL, BE_D_FESTIVAL, BE_D_COLLAPSE, BE_D_ERA_RAID, BE_D_ERA_RAID,
                                        BE_D_EXPLORERS, BE_D_GOLD_RUSH, BE_D_ARTIST, BE_D_EXCHANGE, BE_D_TAX_REVOLT, BE_D_TAX_REVOLT,
                                        BE_D_WORKS, BE_D_WORKS,
                                        BE_D_SETTLERS, BE_D_SETTLERS, BE_D_SETTLERS, BE_D_CIRCUS, BE_D_RELIC, BE_D_FLOOD, BE_D_SCHOOL,
                                        BE_D_FIRE, BE_D_BEAST, BE_D_HEIR, BE_D_BANKERS, BE_D_PILGRIMS };   // PEACE_OFFER and RACE come from rivals
        int d = pick[rnd(g, NELEM(pick))];
        switch (d) {
        case BE_D_DROUGHT: g->decision = BE_D_DROUGHT; g->d_a = (uint8_t)ci; break;
        case BE_D_ERA_RAID: g->decision = BE_D_ERA_RAID; g->d_a = (uint8_t)ci; break;
        case BE_D_EXPLORERS: if (c->site == BE_SITE_EARTH) { g->decision = BE_D_EXPLORERS; g->d_a = (uint8_t)ci; } break;
        case BE_D_GOLD_RUSH: if (c->site == BE_SITE_EARTH) { g->decision = BE_D_GOLD_RUSH; g->d_a = (uint8_t)ci; } break;
        case BE_D_ARTIST: if (c->site == BE_SITE_EARTH) { g->decision = BE_D_ARTIST; g->d_a = (uint8_t)ci; } break;
        case BE_D_EXCHANGE: {
            int from = 1 + rnd(g, BE_NATIONS - 1);
            if (!g->nation[from].alive || g->nation[from].rel[0] < 0 || ((g->nation[0].war >> from) & 1)) return;
            g->decision = BE_D_EXCHANGE; g->d_a = (uint8_t)from; break;
        }
        case BE_D_TAX_REVOLT: if (be_has_law(g, BE_L_HIGH_TAXES) && c->site == BE_SITE_EARTH) { g->decision = BE_D_TAX_REVOLT; g->d_a = (uint8_t)ci; } break;
        case BE_D_WORKS: if (g->ext2.work[0]) { g->decision = BE_D_WORKS; g->d_a = g->ext2.work_city[0]; } break;
        case BE_D_REFUGEES: {
            int from = 1 + rnd(g, BE_NATIONS - 1);
            if (!g->nation[from].alive) return;
            g->decision = BE_D_REFUGEES; g->d_a = (uint8_t)from; g->d_b = (uint8_t)ci; break;
        }
        case BE_D_INVENTOR: {
            int f = rnd(g, BE_FAMILIES);
            if (!g->fam[f].used || g->city[g->fam[f].city].owner != BE_PLAYER) return;
            g->decision = BE_D_INVENTOR; g->d_a = (uint8_t)f; break;
        }
        case BE_D_LEAK: {
            int col = g->mars_city ? g->mars_city - 1 : g->moon_city ? g->moon_city - 1 : -1;
            if (g->moon_city && g->mars_city && rnd(g, 2)) col = g->moon_city - 1;
            if (col < 0) return;
            g->decision = BE_D_LEAK; g->d_a = (uint8_t)col; break;
        }
        case BE_D_TRIBUTE: {
            int from = 1 + rnd(g, BE_NATIONS - 1);
            if (!g->nation[from].alive || g->nation[from].rel[0] > 10 || ((g->nation[0].war >> from) & 1)) return;
            if (be_military_strength(g, from) < be_military_strength(g, 0)) return;
            g->decision = BE_D_TRIBUTE; g->d_a = (uint8_t)from; break;
        }
        case BE_D_STRIKE: if (c->happy < 55) { g->decision = BE_D_STRIKE; g->d_a = (uint8_t)ci; } break;
        case BE_D_DUST_STORM: if (g->mars_city) { g->decision = BE_D_DUST_STORM; g->d_a = (uint8_t)(g->mars_city - 1); } break;
        case BE_D_PRODIGY: {
            int i = rnd(g, BE_CITIZENS);
            const be_citizen_t *p = &g->cit[i];
            if (!p->used || p->age > 24 || p->skill > 60 || g->city[p->city].owner != BE_PLAYER) return;
            g->decision = BE_D_PRODIGY; g->d_a = (uint8_t)i; break;
        }
        case BE_D_FEUD: {
            int f = rnd(g, BE_FAMILIES);
            if (!g->fam[f].used || !g->fam[f].feud || g->city[g->fam[f].city].owner != BE_PLAYER) return;
            g->decision = BE_D_FEUD; g->d_a = (uint8_t)f; g->d_b = (uint8_t)(g->fam[f].feud - 1); break;
        }
        case BE_D_EPIDEMIC: if (c->site == BE_SITE_EARTH && c->pop > 1500) { g->decision = BE_D_EPIDEMIC; g->d_a = (uint8_t)ci; } break;
        case BE_D_COMET: if (!be_has_ach(g, 18)) g->decision = BE_D_COMET; break;
        case BE_D_SPY: {
            int from = 1 + rnd(g, BE_NATIONS - 1);
            if (!g->nation[from].alive || g->nation[from].rel[0] > 20) return;
            g->decision = BE_D_SPY; g->d_a = (uint8_t)from; break;
        }
        case BE_D_FESTIVAL: if (c->site == BE_SITE_EARTH) { g->decision = BE_D_FESTIVAL; g->d_a = (uint8_t)ci; } break;
        case BE_D_COLLAPSE: if (c->lvl[BE_B_MINE] >= 2) { g->decision = BE_D_COLLAPSE; g->d_a = (uint8_t)ci; } break;
        case BE_D_VOLUNTEER: {
            if (!be_has_tech(g, BE_T_ROCKETRY) || titled(g, 4, -1) >= 0) return;
            int i = rnd(g, BE_CITIZENS);
            const be_citizen_t *p = &g->cit[i];
            if (!p->used || p->age < 20 || p->age > 50 || g->city[p->city].owner != BE_PLAYER || p->title) return;
            g->decision = BE_D_VOLUNTEER; g->d_a = (uint8_t)i; break;
        }
        default: age_event(g, d, ci); break;
        }
        return;
    }
    if (!chance(g, 90)) return;
    if (roll < 15) {
        c->health = (uint8_t)clampi(c->health - 25, 0, 100);
        int lost = c->pop / 25; c->pop -= lost; g->died += (uint32_t)lost;
        be_log(g, BE_LOG_BAD, "Plague in %s: %d dead", c->name, lost);
    } else if (roll < 25) {
        int b = rnd(g, BE_B_REFINERY + 1);
        if (c->lvl[b]) { c->lvl[b]--; be_log(g, BE_LOG_BAD, "Earthquake in %s: %s damaged", c->name, k_bld[b]); }
    } else if (roll < 40) {
        c->happy = (uint8_t)clampi(c->happy + 15, 0, 100);
        be_log(g, BE_LOG_GOOD, "A festival lifts spirits in %s", c->name);
    } else if (roll < 55) {
        int f = 40 + rnd(g, 80); g->nation[0].food += f;
        be_log(g, BE_LOG_GOOD, "Bumper harvest near %s: +%d food", c->name, f);
    } else if (roll < 65) {
        int s = 30 + rnd(g, 60); g->nation[0].science += s;
        be_log(g, BE_LOG_GOOD, "Scholars of %s publish a discovery: +%d sci", c->name, s);
    } else if (roll < 72) {
        int m = 30 + rnd(g, 40); g->nation[0].metal += m;
        be_log(g, BE_LOG_GOOD, "A rich ore vein found near %s: +%d metal", c->name, m);
    } else if (roll < 80) {
        int col = g->moon_city ? g->moon_city - 1 : g->mars_city ? g->mars_city - 1 : -1;
        if (col >= 0 && g->city[col].lvl[BE_B_SOLAR] > 1) {
            g->city[col].lvl[BE_B_SOLAR]--;
            be_log(g, BE_LOG_BAD, "Meteorite strikes a solar array on %s", g->city[col].name);
        }
    } else if (roll < 88) {
        int f = rnd(g, BE_FAMILIES);
        if (g->fam[f].used && g->city[g->fam[f].city].owner == BE_PLAYER) {
            g->fam[f].wealth = (int16_t)clampi(g->fam[f].wealth + 60, -50, 2000);
            g->nation[0].gold += 40;
            be_log(g, BE_LOG_FAMILY, "The %s family strikes it rich in trade", g->fam[f].name);
        }
    } else {
        int f = new_family(g, ci, rnd(g, BE_R_ASTRONAUT));
        if (f >= 0) { c->pop += g->fam[f].members * 10; be_log(g, BE_LOG_FAMILY, "Settlers, the %s family, arrive in %s", g->fam[f].name, c->name); }
    }
}

/* ------------------------------------------------------------------ */
/* echoes: old decisions come back                                     */
/* ------------------------------------------------------------------ */
static bool echo_valid(const be_game_t *g, const be_echo_t *e)
{
    switch (e->kind) {
    case BE_E_REFUGEE_GOOD: return g->city[e->a].used && g->city[e->a].owner == BE_PLAYER;
    case BE_E_REFUGEE_BAD: case BE_E_TRIBUTE: case BE_E_SPY: return e->a < BE_NATIONS && g->nation[e->a].alive && e->a != BE_PLAYER;
    case BE_E_PRODIGY: return g->cit[e->a].used && g->cit[e->a].age >= 16 && g->city[g->cit[e->a].city].owner == BE_PLAYER;
    case BE_E_FEVER: case BE_E_STRIKE: return g->city[e->a].used && g->city[e->a].owner == BE_PLAYER;
    case BE_E_FEUD: case BE_E_WEDDING:
        return g->fam[e->a].used && g->fam[e->b].used && g->city[g->fam[e->a].city].owner == BE_PLAYER;
    case BE_E_REVOLT: return g->city[e->a].used && g->city[e->a].owner == BE_PLAYER && be_nation_cities(g, BE_PLAYER) > 1;
    case BE_E_HELPED: case BE_E_REFUSED: case BE_E_REBELS: return e->a < BE_NATIONS && e->a != BE_PLAYER && g->nation[e->a].alive && !at_war(g, 0, e->a);
    case BE_E_SCHOOL: return g->city[e->a].used && g->city[e->a].owner == BE_PLAYER;
    case BE_E_INVENTOR: return g->fam[e->a].used && e->b < BE_NATIONS && g->nation[e->b].alive;
    default: return false;
    }
}

static void echo_step(be_game_t *g)
{
    if (g->decision != BE_D_NONE) return;
    for (int i = 0; i < BE_ECHOES; i++) {
        be_echo_t *e = &g->ext.echo[i];
        if (!e->kind || e->due > g->months) continue;
        if (!echo_valid(g, e)) { e->kind = 0; continue; }
        g->decision = BE_D_ECHO;
        g->d_a = (uint8_t)i;
        return;
    }
}

static const be_echo_t *cur_echo(const be_game_t *g) { return &g->ext.echo[g->d_a % BE_ECHOES]; }

static void echo_text(const be_game_t *g, char *buf, size_t n)
{
    const be_echo_t *e = cur_echo(g);
    int y = e->year;
    switch (e->kind) {
    case BE_E_REFUGEE_GOOD:
        snprintf(buf, n, "In %d you took in refugees from %s. Their children now run busy workshops in %s.", y, g->nation[e->b % BE_NATIONS].name, g->city[e->a].name); break;
    case BE_E_REFUGEE_BAD:
        snprintf(buf, n, "The refugees you turned away in %d settled in %s. Their children have not forgotten.", y, g->nation[e->a].name); break;
    case BE_E_PRODIGY: {
        const be_citizen_t *p = &g->cit[e->a];
        snprintf(buf, n, "%s %s, the young prodigy you sent to the academy in %d, is now a master.", p->first, g->fam[p->family].name, y);
        break;
    }
    case BE_E_TRIBUTE:
        snprintf(buf, n, "%s remembers the tribute you paid in %d. Now it wants twice as much.", g->nation[e->a].name, y); break;
    case BE_E_SPY:
        snprintf(buf, n, "The %s spy you traded back in %d writes to us. He wants to defect, with secrets.", g->nation[e->a].name, y); break;
    case BE_E_FEVER:
        snprintf(buf, n, "The fever you let spread in %d is back in %s, and stronger.", y, g->city[e->a].name); break;
    case BE_E_FEUD:
        snprintf(buf, n, "The %s and %s feud you let burn in %d ended in a killing. %s wants justice.",
                 g->fam[e->a].name, g->fam[e->b].name, y, g->city[g->fam[e->a].city].name); break;
    case BE_E_WEDDING:
        snprintf(buf, n, "Children of the %s and %s wedding you paid for in %d have grown up. Both families stand by you.",
                 g->fam[e->a].name, g->fam[e->b].name, y); break;
    case BE_E_STRIKE:
        snprintf(buf, n, "The workers you forced back in %d have organised again in %s.", y, g->city[e->a].name); break;
    case BE_E_REVOLT:
        snprintf(buf, n, "%s, which you took from %s in %d, rises against you.", g->city[e->a].name, g->nation[e->b % BE_NATIONS].name, y); break;
    case BE_E_INVENTOR:
        snprintf(buf, n, "The %s inventor you turned down in %d sold the machine to %s.", g->fam[e->a].name, y, g->nation[e->b].name); break;
    case BE_E_HELPED:
        snprintf(buf, n, "In %d you helped the %s through a bad year. Now their carts stand at our gate, full.", y, g->nation[e->a].name); break;
    case BE_E_REFUSED:
        snprintf(buf, n, "In %d you sent the envoys of the %s away. Now they want to know if you have changed.", y, g->nation[e->a].name); break;
    case BE_E_SCHOOL:
        snprintf(buf, n, "The first pupils of the school you built in %d are grown up. Half of %s can read now.", y, g->city[e->a].name); break;
    case BE_E_REBELS:
        snprintf(buf, n, "The %s has not forgotten the city that joined us in %d. It wants gold, or the city back.", g->nation[e->a].name, y); break;
    default: snprintf(buf, n, "An old story returns."); break;
    }
}

static const char *echo_option(const be_game_t *g, int opt)
{
    static const char *const o[BE_E_COUNT][2] = {
        { "OK", "OK" },
        { "Give them land", "Tax their trade (+90 gold)" },
        { "Apologise (-50 gold)", "Ignore them" },
        { "Make them lead scientist", "Let them teach (+150 sci)" },
        { "Pay (-200 gold)", "Refuse" },
        { "Take him in (+200 sci)", "Send the letter back" },
        { "Quarantine now (-90 gold)", "Hope it passes" },
        { "Exile the guilty", "Look away" },
        { "Fund their school (-40 gold)", "Thank them" },
        { "Raise pay (-90 gold)", "Send soldiers" },
        { "Grant self-rule (-100 gold)", "Crush it" },
        { "Buy it back (-120 gold)", "Let it go" },
        { "Take the gold (+200 gold)", "Take their friendship" },
        { "Send gold now (-80 gold)", "We have not" },
        { "Open a library (-60 gold)", "Put them to work" },
        { "Pay for the city (-150 gold)", "Refuse" },
    };
    int k = cur_echo(g)->kind;
    return o[k < BE_E_COUNT ? k : 0][opt ? 1 : 0];
}

bool pay(be_game_t *g, int32_t gold, const char **msg)
{
    if (g->nation[0].gold < gold) { *msg = "Not enough gold"; return false; }
    g->nation[0].gold -= gold;
    return true;
}

static bool echo_decide(be_game_t *g, int opt, const char **msg)
{
    be_echo_t *e = &g->ext.echo[g->d_a % BE_ECHOES];
    be_nation_t *P = &g->nation[0];
    switch (e->kind) {
    case BE_E_REFUGEE_GOOD: {
        be_city_t *c = &g->city[e->a];
        if (opt == 0) { c->happy = (uint8_t)clampi(c->happy + 10, 0, 100); c->pop += 120; *msg = "The workshops grow"; }
        else { P->gold += 90; c->happy = (uint8_t)clampi(c->happy - 4, 0, 100); *msg = "+90 gold"; }
        break;
    }
    case BE_E_REFUGEE_BAD:
        if (opt == 0) { if (!pay(g, 50, msg)) return false; rel_add(g, e->a, 0, 15); *msg = "They accept, coldly"; }
        else {
            rel_add(g, e->a, 0, -20);
            g->nation[e->a].army += g->nation[e->a].army / 10;
            if (g->nation[e->a].rel[0] < -60 && rnd(g, 2)) declare_war(g, e->a, 0);
            *msg = "Their anger grows";
        }
        break;
    case BE_E_PRODIGY: {
        be_citizen_t *p = &g->cit[e->a];
        if (opt == 0) {
            for (int i = 0; i < BE_CITIZENS; i++) if (g->cit[i].title == 3) g->cit[i].title = 0;
            p->title = 3; p->role = BE_R_SCHOLAR; p->fav = 1; P->science += 60;
            be_log(g, BE_LOG_GOOD, "%s %s becomes lead scientist", p->first, g->fam[p->family].name);
            *msg = "A new lead scientist";
        } else { P->science += 150; *msg = "+150 science"; }
        break;
    }
    case BE_E_TRIBUTE:
        if (opt == 0) { if (!pay(g, 200, msg)) return false; rel_add(g, e->a, 0, 10); *msg = "Paid again"; }
        else { rel_add(g, e->a, 0, -30); declare_war(g, e->a, 0); *msg = "They march on us"; }
        break;
    case BE_E_SPY:
        if (opt == 0) { P->science += 200; rel_add(g, e->a, 0, -10); *msg = "+200 science"; }
        else { rel_add(g, e->a, 0, 15); *msg = "They thank us"; }
        break;
    case BE_E_FEVER: {
        be_city_t *c = &g->city[e->a];
        if (opt == 0) { if (!pay(g, 90, msg)) return false; c->health = (uint8_t)clampi(c->health + 10, 0, 100); *msg = "The fever is stopped"; }
        else {
            int lost = c->pop * 8 / 100; c->pop -= lost; g->died += (uint32_t)lost;
            c->health = (uint8_t)clampi(c->health - 25, 0, 100);
            be_log(g, BE_LOG_BAD, "The old fever kills %d in %s", lost, c->name);
            *msg = "Many die";
        }
        break;
    }
    case BE_E_FEUD: {
        be_city_t *c = &g->city[g->fam[e->a].city];
        if (opt == 0) {
            for (int i = 0; i < BE_CITIZENS; i++)
                if (g->cit[i].used && g->cit[i].family == e->a && !g->cit[i].fav && g->cit[i].age >= 16) { g->cit[i].used = 0; break; }
            c->happy = (uint8_t)clampi(c->happy + 6, 0, 100);
            *msg = "Justice is done";
        } else { c->happy = (uint8_t)clampi(c->happy - 12, 0, 100); c->unrest = (uint8_t)clampi(c->unrest + 2, 0, 50); *msg = "The city seethes"; }
        break;
    }
    case BE_E_WEDDING:
        if (opt == 0) {
            if (!pay(g, 40, msg)) return false;
            for (int i = 0; i < BE_CITIZENS; i++) {
                be_citizen_t *p = &g->cit[i];
                if (p->used && (p->family == e->a || p->family == e->b)) { p->skill = (uint8_t)clampi(p->skill + 15, 0, 100); p->flags |= BE_CF_SCHOOLED; }
            }
            *msg = "Their children study";
        } else { g->city[g->fam[e->a].city].happy = (uint8_t)clampi(g->city[g->fam[e->a].city].happy + 4, 0, 100); *msg = "They are proud"; }
        break;
    case BE_E_STRIKE: {
        be_city_t *c = &g->city[e->a];
        if (opt == 0) { if (!pay(g, 90, msg)) return false; c->happy = (uint8_t)clampi(c->happy + 15, 0, 100); *msg = "Work resumes"; }
        else {
            c->happy = (uint8_t)clampi(c->happy - 15, 0, 100); c->unrest = (uint8_t)clampi(c->unrest + 3, 0, 50);
            P->army -= P->army > 30 ? 30 : P->army;
            *msg = "Bitter peace";
        }
        break;
    }
    case BE_E_REVOLT: {
        be_city_t *c = &g->city[e->a];
        if (opt == 0) { if (!pay(g, 100, msg)) return false; c->happy = 60; c->unrest = 0; *msg = "The city calms down"; }
        else {
            P->army -= P->army / 8;
            if (rnd(g, 100) < 40 && e->b < BE_NATIONS && g->nation[e->b].alive) {
                be_log(g, BE_LOG_WAR, "%s rebels and returns to %s", c->name, g->nation[e->b].name);
                capture_city(g, e->a, e->b);
                *msg = "The city is lost";
            } else {
                int lost = c->pop * 15 / 100; c->pop -= lost; g->died += (uint32_t)lost;
                c->happy = 20;
                *msg = "Crushed, at a cost";
            }
        }
        break;
    }
    case BE_E_INVENTOR:
        if (opt == 0) { if (!pay(g, 120, msg)) return false; P->science += 200; *msg = "+200 science"; }
        else { g->nation[e->b].tech_pts += 300; *msg = "Their science leaps"; }
        break;
    case BE_E_HELPED:
        if (opt == 0) { P->gold += 200; *msg = "+200 gold"; }
        else { rel_add(g, e->a, 0, 30); *msg = "Friends for life"; }
        break;
    case BE_E_REFUSED:
        if (opt == 0) { if (!pay(g, 80, msg)) return false; rel_add(g, e->a, 0, 25); *msg = "Better late than never"; }
        else { rel_add(g, e->a, 0, -15); *msg = "They nod and leave"; }
        break;
    case BE_E_SCHOOL: {
        be_city_t *c = &g->city[e->a];
        if (opt == 0) { if (!pay(g, 60, msg)) return false; P->science += 320; add_mood(c, 8); *msg = "+320 science"; }
        else { P->gold += 80; P->metal += 60; *msg = "+80 gold, +60 metal"; }
        break;
    }
    case BE_E_REBELS:
        if (opt == 0) { if (!pay(g, 150, msg)) return false; rel_add(g, e->a, 0, 35); *msg = "The matter is closed"; }
        else { rel_add(g, e->a, 0, -25); if (rnd(g, 2)) declare_war(g, e->a, 0); *msg = "They reach for their swords"; }
        break;
    default: break;
    }
    e->kind = 0;
    return true;
}

// a chapter's choice: what it gives and takes. False if we can't pay for it.
static bool apply_fx(be_game_t *g, const be_tale_ch_t *ch, int opt, int city, const char **msg)
{
    const be_fx_t *f = &ch->fx[opt ? 1 : 0];
    be_nation_t *P = &g->nation[0];
    bool cost = strstr(ch->opt[opt ? 1 : 0], "(-") != NULL;
    if (cost && f->gold < 0 && P->gold < -f->gold) { *msg = "Not enough gold"; return false; }
    if (cost && f->metal < 0 && P->metal < -f->metal) { *msg = "Not enough metal"; return false; }
    if (cost && f->food < 0 && P->food < -f->food) { *msg = "Not enough food"; return false; }
    P->gold = P->gold + f->gold < 0 ? 0 : P->gold + f->gold;
    P->metal = P->metal + f->metal < 0 ? 0 : P->metal + f->metal;
    P->food = P->food + f->food < 0 ? 0 : P->food + f->food;
    P->science += f->sci;
    P->army += P->army * f->army / 100;
    add_prestige(g, BE_PLAYER, f->prestige);
    if (city >= 0 && g->city[city].used && g->city[city].owner == BE_PLAYER) add_mood(&g->city[city], f->mood);
    if (f->rel) for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].alive) rel_add(g, n, 0, f->rel);
    *msg = f->gold > 0 ? "Gold in the treasury" : f->sci > 0 ? "Our scholars learn" : f->food > 0 ? "The granaries fill" :
           f->army > 0 ? "The army grows" : f->prestige > 0 ? "Our fame grows" : f->mood > 0 ? "The people cheer" : "So it is decided";
    return true;
}
static void log_choice(be_game_t *g, const char *title, int part, int of, const char *option)
{
    char what[40];
    snprintf(what, sizeof(what), "%s", option);
    char *cut = strstr(what, " (");
    if (cut) *cut = 0;
    be_log(g, BE_LOG_FAMILY, "%s %d/%d: %s", title, part, of, what);
}
void realm_mood(be_game_t *g, int d)
{
    for (int i = 0; i < BE_CITIES; i++) if (g->city[i].used && g->city[i].owner == BE_PLAYER) add_mood(&g->city[i], d);
}

const char *be_decision_text(const be_game_t *g, char *buf, size_t n)
{
    if (rival_text(g, buf, n) || age_text(g, buf, n)) return buf;
    switch (g->decision) {
    case BE_D_DROUGHT: snprintf(buf, n, "Drought grips %s. The granaries are empty and farmers beg for help.", g->city[g->d_a].name); break;
    case BE_D_REFUGEES: snprintf(buf, n, "Refugees from %s arrive at %s asking for shelter.", g->nation[g->d_a].name, g->city[g->d_b].name); break;
    case BE_D_INVENTOR: snprintf(buf, n, "An inventor of the %s family asks for funding for a bold machine.", g->fam[g->d_a].name); break;
    case BE_D_LEAK: snprintf(buf, n, "A hull breach on %s! Oxygen is venting.", g->city[g->d_a].name); break;
    case BE_D_TRIBUTE: snprintf(buf, n, "%s demands tribute, or else.", g->nation[g->d_a].name); break;
    case BE_D_STRIKE: snprintf(buf, n, "Workers in %s down tools and demand better pay.", g->city[g->d_a].name); break;
    case BE_D_DUST_STORM: snprintf(buf, n, "A global dust storm is rising over %s.", g->city[g->d_a].name); break;
    case BE_D_PEACE_OFFER: snprintf(buf, n, "%s sends envoys offering peace.", g->nation[g->d_a].name); break;
    case BE_D_PRODIGY: {
        const be_citizen_t *p = &g->cit[g->d_a];
        snprintf(buf, n, "%s of the %s family, aged %d, builds flying machines from scrap in %s.",
                 p->first, g->fam[p->family].name, p->age, g->city[p->city].name);
        break;
    }
    case BE_D_FEUD: snprintf(buf, n, "The %s and %s families are at each other's throats in %s.",
                             g->fam[g->d_a].name, g->fam[g->d_b].name, g->city[g->fam[g->d_a].city].name); break;
    case BE_D_VOLUNTEER: {
        const be_citizen_t *p = &g->cit[g->d_a];
        snprintf(buf, n, "%s %s, a %s of %d, asks to lead our first crews into space.",
                 p->first, g->fam[p->family].name, be_role_name(p->role), p->age);
        break;
    }
    case BE_D_EPIDEMIC: snprintf(buf, n, "A fever is spreading through %s. Doctors ask to close the city gates.", g->city[g->d_a].name); break;
    case BE_D_COMET: snprintf(buf, n, "A bright comet blazes across the night sky. Astronomers beg for a great observatory."); break;
    case BE_D_SPY: snprintf(buf, n, "Guards caught a spy from %s sneaking around our rocket plans.", g->nation[g->d_a].name); break;
    case BE_D_FESTIVAL: snprintf(buf, n, "The people of %s want a great harvest festival with music and fireworks.", g->city[g->d_a].name); break;
    case BE_D_COLLAPSE: snprintf(buf, n, "A mine collapsed in %s! Miners are trapped deep underground.", g->city[g->d_a].name); break;
    case BE_D_MARS_BABY: snprintf(buf, n, "The first child ever born on Mars arrives at %s! What shall we call the baby?", g->city[g->d_a].name); break;
    case BE_D_RACE: {
        static const char *const what[3] = { "put a satellite in orbit", "landed a crew on the Moon", "landed a crew on Mars" };
        snprintf(buf, n, "%s has %s! Your people want an answer.", g->nation[g->d_a].name, what[clampi(g->d_b, 1, 3) - 1]);
        break;
    }
    case BE_D_ERA_RAID: snprintf(buf, n, be_raid_text(g->era), g->city[g->d_a].name); break;
    case BE_D_PLOT: snprintf(buf, n, "%s", g->d_a < 4 ? be_plot_text(g->era, g->d_a, g->plot_flags) : be_plot_end(g->era, g->d_a, g->plot_flags)->text); break;
    case BE_D_ECHO: echo_text(g, buf, n); break;
    case BE_D_EXPLORERS: snprintf(buf, n, "Explorers in %s ask for ships and supplies to map what lies beyond the known coasts.", g->city[g->d_a].name); break;
    case BE_D_GOLD_RUSH: snprintf(buf, n, "Gold in the hills near %s! Diggers want to start today. The farmers fear for their land.", g->city[g->d_a].name); break;
    case BE_D_ARTIST: snprintf(buf, n, "A famous painter offers to cover the great hall of %s with the story of your realm.", g->city[g->d_a].name); break;
    case BE_D_EXCHANGE: snprintf(buf, n, "%s proposes that our scholars teach each other for a year.", g->nation[g->d_a].name); break;
    case BE_D_TAX_REVOLT: snprintf(buf, n, "Crowds in %s burn the tax papers. They want the High Taxes law gone.", g->city[g->d_a].name); break;
    case BE_D_WORKS: snprintf(buf, n, "The builders of the %s in %s ask for better tools and cranes.",
                              be_wonder_name(g->era, g->ext2.work[0] ? g->ext2.work[0] - 1 : 0), g->city[g->d_a].name); break;
    case BE_D_TALE: tale_text(g, buf, n); break;
    default: snprintf(buf, n, "All is calm."); break;
    }
    return buf;
}

const char *be_decision_option(const be_game_t *g, int opt)
{
    static const char *const o[BE_D_TALE + 1][2] = {
        { "OK", "OK" },
        { "Send grain (-80 food)", "Let them endure" },
        { "Take them in (-40 food)", "Turn them away" },
        { "Fund it (-80 gold)", "Decline" },
        { "Patch hull (-40 metal)", "Seal the section" },
        { "Pay (-100 gold)", "Refuse" },
        { "Raise pay (-60 gold)", "Break the strike" },
        { "Shelter, pause work", "Keep working" },
        { "Accept peace", "Fight on" },
        { "Send to the academy (-40 gold)", "Let them be" },
        { "Pay for a wedding (-30 gold)", "Let them fight" },
        { "Make them commander", "Not yet" },
        { "Crash program (-120 gold)", "Stay calm" },
        { "Quarantine (-60 gold)", "Keep trade open" },
        { "Build it (-70 gold)", "Let people celebrate" },
        { "Expose them", "Trade them back (+40 gold)" },
        { "Throw it (-50 gold)", "Not this year" },
        { "Rescue them (-30g -40m)", "Seal the mine" },
        { "Aurora", "Ares" },
        { "", "" }, { "", "" }, { "", "" },
        { "Send them (-70 gold)", "Too risky" },
        { "Dig (+180 gold, health falls)", "Protect the land" },
        { "Pay the painter (-60 gold)", "No, thank you" },
        { "Share what we know", "Keep our secrets" },
        { "Repeal the law", "Send the guard" },
        { "Buy the tools (-80 gold)", "Carry on without" },
        { "", "" },
    };
    _Static_assert(sizeof(o) / sizeof(o[0]) == BE_D_AGE, "one pair of options per decision; the later ones live in other files");
    if (is_rival_decision(g->decision)) return rival_option(g, opt);
    if (is_age_decision(g->decision)) return age_option(g, opt);
    if (g->decision == BE_D_ERA_RAID) return be_raid_option(g->era, opt);
    if (g->decision == BE_D_PLOT) return g->d_a < 4 ? be_plot_option(g->era, g->d_a, g->plot_flags, opt) : be_plot_end(g->era, g->d_a, g->plot_flags)->opt[opt ? 1 : 0];
    if (g->decision == BE_D_ECHO) return echo_option(g, opt);
    if (g->decision == BE_D_TALE) return tale_option(g, opt);
    int d = g->decision < BE_D_AGE ? g->decision : 0;
    return o[d][opt ? 1 : 0];
}

bool be_act_decide(be_game_t *g, int opt, const char **msg)
{
    be_nation_t *P = &g->nation[0];
    int a = g->d_a, b = g->d_b;
    *msg = "Done";
    if (g->decision == BE_D_ECHO) {
        if (!echo_decide(g, opt, msg)) return false;
        g->decision = BE_D_NONE;
        return true;
    }
    if (g->decision == BE_D_TALE) {
        if (!tale_decide(g, opt, msg)) return false;
        g->decision = BE_D_NONE;
        return true;
    }
    if (is_rival_decision(g->decision) || is_age_decision(g->decision)) {
        if (!(is_rival_decision(g->decision) ? rival_decide : age_decide)(g, opt, msg)) return false;
        g->decision = BE_D_NONE;
        return true;
    }
    switch (g->decision) {
    case BE_D_DROUGHT:
        if (opt == 0) {
            if (P->food < 80) { *msg = "Not enough food"; return false; }
            P->food -= 80; g->city[a].happy = (uint8_t)clampi(g->city[a].happy + 8, 0, 100);
            be_log(g, BE_LOG_GOOD, "Grain carts reach %s", g->city[a].name);
        } else {
            int lost = g->city[a].pop * 6 / 100; g->city[a].pop -= lost; g->died += (uint32_t)lost;
            g->city[a].happy = (uint8_t)clampi(g->city[a].happy - 10, 0, 100);
            be_log(g, BE_LOG_BAD, "Drought in %s: %d perish", g->city[a].name, lost);
        }
        break;
    case BE_D_REFUGEES:
        if (opt == 0) {
            if (P->food < 40) { *msg = "Not enough food"; return false; }
            P->food -= 40; g->city[b].pop += 150; rel_add(g, a, 0, 5);
            be_log(g, BE_LOG_GOOD, "%s welcomes 150 refugees", g->city[b].name);
            echo_add(g, BE_E_REFUGEE_GOOD, b, a, 6, 12);
        } else { rel_add(g, a, 0, -5); echo_add(g, BE_E_REFUGEE_BAD, a, 0, 3, 8); }
        break;
    case BE_D_INVENTOR:
        if (opt == 0) {
            if (P->gold < 80) { *msg = "Not enough gold"; return false; }
            P->gold -= 80;
            if (rnd(g, 100) < 70) { P->science += 220; be_log(g, BE_LOG_GOOD, "The %s machine works! +220 sci", g->fam[a].name); }
            else be_log(g, BE_LOG_BAD, "The %s machine exploded", g->fam[a].name);
        } else {
            int r = 1 + rnd(g, BE_NATIONS - 1);
            if (g->nation[r].alive) echo_add(g, BE_E_INVENTOR, a, r, 2, 6);
        }
        break;
    case BE_D_LEAK:
        if (opt == 0) {
            if (P->metal < 40) { *msg = "Not enough metal"; return false; }
            P->metal -= 40; be_log(g, BE_LOG_SPACE, "Crews patch the hull on %s", g->city[a].name);
        } else {
            be_city_t *c = &g->city[a];
            c->o2 = (int16_t)(c->o2 * 7 / 10);
            int lost = c->pop > 2 ? 2 : 0; c->pop -= lost; g->died += (uint32_t)lost;
            be_log(g, BE_LOG_BAD, "Section sealed on %s, %d lost", c->name, lost);
        }
        break;
    case BE_D_TRIBUTE:
        if (opt == 0) {
            if (P->gold < 100) { *msg = "Not enough gold"; return false; }
            P->gold -= 100; rel_add(g, a, 0, 20);
            echo_add(g, BE_E_TRIBUTE, a, 0, 2, 5);
        } else {
            rel_add(g, a, 0, -25);
            if (g->nation[a].personality == 0 && rnd(g, 2)) declare_war(g, a, 0);
        }
        break;
    case BE_D_STRIKE:
        if (opt == 0) {
            if (P->gold < 60) { *msg = "Not enough gold"; return false; }
            P->gold -= 60; g->city[a].happy = (uint8_t)clampi(g->city[a].happy + 15, 0, 100);
        } else {
            g->city[a].happy = (uint8_t)clampi(g->city[a].happy - 12, 0, 100);
            P->army -= P->army > 20 ? 20 : P->army;
            echo_add(g, BE_E_STRIKE, a, 0, 3, 7);
        }
        break;
    case BE_D_DUST_STORM:
        if (opt == 0) {
            be_city_t *c = &g->city[a];
            c->o2 = (int16_t)(c->o2 - c->o2 / 5); c->cfood = (int16_t)(c->cfood - c->cfood / 5);
            be_log(g, BE_LOG_SPACE, "%s rides out the storm", c->name);
        } else if (rnd(g, 2)) {
            be_city_t *c = &g->city[a];
            if (c->lvl[BE_B_SOLAR] > 1) c->lvl[BE_B_SOLAR]--;
            be_log(g, BE_LOG_BAD, "Storm buries solar arrays on %s", c->name);
        }
        break;
    case BE_D_PEACE_OFFER:
        if (opt == 0) make_peace(g, 0, a);
        else rel_add(g, a, 0, -10);
        break;
    case BE_D_PRODIGY:
        if (opt == 0) {
            if (P->gold < 40) { *msg = "Not enough gold"; return false; }
            unlock(g, 13);
            be_citizen_t *p = &g->cit[a];
            P->gold -= 40;
            p->skill = 90; p->fav = 1;
            if (p->age >= 16) p->role = BE_R_SCHOLAR;
            P->science += 60;
            be_log(g, BE_LOG_GOOD, "%s %s enters the academy", p->first, g->fam[p->family].name);
            echo_add(g, BE_E_PRODIGY, a, 0, 5, 10);
            *msg = "Now following them";
        }
        break;
    case BE_D_FEUD: {
        be_city_t *c = &g->city[g->fam[a].city];
        if (opt == 0) {
            if (P->gold < 30) { *msg = "Not enough gold"; return false; }
            P->gold -= 30;
            g->fam[a].feud = 0; g->fam[b].feud = 0;
            c->happy = (uint8_t)clampi(c->happy + 6, 0, 100);
            be_log(g, BE_LOG_FAMILY, "A wedding unites the %s and %s families", g->fam[a].name, g->fam[b].name);
            unlock(g, 14);
            g->celebrate = 1;
            echo_add(g, BE_E_WEDDING, a, b, 8, 15);
        } else {
            c->happy = (uint8_t)clampi(c->happy - 8, 0, 100);
            be_log(g, BE_LOG_BAD, "Brawls between the %s and %s families shake %s", g->fam[a].name, g->fam[b].name, c->name);
            echo_add(g, BE_E_FEUD, a, b, 2, 5);
        }
        break;
    }
    case BE_D_VOLUNTEER:
        if (opt == 0 && g->cit[a].used) {
            be_citizen_t *p = &g->cit[a];
            p->title = 4; p->role = BE_R_ASTRONAUT; p->fav = 1;
            if (p->skill < 50) p->skill = 50;
            be_log(g, BE_LOG_SPACE, "%s %s will lead our crews", p->first, g->fam[p->family].name);
            *msg = "Now following them";
        }
        break;
    case BE_D_EPIDEMIC: {
        be_city_t *c = &g->city[a];
        if (opt == 0) {
            if (P->gold < 60) { *msg = "Not enough gold"; return false; }
            P->gold -= 60;
            c->health = (uint8_t)clampi(c->health + 10, 0, 100); c->happy = (uint8_t)clampi(c->happy - 5, 0, 100);
            be_log(g, BE_LOG_GOOD, "Quarantine stops the fever in %s", c->name);
            unlock(g, 19);
        } else {
            int lost = c->pop / 20; c->pop -= lost; g->died += (uint32_t)lost;
            c->health = (uint8_t)clampi(c->health - 20, 0, 100);
            be_log(g, BE_LOG_BAD, "Fever sweeps %s: %d dead", c->name, lost);
            echo_add(g, BE_E_FEVER, a, 0, 2, 5);
        }
        break;
    }
    case BE_D_COMET:
        if (opt == 0) {
            if (P->gold < 70) { *msg = "Not enough gold"; return false; }
            P->gold -= 70; P->science += 250;
            be_log(g, BE_LOG_GOOD, "The great observatory opens: +250 sci");
            unlock(g, 18);
        } else {
            for (int i = 0; i < BE_CITIES; i++)
                if (g->city[i].used && g->city[i].owner == BE_PLAYER) g->city[i].happy = (uint8_t)clampi(g->city[i].happy + 4, 0, 100);
            g->celebrate = 2;
            be_log(g, BE_LOG_GOOD, "Comet parties in every city");
        }
        break;
    case BE_D_SPY:
        if (opt == 0) {
            rel_add(g, a, 0, -15);
            for (int i = 0; i < BE_CITIES; i++)
                if (g->city[i].used && g->city[i].owner == BE_PLAYER) g->city[i].happy = (uint8_t)clampi(g->city[i].happy + 3, 0, 100);
            be_log(g, BE_LOG_INFO, "A %s spy is put on trial", g->nation[a].name);
        } else {
            rel_add(g, a, 0, 10); P->gold += 40;
            echo_add(g, BE_E_SPY, a, 0, 3, 7);
        }
        break;
    case BE_D_FESTIVAL: {
        be_city_t *c = &g->city[a];
        if (opt == 0) {
            if (P->gold < 50) { *msg = "Not enough gold"; return false; }
            P->gold -= 50; c->happy = (uint8_t)clampi(c->happy + 15, 0, 100); g->celebrate = 2;
            be_log(g, BE_LOG_GOOD, "Fireworks light up %s", c->name);
        } else {
            c->happy = (uint8_t)clampi(c->happy - 4, 0, 100);
        }
        break;
    }
    case BE_D_COLLAPSE: {
        be_city_t *c = &g->city[a];
        if (opt == 0) {
            if (P->gold < 30 || P->metal < 40) { *msg = "Needs 30 gold, 40 metal"; return false; }
            P->gold -= 30; P->metal -= 40; c->happy = (uint8_t)clampi(c->happy + 5, 0, 100);
            be_log(g, BE_LOG_GOOD, "Every miner in %s is brought out alive", c->name);
        } else {
            if (c->lvl[BE_B_MINE]) c->lvl[BE_B_MINE]--;
            c->pop -= 20; g->died += 20; c->happy = (uint8_t)clampi(c->happy - 10, 0, 100);
            be_log(g, BE_LOG_BAD, "The mine in %s is sealed for good", c->name);
        }
        break;
    }
    case BE_D_MARS_BABY: {
        int f = -1;
        for (int i = 0; i < BE_FAMILIES && f < 0; i++) if (g->fam[i].used && g->city[g->fam[i].city].owner == BE_PLAYER) f = i;
        if (f >= 0) {
            int k = new_citizen(g, f, a, 0);
            if (k >= 0) { snprintf(g->cit[k].first, sizeof(g->cit[k].first), "%s", opt ? "Ares" : "Aurora"); g->cit[k].fav = 1; g->cit[k].flags |= BE_CF_SPACEBORN; }
        }
        g->city[a].pop++; g->born++;
        be_log(g, BE_LOG_SPACE, "%s, the first Martian, is born", opt ? "Ares" : "Aurora");
        unlock(g, 15);
        *msg = "Now following the baby";
        break;
    }
    case BE_D_RACE:
        if (opt == 0) {
            if (P->gold < 120) { *msg = "Not enough gold"; return false; }
            P->gold -= 120; P->science += 500;
            be_log(g, BE_LOG_GOOD, "A crash program speeds up our research");
        } else {
            for (int i = 0; i < BE_CITIES; i++)
                if (g->city[i].used && g->city[i].owner == BE_PLAYER) g->city[i].happy = (uint8_t)clampi(g->city[i].happy - 4, 0, 100);
        }
        break;
    case BE_D_ERA_RAID: {
        be_city_t *c = &g->city[a];
        if (g->era == BE_ERA_SPACE || g->era == BE_ERA_FALL) {
            bool act = opt == 0;
            if (g->era == BE_ERA_SPACE && act) {
                if (P->gold < 60) { *msg = "Not enough gold"; return false; }
                P->gold -= 60; *msg = "The grid holds";
            } else if (g->era == BE_ERA_SPACE) {
                int b = c->lvl[BE_B_LAB] ? BE_B_LAB : BE_B_MINE;
                if (c->lvl[b]) c->lvl[b]--;
                c->happy = (uint8_t)clampi(c->happy - 5, 0, 100);
                be_log(g, BE_LOG_BAD, "The storm burns out a %s in %s", k_bld[b], c->name);
            } else if (act) {
                if (chance(g, 650)) {
                    P->science += 150; P->metal += 80;
                    be_log(g, BE_LOG_GOOD, "The ruins near %s give up old secrets", c->name);
                    *msg = "+150 science, +80 metal";
                } else {
                    c->pop -= c->pop / 12; g->died += (uint32_t)(c->pop / 12);
                    c->happy = (uint8_t)clampi(c->happy - 10, 0, 100);
                    be_log(g, BE_LOG_BAD, "Old machines wake in the ruins near %s", c->name);
                    *msg = "The ruins were guarded";
                }
            }
        } else if (opt == 0) {
            int win = clampi(35 + be_military_strength(g, 0) / 60, 35, 85);
            if (rnd(g, 100) < win) {
                P->prestige = (uint16_t)clampi(P->prestige + 20, 0, 60000);
                if (g->era == BE_ERA_DRAGONS) { P->fuel += 60; be_log(g, BE_LOG_GOOD, "Our knights drive off the dragon from %s", c->name); }
                else { P->gold += 60; be_log(g, BE_LOG_GOOD, "The pirates off %s are beaten and their gold is ours", c->name); }
                *msg = "Victory!";
            } else {
                P->army -= P->army / 7;
                int b = c->lvl[BE_B_MARKET] > 1 ? BE_B_MARKET : BE_B_FARM;
                if (c->lvl[b] > 1) c->lvl[b]--;
                be_log(g, BE_LOG_BAD, "%s burns: the %s is lost", c->name, k_bld[b]);
                *msg = "Defeat. A building burned";
            }
        } else {
            int pay = P->gold < 80 ? (int)P->gold : 80;
            P->gold -= pay;
            *msg = "They take the gold and leave";
        }
        break;
    }
    case BE_D_EXPLORERS:
        if (opt == 0) {
            if (P->gold < 70) { *msg = "Not enough gold"; return false; }
            P->gold -= 70;
            int k = rnd(g, 10);
            if (k < 3) { P->metal += 160; be_log(g, BE_LOG_GOOD, "Explorers find rich ore: +160 metal"); *msg = "+160 metal"; }
            else if (k < 6) { P->science += 240; be_log(g, BE_LOG_GOOD, "Explorers return with maps: +240 sci"); *msg = "+240 science"; }
            else if (k < 8) {
                for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].alive) rel_add(g, n, 0, 8);
                be_log(g, BE_LOG_GOOD, "Our explorers are guests at every court"); *msg = "Every nation likes us more";
            } else { be_log(g, BE_LOG_BAD, "The explorers of %s never return", g->city[a].name); *msg = "They never return"; }
        }
        break;
    case BE_D_GOLD_RUSH: {
        be_city_t *c = &g->city[a];
        if (opt == 0) {
            P->gold += 180; c->health = (uint8_t)clampi(c->health - 18, 0, 100);
            be_log(g, BE_LOG_GOOD, "Gold rush near %s: +180 gold", c->name);
        } else {
            c->happy = (uint8_t)clampi(c->happy + 10, 0, 100); c->health = (uint8_t)clampi(c->health + 5, 0, 100);
            be_log(g, BE_LOG_INFO, "The hills near %s stay green", c->name);
        }
        break;
    }
    case BE_D_ARTIST:
        if (opt == 0) {
            if (P->gold < 60) { *msg = "Not enough gold"; return false; }
            P->gold -= 60; P->prestige = (uint16_t)clampi(P->prestige + 25, 0, 60000);
            g->city[a].happy = (uint8_t)clampi(g->city[a].happy + 12, 0, 100);
            be_log(g, BE_LOG_GOOD, "People travel far to see the great hall of %s", g->city[a].name);
        }
        break;
    case BE_D_EXCHANGE:
        if (opt == 0) {
            P->science += 160; g->nation[a].tech_pts += 600; rel_add(g, a, 0, 15);
            be_log(g, BE_LOG_GOOD, "Scholars of %s teach in our halls: +160 sci", g->nation[a].name);
        } else rel_add(g, a, 0, -6);
        break;
    case BE_D_TAX_REVOLT: {
        be_city_t *c = &g->city[a];
        if (opt == 0) {
            g->laws &= (uint16_t)~(1u << BE_L_HIGH_TAXES);
            c->happy = (uint8_t)clampi(c->happy + 15, 0, 100);
            be_log(g, BE_LOG_GOOD, "The High Taxes law is gone. %s celebrates", c->name);
        } else {
            c->happy = (uint8_t)clampi(c->happy - 15, 0, 100);
            P->gold += 60;
            be_log(g, BE_LOG_BAD, "The guard clears the squares of %s", c->name);
        }
        break;
    }
    case BE_D_WORKS:
        if (!g->ext2.work[0]) break;
        if (opt == 0) {
            if (P->gold < 80) { *msg = "Not enough gold"; return false; }
            P->gold -= 80;
            g->ext2.work_done[0] = (uint8_t)clampi(g->ext2.work_done[0] + 6, 0, BE_WORK_MONTHS - 1);
            *msg = "Six months faster";
        } else if (rnd(g, 2)) {
            g->ext2.work_done[0] = (uint8_t)clampi(g->ext2.work_done[0] - 3, 0, BE_WORK_MONTHS);
            be_log(g, BE_LOG_BAD, "A scaffold falls: three months are lost");
        }
        break;
    case BE_D_PLOT: {
        bool hero = g->plot_flags & 1;
        int ch = a;
        if (ch >= 4) {
            const be_tale_ch_t *e = be_plot_end(g->era, ch, g->plot_flags);
            if (!apply_fx(g, e, opt, player_city_random(g), msg)) return false;
            if (opt == 0) g->plot_flags |= (uint8_t)(1u << ch);
            log_choice(g, "Story", ch + 1, BE_CHAPTERS, e->opt[opt ? 1 : 0]);
            g->plot_step = (uint8_t)(ch + 1);
            if (g->plot_step == BE_CHAPTERS) unlock(g, 24);
            break;
        }
        if (opt == 0 && ch <= 1) {
            int cost = ch == 0 ? 50 : 80;
            if (P->gold < cost) { *msg = "Not enough gold"; return false; }
            P->gold -= cost;
        }
        if (opt == 0 && ch == 3 && !hero && P->gold < 150) { *msg = "Not enough gold"; return false; }
        if (opt == 0) g->plot_flags |= (uint8_t)(1u << ch);
        int rival = 1 + rnd(g, BE_NATIONS - 1);
        switch (ch) {
        case 0: *msg = opt ? "They walk away" : "A new friend"; break;
        case 1: if (opt == 0) { P->science += 140; *msg = "+140 science"; } else { P->prestige = (uint16_t)clampi(P->prestige + 10, 0, 60000); *msg = "Kept quiet"; } break;
        case 2:
            if (opt == 0) {
                if (hero) { P->prestige = (uint16_t)clampi(P->prestige + 20, 0, 60000); *msg = "The warning was true"; }
                else { P->army -= P->army / 20; *msg = "Arrested. Some troops grumble"; }
            } else if (hero || rnd(g, 2)) {
                int32_t lost = P->army * 3 / 10;
                P->army -= lost;
                if (g->nation[rival].alive) g->nation[rival].army += lost;
                be_log(g, BE_LOG_WAR, "A traitor leads %ld soldiers over to %s", (long)lost, g->nation[rival].name);
                *msg = "Betrayed!";
            } else *msg = "The general stays loyal";
            break;
        default:
            if (hero) {
                if (opt == 0) { P->fuel += 200; P->science += 200; g->celebrate = 3; *msg = "+200 fuel, +200 science"; }
                else { P->prestige = (uint16_t)clampi(P->prestige + 40, 0, 60000); *msg = "Prestige +40"; }
            } else if (opt == 0) {
                P->gold -= 150; *msg = "Peace bought";
            } else {
                P->army -= P->army / 5;
                if (g->nation[rival].alive) { g->nation[rival].army -= g->nation[rival].army / 4; g->nation[rival].rel[0] = -60; }
                *msg = "A hard fight";
            }
            break;
        }
        log_choice(g, "Story", ch + 1, BE_CHAPTERS, be_plot_option(g->era, ch, g->plot_flags | (hero ? 1 : 0), opt));
        g->plot_step = (uint8_t)(ch + 1);
        break;
    }
    default: break;
    }
    g->decision = BE_D_NONE;
    return true;
}

/* ------------------------------------------------------------------ */
/* space                                                               */
/* ------------------------------------------------------------------ */
bool be_mars_window(const be_game_t *g) { return (g->months % 26) < 3; }
int be_months_to_mars_window(const be_game_t *g)
{
    int m = (int)(g->months % 26);
    return m < 3 ? 0 : 26 - m;
}

static int mission_fuel(const be_game_t *g, int kind)
{
    static const int f[BE_M_COUNT] = { 20, 40, 90, 40, 90 };
    int v = f[kind];
    if ((kind == BE_M_MARS_CREW || kind == BE_M_MARS_CARGO) && be_has_tech(g, BE_T_NUCLEAR_DRIVE)) v = v * 6 / 10;
    return v;
}

int be_mission_chance(const be_game_t *g, int kind)
{
    static const int base[BE_M_COUNT] = { 85, 78, 68, 84, 74 };
    int c = base[kind];
    if (be_has_tech(g, BE_T_ORBITAL)) c += 8;
    if (be_has_tech(g, BE_T_COMPUTING)) c += 4;
    if (kind == BE_M_MOON_CREW || kind == BE_M_MARS_CREW) c += title_skill(g, 4) / 5;
    c += g->launches / 4 > 6 ? 6 : g->launches / 4;   // experience
    if (be_has_wonder(g, BE_PLAYER, BE_W_SKYPORT)) c += 6;
    return clampi(c, 5, 97);
}

bool be_mission_allowed(const be_game_t *g, int kind, const char **why)
{
    const char *w = NULL;
    if (!be_has_tech(g, BE_T_ROCKETRY)) w = "Needs Rocketry";
    else if ((kind == BE_M_MOON_CREW) && !be_has_tech(g, BE_T_LIFE_SUPPORT)) w = "Needs Life Support";
    else if (kind == BE_M_MARS_CREW && !be_has_tech(g, BE_T_MARS_HABITAT)) w = "Needs Mars Habitat";
    else if (kind == BE_M_MOON_CARGO && !g->moon_city) w = "No Moon base yet";
    else if (kind == BE_M_MARS_CARGO && !g->mars_city) w = "No Mars base yet";
    else if ((kind == BE_M_MARS_CREW || kind == BE_M_MARS_CARGO) && !be_mars_window(g)) w = "Wait for Mars window";
    else if (!g->rockets) w = "No rocket ready";
    else if (g->nation[0].fuel < mission_fuel(g, kind)) w = "Not enough fuel";
    else {
        int k = 0;
        for (int i = 0; i < BE_MISSIONS; i++) k += g->mis[i].used;
        if (k >= BE_MISSIONS) w = "Too many flights";
    }
    if (why) *why = w;
    return w == NULL;
}

// a healthy adult from one of our Earth cities moves to colony ci (they count in its crew)
static int send_volunteer(be_game_t *g, int ci)
{
    int best = -1, bs = -1;
    for (int i = 0; i < BE_CITIZENS; i++) {
        const be_citizen_t *p = &g->cit[i];
        if (!p->used || p->age < 18 || p->age > 45 || p->title || p->health < 50) continue;
        const be_city_t *h = &g->city[p->city];
        if (h->owner != BE_PLAYER || h->site != BE_SITE_EARTH) continue;
        int sc = p->skill + (p->role == BE_R_ASTRONAUT ? 60 : 0) + rnd(g, 30);
        if (sc > bs) { bs = sc; best = i; }
    }
    if (best < 0) return -1;
    be_citizen_t *p = &g->cit[best];
    p->city = (uint8_t)ci;
    p->flags |= BE_CF_SETTLER;
    be_log(g, BE_LOG_SPACE, "%s %s arrives at %s", p->first, g->fam[p->family].name, g->city[ci].name);
    return best;
}

static int found_colony(be_game_t *g, int site)
{
    for (int i = 0; i < BE_CITIES; i++) {
        if (g->city[i].used) continue;
        be_city_t *c = &g->city[i];
        memset(c, 0, sizeof(*c));
        c->used = 1;
        c->owner = 0;
        c->site = (uint8_t)site;
        static const char *const nm[BE_ERA_COUNT][2] = { { "Selene Base", "Ares Station" }, { "Cloud Keep", "Aerie Hold" },
                                                          { "Fort Haven", "Port Hope" }, { "Moonfall Base", "New Dawn" } };
        snprintf(c->name, BE_NAME, "%s", nm[g->era % BE_ERA_COUNT][site == BE_SITE_MOON ? 0 : 1]);
        c->lvl[BE_B_HABITAT] = 1; c->lvl[BE_B_OXYGEN] = 1; c->lvl[BE_B_ICE] = 1; c->lvl[BE_B_SOLAR] = 1;
        c->o2 = 80; c->water = 60; c->cfood = 0;
        c->happy = 70; c->health = 80;
        return i;
    }
    return -1;
}

static void mission_arrive(be_game_t *g, be_mission_t *m)
{
    bool mars = m->kind == BE_M_MARS_CREW || m->kind == BE_M_MARS_CARGO;
    uint8_t *slot = mars ? &g->mars_city : &g->moon_city;
    if (m->kind == BE_M_MOON_CREW || m->kind == BE_M_MARS_CREW) {
        int ci = *slot ? *slot - 1 : -1;
        if (ci < 0) {
            ci = found_colony(g, mars ? BE_SITE_MARS : BE_SITE_MOON);
            if (ci < 0) return;
            *slot = (uint8_t)(ci + 1);
            g->achievements |= mars ? BE_ACH_MARS : BE_ACH_MOON;
            g->nation[0].prestige = (uint16_t)clampi(g->nation[0].prestige + (mars ? 120 : 60), 0, 60000);
            be_log(g, BE_LOG_SPACE, "%s founded on %s!", g->city[ci].name, mars ? "Mars" : "the Moon");
            if (mars) {
                bool first = true;
                for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].space_stage >= 3) first = false;
                if (first) { g->achievements |= BE_ACH_FIRST_MARS; be_log(g, BE_LOG_SPACE, "First humans on Mars are ours!"); }
            }
        } else {
            be_log(g, BE_LOG_SPACE, "%d colonists land at %s", m->crew, g->city[ci].name);
        }
        g->city[ci].pop += m->crew;
        g->city[ci].cfood += m->cargo;
        for (int k = 0; k < 2 && k < m->crew - 1; k++) send_volunteer(g, ci);   // people we can follow
        if (m->commander && g->cit[m->commander - 1].used) {
            g->cit[m->commander - 1].city = (uint8_t)ci;
            g->cit[m->commander - 1].flags |= BE_CF_SETTLER;
            be_log(g, BE_LOG_SPACE, "Commander %s steps out onto %s", g->cit[m->commander - 1].first, mars ? "Mars" : "the Moon");
        }
    } else {
        int ci = *slot ? *slot - 1 : -1;
        if (ci < 0) { be_log(g, BE_LOG_SPACE, "Cargo lost: no base to land at"); return; }
        be_city_t *c = &g->city[ci];
        c->cfood += m->cargo; c->o2 += m->cargo / 2; c->water += m->cargo / 2;
        be_log(g, BE_LOG_SPACE, "Supplies land at %s", c->name);
    }
}

static void space_step(be_game_t *g)
{
    if (g->rocket_build) {
        g->rocket_build--;
        if (!g->rocket_build) { g->rockets++; be_log(g, BE_LOG_SPACE, "A new rocket stands on the pad"); }
    }
    for (int i = 0; i < BE_MISSIONS; i++) {
        be_mission_t *m = &g->mis[i];
        if (!m->used) continue;
        if (m->eta) m->eta--;
        if (!m->eta) { mission_arrive(g, m); m->used = 0; }
    }
    if (g->months % 26 == 0 && be_has_tech(g, BE_T_MARS_HABITAT))
        be_log(g, BE_LOG_SPACE, "The Mars launch window is open (3 months)");
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].site != BE_SITE_EARTH) colony_step(g, i);
    if (g->mars_city && !(g->achievements & BE_ACH_INDEPENDENT)) {
        be_city_t *c = &g->city[g->mars_city - 1];
        if (c->pop >= 40 && c->selfsuff >= 12) {
            g->achievements |= BE_ACH_INDEPENDENT;
            g->nation[0].prestige = (uint16_t)clampi(g->nation[0].prestige + 300, 0, 60000);
            be_log(g, BE_LOG_SPACE, "%s declares itself a self-sustaining world!", c->name);
            end_reached(g, BE_END_COLONY, "A new world begins, far from home");
        }
    }
}

int be_colony_months_of_o2(const be_game_t *g, int ci)
{
    const be_city_t *c = &g->city[ci];
    int prod = c->lvl[BE_B_OXYGEN] * 12;
    int net = prod - c->pop;
    if (net >= 0) return 99;
    return c->o2 / -net;
}

/* ------------------------------------------------------------------ */
/* step                                                                */
/* ------------------------------------------------------------------ */
static void auto_develop(be_game_t *g, int ci);
static void check_achievements(be_game_t *g);

// is tech t needed (directly or through prerequisites) for target?
static bool leads_to(int t, int target)
{
    if (target < 0) return false;
    if (t == target) return true;
    return leads_to(t, k_tech[target].req1) || leads_to(t, k_tech[target].req2);
}
// research follows the road to Mars; cheapest useful science first
static int pick_research(const be_game_t *g)
{
    static const int8_t road[] = { BE_T_ROCKETRY, BE_T_LIFE_SUPPORT, BE_T_MARS_HABITAT, BE_T_HYDROPONICS, BE_T_TERRAFORMING, -1 };
    int target = g->ext2.research_goal ? g->ext2.research_goal - 1 : -1;
    if (target >= 0 && (target >= BE_T_COUNT || be_has_tech(g, target))) target = -1;
    for (int i = 0; target < 0 && road[i] >= 0; i++) if (!be_has_tech(g, road[i])) target = road[i];
    int best = -1;
    for (int pass = 0; pass < 2 && best < 0; pass++)
        for (int t = 0; t < BE_T_COUNT; t++)
            if (be_tech_available(g, t) && (pass || leads_to(t, target)) && (best < 0 || k_tech[t].cost < k_tech[best].cost)) best = t;
    return best;
}

static void work_done(be_game_t *g, int n)
{
    int w = g->ext2.work[n] - 1, ci = g->ext2.work_city[n];
    g->ext2.wonder_city[w] = (uint8_t)(ci + 1);
    g->ext2.wonder_year[w] = g->year;
    g->ext2.work[n] = 0;
    g->nation[n].prestige = (uint16_t)clampi(g->nation[n].prestige + 60, 0, 60000);
    be_log(g, n == BE_PLAYER ? BE_LOG_GOOD : BE_LOG_INFO, "%s completes the %s", g->city[ci].name, be_wonder_name(g->era, w));
    if (n == BE_PLAYER) {
        g->celebrate = 3;
        unlock(g, 25);
    }
    for (int k = 0; k < BE_NATIONS; k++) {          // the others came too late
        if (g->ext2.work[k] != w + 1) continue;
        g->ext2.work[k] = 0;
        if (k == BE_PLAYER) {
            int32_t cg, cm;
            be_wonder_cost(g, w, &cg, &cm);
            int32_t back = cg * g->ext2.work_done[k] / BE_WORK_MONTHS / 2;
            g->nation[0].gold += back;
            be_log(g, BE_LOG_BAD, "%s was first. We save %ld gold", g->nation[n].name, (long)back);
        }
    }
}

static void works_step(be_game_t *g)
{
    be_ext2_t *X = &g->ext2;
    for (int n = 0; n < BE_NATIONS; n++) {
        be_nation_t *N = &g->nation[n];
        if (!X->work[n]) {
            if (n == BE_PLAYER || !N->alive || g->month != n || g->months < 60 || !chance(g, 70)) continue;
            int w = rnd(g, BE_W_COUNT), ci = random_city_of(g, n);
            if (ci < 0 || g->city[ci].site != BE_SITE_EARTH || X->wonder_city[w] || be_city_wonder(g, ci) >= 0 || !ntech(g, n, k_wonder[w].tech)) continue;
            bool taken = false;
            for (int k = 0; k < BE_NATIONS; k++) if (X->work[k] && X->work_city[k] == ci) taken = true;
            if (taken) continue;
            X->work[n] = (uint8_t)(w + 1);
            X->work_city[n] = (uint8_t)ci;
            X->work_done[n] = 0;
            be_log(g, BE_LOG_INFO, "%s begins the %s in %s", N->name, be_wonder_name(g->era, w), g->city[ci].name);
            continue;
        }
        const be_city_t *c = &g->city[X->work_city[n]];
        if (!c->used || c->owner != n) {            // the city fell: the work is abandoned
            if (n == BE_PLAYER) be_log(g, BE_LOG_BAD, "The %s is abandoned", be_wonder_name(g->era, X->work[n] - 1));
            X->work[n] = 0;
            continue;
        }
        int32_t cg, cm;
        be_wonder_cost(g, X->work[n] - 1, &cg, &cm);
        cg /= BE_WORK_MONTHS; cm /= BE_WORK_MONTHS;
        if (n != BE_PLAYER) { if (g->months & 1) continue; cg = 0; cm = 0; }     // rivals build at half our pace
        if (N->gold < cg || N->metal < cm) continue;
        N->gold -= cg; N->metal -= cm;
        if (++X->work_done[n] >= BE_WORK_MONTHS) work_done(g, n);
    }
    int o = be_wonder_owner(g, BE_W_ASSEMBLY);
    if (g->month == 0 && o >= 0)
        for (int k = 0; k < BE_NATIONS; k++) if (k != o && g->nation[k].alive && !((g->nation[k].war >> o) & 1)) rel_add(g, k, o, 4);
    if (be_has_wonder(g, BE_PLAYER, BE_W_ARK))
        for (int i = 0; i < BE_CITIES; i++)
            if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site != BE_SITE_EARTH) {
                g->city[i].o2 = (int16_t)clampi(g->city[i].o2 + 4, 0, 2000);
                g->city[i].cfood = (int16_t)clampi(g->city[i].cfood + 4, 0, 2000);
            }
}

/* tales: each world tells four of its era's five tales, three chapters each */
int be_tale_current(const be_game_t *g)
{
    return g->ext2.tale_n >= BE_TALES_PER_WORLD ? -1 : g->ext4.tales[g->ext2.tale_n];
}
// Fills the order of the tales. The first keep of them stay: a world from before v8 has already told or begun those.
static void tale_order_new(be_game_t *g, int keep)
{
    uint8_t *t = g->ext4.tales;
    for (int i = keep; i < BE_TALES_PER_WORLD; i++) {
        bool again = true;
        while (again) {
            t[i] = (uint8_t)rnd(g, BE_TALES);
            again = false;
            for (int k = 0; k < i; k++) again |= t[k] == t[i];
        }
    }
}
static const be_tale_ch_t *tale_ch(const be_game_t *g)
{
    const be_tale_t *t = be_tale(g->era, be_tale_current(g));
    int st = g->ext2.tale_step, f = g->ext2.tale_flags;
    if (st == 0) return &t->ch1;
    if (st == 1) return &t->ch2[(f & 1) ? 0 : 1];
    return &t->ch3[((f & 1) ? 0 : 2) + ((f & 2) ? 0 : 1)];
}
static void tale_text(const be_game_t *g, char *buf, size_t n)
{
    if (be_tale_current(g) < 0) { snprintf(buf, n, "All is calm."); return; }
    snprintf(buf, n, tale_ch(g)->text, g->city[g->ext2.tale_city % BE_CITIES].name);
}
static const char *tale_option(const be_game_t *g, int opt)
{
    if (be_tale_current(g) < 0) return "OK";
    return tale_ch(g)->opt[opt ? 1 : 0];
}
static bool tale_decide(be_game_t *g, int opt, const char **msg)
{
    int t = be_tale_current(g);
    if (t < 0) return true;
    const be_tale_ch_t *ch = tale_ch(g);
    if (!apply_fx(g, ch, opt, g->ext2.tale_city % BE_CITIES, msg)) return false;
    if (opt == 0) g->ext2.tale_flags |= (uint8_t)(1u << g->ext2.tale_step);
    log_choice(g, be_tale_title(g->era, t), g->ext2.tale_step + 1, 3, ch->opt[opt ? 1 : 0]);
    if (++g->ext2.tale_step >= 3) {
        g->ext2.tale_step = 0;
        g->ext2.tale_flags = 0;
        g->ext2.tale_n++;
        if (g->ext2.tale_n >= 2) unlock(g, 29);
        g->ext2.tale_due = (uint16_t)(g->months + 60 + rnd(g, 60));
    } else {
        g->ext2.tale_due = (uint16_t)(g->months + 24 + rnd(g, 36));
    }
    return true;
}
static void tale_step(be_game_t *g)
{
    be_ext2_t *X = &g->ext2;
    if (g->decision != BE_D_NONE || be_tale_current(g) < 0 || g->months < X->tale_due) return;
    const be_city_t *c = &g->city[X->tale_city % BE_CITIES];
    if (X->tale_step == 0 || !c->used || c->owner != BE_PLAYER || c->site != BE_SITE_EARTH) {
        int ci = player_city_random(g);
        if (ci < 0 || g->city[ci].site != BE_SITE_EARTH) return;
        X->tale_city = (uint8_t)ci;
    }
    g->decision = BE_D_TALE;
    g->d_a = X->tale_step;
}

// every rival has fallen: a victory of its own
static void conquest_step(be_game_t *g)
{
    if ((g->ext2.won & 2) || g->game_over || be_rivals_alive(g) || be_nation_cities(g, 0) == 0) return;
    unlock(g, 28);
    end_reached(g, BE_END_CONQUEST, "The whole world is ours. Every rival has fallen");
}

// the era's story chapters arrive as the realm grows
static void story_step(be_game_t *g)
{
    if (g->decision != BE_D_NONE || g->plot_step >= BE_CHAPTERS) return;
    char b[48]; int pct;
    int st = be_goal(g, b, sizeof(b), &pct);
    static const uint16_t by_month[BE_CHAPTERS] = { 48, 240, 420, 600, 780, 960 };
    static const uint8_t by_stage[BE_CHAPTERS] = { 9, 2, 3, 4, 5, 5 };
    int c = g->plot_step;
    if (g->months >= by_month[c] || (c && st >= by_stage[c] && g->months >= by_month[c - 1] + 60)) {
        g->decision = BE_D_PLOT;
        g->d_a = (uint8_t)c;
    }
}

// rival rulers grow old; their heirs take over
static uint16_t hist_value(const be_game_t *g, int n, int what)
{
    if (!g->nation[n].alive) return 0;
    int32_t v;
    switch (what) {
    case BE_H_PEOPLE: v = be_nation_pop(g, n) / 10; break;
    case BE_H_ARMY: v = be_military_strength(g, n) / 2; break;
    case BE_H_SCIENCE: {
        v = 0;
        for (int i = 0; i < BE_CITIES; i++) {
            int32_t s;
            if (!g->city[i].used || g->city[i].owner != n) continue;
            be_city_flows(g, i, NULL, NULL, &s, NULL);
            v += s;
        }
        break;
    }
    default: v = be_nation_cities(g, n); break;
    }
    return (uint16_t)clampi(v, 0, 65535);
}
int32_t be_hist(const be_game_t *g, int n, int what, int i)
{
    static const uint8_t scale[BE_H_COUNT] = { 10, 2, 1, 1 };
    return i < 0 || i >= g->ext3.hist_n ? 0 : (int32_t)g->ext3.hist[n][what][i] * scale[what];
}
static void history_step(be_game_t *g)
{
    if (!g->ext3.hist_step) { g->ext3.hist_step = 1; g->ext3.hist_year0 = g->year; }
    if ((g->year - g->ext3.hist_year0) % g->ext3.hist_step) return;
    if (g->ext3.hist_n >= BE_HIST) {
        if (g->ext3.hist_step >= 128) return;
        for (int n = 0; n < BE_NATIONS; n++)
            for (int k = 0; k < BE_H_COUNT; k++)
                for (int i = 0; i < BE_HIST / 2; i++) g->ext3.hist[n][k][i] = g->ext3.hist[n][k][i * 2];
        g->ext3.hist_n = BE_HIST / 2;
        g->ext3.hist_step = (uint8_t)(g->ext3.hist_step * 2);
        if ((g->year - g->ext3.hist_year0) % g->ext3.hist_step) return;
    }
    for (int n = 0; n < BE_NATIONS; n++)
        for (int k = 0; k < BE_H_COUNT; k++) g->ext3.hist[n][k][g->ext3.hist_n] = hist_value(g, n, k);
    g->ext3.hist_n++;
}

static void leaders_step(be_game_t *g)
{
    for (int n = 1; n < BE_NATIONS; n++) {
        be_nation_t *N = &g->nation[n];
        if (!N->alive) continue;
        N->leader_age++;
        if (N->leader_age > 62 && chance(g, (N->leader_age - 60) * 40)) {
            char old[10];
            snprintf(old, sizeof(old), "%s", N->leader);
            snprintf(N->leader, sizeof(N->leader), "%s", k_first[rnd(g, NELEM(k_first))]);
            N->leader_age = (uint8_t)(25 + rnd(g, 20));
            if (rnd(g, 3) == 0) N->leader_trait = (uint8_t)rnd(g, 3);
            be_log(g, BE_LOG_INFO, "%s of %s dies. %s %s now rules", old, N->name, be_leader_title(g->era, N->leader_trait), N->leader);
        }
    }
}

void be_step(be_game_t *g)
{
    if (g->decision != BE_D_NONE || g->game_over || g->ext.ended == 1) return;   // the ending screen waits too
    g->months++;
    g->month++;
    if (g->month >= 12) { g->month = 0; g->year++; }

    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].site == BE_SITE_EARTH) earth_city_step(g, i);

    for (int n = 0; n < BE_NATIONS; n++) {
        be_nation_t *N = &g->nation[n];
        if (!N->alive) continue;
        int upkeep = N->army / 25;
        if (nlaw(g, n, BE_L_SCIENCE)) upkeep += N->gold > 0 ? 3 : 0;
        if (n == BE_PLAYER && be_has_law(g, BE_L_HEALTHCARE)) upkeep += be_nation_cities(g, n) * 2;
        if (n == BE_PLAYER && be_has_law(g, BE_L_SPACE_ACT)) upkeep += 4;
        N->gold -= upkeep;
        for (int k = 0; k < BE_NATIONS; k++)
            if ((N->pact >> k) & 1) {
                int earn = (nlaw(g, n, BE_L_FREE_TRADE) ? 14 : 7) * (g->ext4.age == BE_AGE_TRADE ? 2 : 1);
                N->gold += earn;
                if (n == BE_PLAYER) g->ext4.trade += (uint32_t)earn;
            }
        if (N->gold < 0) {
            int lost = N->army / 20;
            N->army -= lost;
            N->gold = 0;
            if (n == BE_PLAYER && lost) be_log(g, BE_LOG_BAD, "Unpaid soldiers desert: -%d", lost);
        }
        if (N->food < 0) {
            if (n == BE_PLAYER && !g->famine_cd) { be_log(g, BE_LOG_BAD, "Famine! The granaries are empty"); g->famine_cd = 12; }
            N->food = 0;
        }
        if (n == BE_PLAYER && g->famine_cd) g->famine_cd--;
        if (N->food > 20000) N->food = 20000;
        if (n != BE_PLAYER) ai_step(g, n);
    }

    // player research picks itself: the cheapest science we can study next
    if (g->research < 0) g->research = (int8_t)pick_research(g);
    // spare food is sold abroad
    if (g->nation[0].food > 1500) {
        int32_t sell = (g->nation[0].food - 1500) / 20;
        g->nation[0].food -= sell;
        g->nation[0].gold += sell / 4;
    }
    if (g->nation[0].metal > 800) {
        int32_t sell = (g->nation[0].metal - 800) / 20;
        g->nation[0].metal -= sell;
        g->nation[0].gold += sell / 2;
    }
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == BE_PLAYER && (int)((g->months + (uint32_t)i) % 3) == 0) auto_develop(g, i);
    // friendly rivals sign trade pacts on their own
    for (int n = 1; n < BE_NATIONS; n++) {
        be_nation_t *P = &g->nation[0], *T = &g->nation[n];
        if (T->alive && T->rel[0] >= 30 && !((P->pact >> n) & 1) && !((P->war >> n) & 1)) {
            P->pact |= (uint8_t)(1u << n); T->pact |= 1u;
            be_log(g, BE_LOG_GOOD, "%s signs a trade pact with us", T->name);
        }
    }
    if (be_has_tech(g, BE_T_ASTEROID_MINING) && (g->achievements & BE_ACH_SATELLITE)) {
        g->nation[0].fuel += 10; g->nation[0].metal += 15;
    }
    if (g->celebrate) g->celebrate--;
    if (g->launch_fx) g->launch_fx--;
    if (g->mars_city && g->decision == BE_D_NONE && !be_has_ach(g, 15) && g->city[g->mars_city - 1].pop >= 20) {
        g->decision = BE_D_MARS_BABY; g->d_a = (uint8_t)(g->mars_city - 1);
    }
    check_achievements(g);
    if (g->research >= 0) {
        int cost = be_tech_cost(g->research);
        if (g->nation[0].science >= cost) {
            g->nation[0].science -= cost;
            g->techs |= 1u << g->research;
            be_log(g, BE_LOG_GOOD, "Discovered %s", be_tech_name(g->research));
            if (g->ext2.research_goal == g->research + 1) {
                be_log(g, BE_LOG_GOOD, "Our science goal is reached");
                g->ext2.research_goal = 0;
            }
            g->research = -1;
            if (g->techs == (1u << BE_T_COUNT) - 1 && !(g->achievements & BE_ACH_ALL_TECH)) {
                g->achievements |= BE_ACH_ALL_TECH;
                be_log(g, BE_LOG_GOOD, "Every known science is mastered");
            }
        }
    }

    space_step(g);
    for (int i = 0; i < BE_FAMILIES; i++) if (g->fam[i].used) family_step(g, i);
    for (int i = 0; i < BE_CITIZENS; i++) if (g->cit[i].used) citizen_step(g, i);
    // keep at least a few notable citizens around
    int alive = 0;
    for (int i = 0; i < BE_CITIZENS; i++) alive += g->cit[i].used;
    if (alive < 24) {
        int f = rnd(g, BE_FAMILIES);
        if (g->fam[f].used) new_citizen(g, f, g->fam[f].city, 18 + rnd(g, 20));
    }
    for (int i = 0; i < BE_CITIES; i++) if (g->ext.burn[i]) g->ext.burn[i]--;
    for (int i = 0; i < BE_BATTLES; i++) if (g->ext.battle[i].months) g->ext.battle[i].months--;
    diplomacy_step(g);
    echo_step(g);
    works_step(g);
    ages_step(g);
    rivals_step(g);
    random_event(g);
    story_step(g);
    tale_step(g);
    conquest_step(g);
    ends_step(g);
    if (g->month == 0) { leaders_step(g); history_step(g); }

    if (be_nation_cities(g, 0) == 0 && !g->moon_city && !g->mars_city) {
        g->game_over = 1;
        be_log(g, BE_LOG_BAD, "Your civilization has fallen");
    }
}

/* ------------------------------------------------------------------ */
/* init                                                                */
/* ------------------------------------------------------------------ */
void be_init(be_game_t *g, uint32_t seed) { be_init_world(g, seed, BE_ERA_SPACE, BE_MAPK_CONTINENTS, BE_RIV_MIXED); }

void be_init_world(be_game_t *g, uint32_t seed, int era, int map_kind, int rival_kind)
{
    memset(g, 0, sizeof(*g));
    g->era = (uint8_t)(era % BE_ERA_COUNT);
    g->map_kind = (uint8_t)(map_kind % BE_MAPK_COUNT);
    g->rival_kind = (uint8_t)(rival_kind % BE_RIV_COUNT);
    g->magic = BE_MAGIC;
    g->version = BE_SAVE_VERSION;
    g->size = (uint16_t)sizeof(*g);
    g->rng = seed ? seed : 1;
    for (int i = 0; i < 8; i++) rnext(g);
    g->year = (uint16_t)be_era_start_year(g->era);
    g->month = 0;
    g->research = -1;

    for (int n = 0; n < BE_NATIONS; n++) {
        be_nation_t *N = &g->nation[n];
        snprintf(N->name, BE_NAME, "%s", k_nation_names[n]);
        N->alive = 1;
        N->personality = n == 0 ? 1 : g->rival_kind == BE_RIV_MIXED ? (uint8_t)((n - 1 + rnd(g, 3)) % 3) : (uint8_t)(g->rival_kind - 1);
        snprintf(N->leader, sizeof(N->leader), "%s", k_first[rnd(g, NELEM(k_first))]);
        N->leader_age = (uint8_t)(35 + rnd(g, 20));
        N->leader_trait = N->personality;
        N->gold = 260; N->food = 400; N->metal = 100; N->fuel = 0; N->science = 0;
        N->army = 260 + rnd(g, 120);
        for (int k = 0; k < BE_NATIONS; k++) N->rel[k] = k == n ? 0 : (int8_t)(rnd(g, 41) - 15);
    }
    static const uint8_t owners[14] = { 0,1,2,3, 0,0,0, 1,1,1, 2,2, 3,3 };
    // pick a map with enough land, then place capitals far apart and other cities near them
    for (int attempt = 0; attempt < 40; attempt++) {
        g->map_seed = rnext(g);
        int land = 0;
        for (int y = 0; y < BE_MAP_H; y++)
            for (int x = 0; x < BE_MAP_W; x++) land += settle_ok(g, x, y, 0, 0);
        if (land < (g->map_kind == BE_MAPK_ISLANDS ? 110 : 150)) continue;
        bool ok = true;
        for (int i = 0; i < 14 && ok; i++) {
            bool placed = false;
            for (int t = 0; t < 400 && !placed; t++) {
                int x, y;
                if (i < 4) { x = rnd(g, BE_MAP_W); y = rnd(g, BE_MAP_H); }
                else { const be_city_t *cap = &g->city[owners[i]]; x = cap->x + rnd(g, 13) - 6; y = cap->y + rnd(g, 11) - 5; }
                if (x < 0 || y < 0 || x >= BE_MAP_W || y >= BE_MAP_H) continue;
                if (!settle_ok(g, x, y, i < 4 ? 9 - t / 80 : 3, i)) continue;
                g->city[i].x = (uint8_t)x; g->city[i].y = (uint8_t)y; placed = true;
            }
            ok = placed;
        }
        if (ok) break;
    }
    for (int i = 0; i < 14; i++) {
        be_city_t *c = &g->city[i];
        c->used = 1;
        make_city_name(g, c->name);
        c->owner = owners[i];
        c->site = BE_SITE_EARTH;
        c->pop = 900 + rnd(g, 1700);
        if (g->era == BE_ERA_FALL) c->pop = c->pop * 3 / 5;   // survivors among the ruins
        c->happy = (uint8_t)(55 + rnd(g, 15));
        c->health = (uint8_t)(55 + rnd(g, 15));
        c->lvl[BE_B_FARM] = (uint8_t)(c->pop / 960 + 1);
        c->lvl[BE_B_MINE] = 1;
        c->lvl[BE_B_MARKET] = 1;
        c->lvl[BE_B_LAB] = (uint8_t)rnd(g, 2);
        c->lvl[BE_B_BARRACKS] = 1;
    }
    // two or three families in every city; your cities get more
    for (int i = 0; i < 14; i++) {
        int k = g->city[i].owner == BE_PLAYER ? 3 : 2;
        for (int j = 0; j < k; j++) new_family(g, i, rnd(g, BE_R_ASTRONAUT));
    }
    for (int f = 0; f < BE_FAMILIES; f++) {
        if (!g->fam[f].used) continue;
        int k = g->city[g->fam[f].city].owner == BE_PLAYER ? 2 : 1;
        for (int j = 0; j < k; j++) new_citizen(g, f, g->fam[f].city, 18 + rnd(g, 40));
    }
    static const uint8_t first_focus[4] = { BE_F_SCIENCE, BE_F_FOOD, BE_F_INDUSTRY, BE_F_DEFENSE };
    for (int i = 0, k = 0; i < 14; i++)
        if (g->city[i].owner == BE_PLAYER) g->city[i].focus = first_focus[k++ & 3];
    g->cit[0].fav = 1;
    tale_order_new(g, 0);
    g->ext2.tale_due = (uint16_t)(g->months + 84 + rnd(g, 60));
    ages_new(g, 160);
    be_log(g, BE_LOG_INFO, "Year %d. The %s looks to the stars", g->year, g->nation[0].name);
}

/* ------------------------------------------------------------------ */
/* save / load                                                         */
/* ------------------------------------------------------------------ */
static uint32_t fnv(const uint8_t *p, size_t n)
{
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < n; i++) { h ^= p[i]; h *= 16777619u; }
    return h;
}

size_t be_save(const be_game_t *g, uint8_t *buf, size_t cap)
{
    if (cap < sizeof(*g)) return 0;
    be_game_t *o = (be_game_t *)buf;
    memcpy(o, g, sizeof(*g));
    o->magic = BE_MAGIC;
    o->version = BE_SAVE_VERSION;
    o->size = (uint16_t)sizeof(*g);
    o->checksum = 0;
    o->checksum = fnv(buf, sizeof(*g));
    return sizeof(*g);
}

// Older saves have the same fields up to a later block, then the checksum. v4 ends before ext, v5 before ext2, v6 before ext3, v7 before ext4.
#define V4_SIZE (offsetof(be_game_t, ext) + sizeof(uint32_t))
#define V5_SIZE (offsetof(be_game_t, ext2) + sizeof(uint32_t))
_Static_assert(offsetof(be_game_t, ext) % 4 == 0 && offsetof(be_game_t, ext2) % 4 == 0, "old checksums sit at 4-byte offsets");
_Static_assert(V5_SIZE == 7656, "v5 saves were 7656 bytes: ext2 sits where their checksum was");
#define V6_SIZE (offsetof(be_game_t, ext3) + sizeof(uint32_t))
#define V7_SIZE (offsetof(be_game_t, ext4) + sizeof(uint32_t))
_Static_assert(V7_SIZE == 10924, "v7 saves were 10924 bytes: ext4 sits where their checksum was");
_Static_assert(offsetof(be_game_t, ext3) == offsetof(be_game_t, ext2) + sizeof(be_ext2_t), "a v6 checksum sat right after ext2");
_Static_assert(offsetof(be_game_t, checksum) == offsetof(be_game_t, ext4) + sizeof(be_ext4_t), "the checksum follows ext4");

// What version 0.6.0 for the Cardputer Zero (also called v5) kept where ext now begins.
typedef struct {
    uint8_t wonder_city[BE_W_COUNT];
    uint16_t wonder_year[BE_W_COUNT];
    uint8_t work[BE_NATIONS], work_city[BE_NATIONS], work_done[BE_NATIONS];
    uint8_t research_goal;
    uint8_t hist_n, hist_step;               // field by field: a nested be_ext3_t would sit one byte further on
    uint16_t hist_year0;
    uint16_t hist[BE_NATIONS][BE_H_COUNT][BE_HIST];
    uint32_t checksum;
} zero5_t;
#define ZERO5_AT offsetof(be_game_t, ext)
#define ZERO5_SIZE (ZERO5_AT + sizeof(zero5_t))
_Static_assert(ZERO5_SIZE == 10788, "0.6.0 worlds were 10788 bytes");

// checks a save of n bytes whose checksum is its last 4 bytes, computed with those bytes zeroed
static bool sum_ok(const uint8_t *buf, size_t n)
{
    uint32_t want, h = fnv(buf, n - 4);
    memcpy(&want, buf + n - 4, 4);
    for (int i = 0; i < 4; i++) h *= 16777619u;   // h ^= 0 for each zeroed byte
    return h == want;
}

// no copy of the game on the stack: the main task's stack is small
bool be_load(be_game_t *g, const uint8_t *buf, size_t n)
{
    uint32_t magic;
    uint16_t version, size;
    if (n < V4_SIZE) return false;
    memcpy(&magic, buf + offsetof(be_game_t, magic), 4);
    memcpy(&version, buf + offsetof(be_game_t, version), 2);
    memcpy(&size, buf + offsetof(be_game_t, size), 2);
    if (magic != BE_MAGIC || size != n) return false;
    size_t keep;
    if (version == BE_SAVE_VERSION && n == sizeof(*g)) keep = sizeof(*g);
    else if (version == 7 && n == V7_SIZE) keep = offsetof(be_game_t, ext4);
    else if (version == 6 && n == V6_SIZE) keep = offsetof(be_game_t, ext3);
    else if (version == 5 && n == ZERO5_SIZE) keep = ZERO5_AT;
    else if (version == 5 && n == V5_SIZE) keep = offsetof(be_game_t, ext2);
    else if (version == 4 && n == V4_SIZE) keep = offsetof(be_game_t, ext);
    else return false;
    if (!sum_ok(buf, n)) return false;
    memset(g, 0, sizeof(*g));
    memcpy(g, buf, keep);
    g->checksum = 0;
    if (version != BE_SAVE_VERSION) {
        g->version = BE_SAVE_VERSION;
        g->size = (uint16_t)sizeof(*g);
        if (version < 6 && (g->achievements & BE_ACH_INDEPENDENT)) { g->ext2.won |= 1; if (keep == offsetof(be_game_t, ext)) g->ext.ended = 2; }
        if (n == ZERO5_SIZE) {
            zero5_t z;
            memcpy(&z, buf + ZERO5_AT, sizeof(z));
            memcpy(g->ext2.wonder_city, z.wonder_city, sizeof(z.wonder_city));
            memcpy(g->ext2.wonder_year, z.wonder_year, sizeof(z.wonder_year));
            memcpy(g->ext2.work, z.work, sizeof(z.work));
            memcpy(g->ext2.work_city, z.work_city, sizeof(z.work_city));
            memcpy(g->ext2.work_done, z.work_done, sizeof(z.work_done));
            g->ext2.research_goal = z.research_goal;
            g->ext3.hist_n = z.hist_n;
            g->ext3.hist_step = z.hist_step;
            g->ext3.hist_year0 = z.hist_year0;
            memcpy(g->ext3.hist, z.hist, sizeof(z.hist));
        }
        // older worlds get their (further) tales and their first new age from now on
        if (version >= 6) { g->ext4.tales[0] = g->ext2.tale_order & 3; g->ext4.tales[1] = g->ext2.tale_order >> 2 & 3; }
        tale_order_new(g, version >= 6 ? 2 : 0);
        if (version < 6) g->ext2.tale_due = (uint16_t)(g->months + 84 + rnd(g, 60));
        ages_new(g, 24);
        if (g->ext.recorded) { g->ext4.rec_won = (uint8_t)(g->ext.recorded - 1); g->ext.recorded = 1; }     // it used to hold both
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* player actions                                                      */
/* ------------------------------------------------------------------ */
bool be_building_allowed(const be_game_t *g, int ci, int b)
{
    const be_city_t *c = &g->city[ci];
    if (!c->used || c->owner != 0 || b < 0 || b >= BE_B_COUNT) return false;
    if (c->site == BE_SITE_EARTH) {
        if (b > BE_B_REFINERY && b != BE_B_HOSPITAL && b != BE_B_THEATRE) return false;
        if (b == BE_B_REFINERY && !be_has_tech(g, BE_T_ROCKETRY)) return false;
        return true;
    }
    if (b == BE_B_MINE || b == BE_B_LAB) return true;
    if (b == BE_B_GREENHOUSE) return be_has_tech(g, BE_T_LIFE_SUPPORT);
    return b >= BE_B_HABITAT;
}

void be_building_cost(const be_game_t *g, int ci, int b, int32_t *gold, int32_t *metal)
{
    const be_city_t *c = &g->city[ci];
    int mult = c->lvl[b] + 1;
    int32_t cg = k_bld_gold[b] * mult, cm = k_bld_metal[b] * mult;
    if (c->site == BE_SITE_MARS) { cg = cg * 3 / 2; cm = cm * 3 / 2; }
    if (be_has_tech(g, BE_T_ROBOTICS)) { cg = cg * 4 / 5; cm = cm * 4 / 5; }
    *gold = cg; *metal = cm;
}

bool be_act_build(be_game_t *g, int ci, int b, const char **msg)
{
    if (!be_building_allowed(g, ci, b)) { *msg = "Not possible here"; return false; }
    be_city_t *c = &g->city[ci];
    if (c->lvl[b] >= 9) { *msg = "Already at max level"; return false; }
    int32_t cg, cm;
    be_building_cost(g, ci, b, &cg, &cm);
    be_nation_t *P = &g->nation[0];
    if (P->gold < cg) { *msg = "Not enough gold"; return false; }
    if (P->metal < cm) { *msg = "Not enough metal"; return false; }
    P->gold -= cg; P->metal -= cm;
    c->lvl[b]++;
    *msg = "Built";
    return true;
}

bool be_act_research(be_game_t *g, int t, const char **msg)
{
    if (!be_tech_available(g, t)) { *msg = be_has_tech(g, t) ? "Already known" : "Prerequisites missing"; return false; }
    g->research = (int8_t)t;
    *msg = "Research started";
    return true;
}

int be_research_progress_pct(const be_game_t *g)
{
    if (g->research < 0) return 0;
    int c = be_tech_cost(g->research);
    return clampi(g->nation[0].science * 100 / (c ? c : 1), 0, 100);
}

bool be_act_toggle_law(be_game_t *g, int l, const char **msg)
{
    if (l < 0 || l >= BE_L_COUNT) return false;
    if (be_has_law(g, l)) { g->laws &= (uint16_t)~(1u << l); *msg = "Law repealed"; return true; }
    if (be_law_count(g) >= BE_MAX_LAWS) { *msg = "Max 3 laws, repeal one"; return false; }
    if (l == BE_L_SPACE_ACT && !be_has_tech(g, BE_T_ROCKETRY)) { *msg = "Needs Rocketry"; return false; }
    g->laws |= (uint16_t)(1u << l);
    be_log(g, BE_LOG_INFO, "New law: %s", k_law[l]);
    *msg = "Law passed";
    return true;
}

static int32_t rk_gold(const be_game_t *g) { return (be_has_tech(g, BE_T_SPACE_ELEVATOR) ? BE_ROCKET_GOLD / 2 : BE_ROCKET_GOLD) * (be_has_wonder(g, BE_PLAYER, BE_W_SKYPORT) ? 2 : 3) / 3; }
static int32_t rk_metal(const be_game_t *g) { return (be_has_tech(g, BE_T_SPACE_ELEVATOR) ? BE_ROCKET_METAL / 2 : BE_ROCKET_METAL) * (be_has_wonder(g, BE_PLAYER, BE_W_SKYPORT) ? 2 : 3) / 3; }

bool be_act_build_rocket(be_game_t *g, const char **msg)
{
    be_nation_t *P = &g->nation[0];
    if (!be_has_tech(g, BE_T_ROCKETRY)) { *msg = "Needs Rocketry"; return false; }
    if (g->rocket_build) { *msg = "A rocket is being built"; return false; }
    if (g->rockets >= 3) { *msg = "The pad is full (3)"; return false; }
    if (P->gold < rk_gold(g)) { *msg = "Not enough gold"; return false; }
    if (P->metal < rk_metal(g)) { *msg = "Not enough metal"; return false; }
    P->gold -= rk_gold(g); P->metal -= rk_metal(g);
    g->rocket_build = be_has_tech(g, BE_T_SPACE_ELEVATOR) ? 2 : be_has_law(g, BE_L_SPACE_ACT) ? 3 : 4;
    *msg = "Rocket under construction";
    return true;
}

bool be_act_launch(be_game_t *g, int kind, const char **msg)
{
    const char *why;
    if (kind < 0 || kind >= BE_M_COUNT) return false;
    if (!be_mission_allowed(g, kind, &why)) { *msg = why; return false; }
    be_nation_t *P = &g->nation[0];
    bool crew = kind == BE_M_MOON_CREW || kind == BE_M_MARS_CREW;
    bool cargo = kind == BE_M_MOON_CARGO || kind == BE_M_MARS_CARGO;
    int food_need = crew ? 60 : cargo ? 120 : 0;
    if (P->food < food_need + 20) { *msg = "Not enough food to load"; return false; }
    int src = player_city_any(g);
    if (crew && (src < 0 || g->city[src].pop < 300)) { *msg = "No city can spare crew"; return false; }

    P->fuel -= mission_fuel(g, kind);
    P->food -= food_need;
    g->rockets--;
    g->launches++;
    int cmd = titled(g, 4, -1);
    if (rnd(g, 100) >= be_mission_chance(g, kind)) {
        g->failures++;
        if (crew) {
            int lost = kind == BE_M_MARS_CREW ? 12 : 10;
            g->city[src].pop -= lost;
            g->died += (uint32_t)lost;
            if (cmd >= 0) kill_citizen(g, cmd, "was lost in a launch disaster");
        }
        be_log(g, BE_LOG_BAD, "%s launch failed", k_mission[kind]);
        *msg = "Launch failed!";
        return true;
    }
    if (kind == BE_M_SATELLITE) {
        g->launch_fx = 2;
        P->science += 150;
        P->prestige = (uint16_t)clampi(P->prestige + 15, 0, 60000);
        if (!(g->achievements & BE_ACH_SATELLITE)) {
            g->achievements |= BE_ACH_SATELLITE;
            be_log(g, BE_LOG_SPACE, "Our first satellite circles the Earth");
        } else {
            be_log(g, BE_LOG_SPACE, "Satellite in orbit: +150 sci");
        }
        *msg = "Satellite in orbit";
        return true;
    }
    for (int i = 0; i < BE_MISSIONS; i++) {
        be_mission_t *m = &g->mis[i];
        if (m->used) continue;
        memset(m, 0, sizeof(*m));
        m->used = 1;
        m->kind = (uint8_t)kind;
        bool mars = kind == BE_M_MARS_CREW || kind == BE_M_MARS_CARGO;
        m->eta = mars ? (be_has_tech(g, BE_T_NUCLEAR_DRIVE) ? 4 : 6) : 1;
        m->cargo = (int16_t)food_need;
        if (crew) {
            m->crew = kind == BE_M_MARS_CREW ? 12 : 10;
            g->city[src].pop -= m->crew;
            if (cmd >= 0) { m->commander = (uint8_t)(cmd + 1); g->cit[cmd].title = 0; g->cit[cmd].role = BE_R_ASTRONAUT; }
        }
        be_log(g, BE_LOG_SPACE, "Liftoff! %s, arriving in %d mo", k_mission[kind], m->eta);
        g->launch_fx = 2;
        break;
    }
    *msg = "Liftoff!";
    return true;
}

bool be_act_recruit(be_game_t *g, const char **msg)
{
    be_nation_t *P = &g->nation[0];
    int src = player_city_any(g);
    if (src < 0) { *msg = "No city to recruit from"; return false; }
    if (P->gold < 40 || P->metal < 10) { *msg = "Needs 40 gold, 10 metal"; return false; }
    P->gold -= 40; P->metal -= 10; P->army += 60;
    g->city[src].pop -= 60;
    *msg = "+60 soldiers";
    return true;
}

int be_goal_steps(const be_game_t *g, int t)
{
    int k = 0;
    for (int i = 0; i < BE_T_COUNT; i++) k += !be_has_tech(g, i) && leads_to(i, t);
    return k;
}

bool be_act_goal(be_game_t *g, int t, const char **msg)
{
    if (t < 0 || t >= BE_T_COUNT || be_has_tech(g, t)) { *msg = "Already known"; return false; }
    if (g->ext2.research_goal == t + 1) {
        g->ext2.research_goal = 0;
        g->research = (int8_t)pick_research(g);
        *msg = "Back to the road to the stars";
        return true;
    }
    g->ext2.research_goal = (uint8_t)(t + 1);
    g->research = (int8_t)pick_research(g);
    *msg = g->research == t ? "Our scholars start today" : "Our scholars know the way";
    return true;
}

bool be_wonder_can(const be_game_t *g, int ci, int w, const char **why)
{
    const char *y = NULL;
    const be_city_t *c = &g->city[ci];
    if (w < 0 || w >= BE_W_COUNT || !c->used || c->owner != BE_PLAYER || c->site != BE_SITE_EARTH) y = "Not possible here";
    else if (g->ext2.wonder_city[w]) y = "It already stands";
    else if (g->ext2.work[0]) y = "One great work at a time";
    else if (be_city_wonder(g, ci) >= 0) y = "This city has its great work";
    else if (!be_has_tech(g, k_wonder[w].tech)) y = "We lack the science";
    if (why) *why = y ? y : "";
    return !y;
}
bool be_act_wonder(be_game_t *g, int ci, int w, const char **msg)
{
    if (!be_wonder_can(g, ci, w, msg)) return false;
    g->ext2.work[0] = (uint8_t)(w + 1);
    g->ext2.work_city[0] = (uint8_t)ci;
    g->ext2.work_done[0] = 0;
    be_log(g, BE_LOG_GOOD, "Work on the %s begins in %s", be_wonder_name(g->era, w), g->city[ci].name);
    *msg = "The work begins";
    return true;
}
int32_t be_rush_cost(const be_game_t *g)
{
    if (!g->ext2.work[0]) return 0;
    int32_t cg, cm;
    be_wonder_cost(g, g->ext2.work[0] - 1, &cg, &cm);
    return cg * 5 / BE_WORK_MONTHS * 2;
}
bool be_act_rush_wonder(be_game_t *g, const char **msg)
{
    if (!g->ext2.work[0]) { *msg = "Nothing under construction"; return false; }
    int32_t cost = be_rush_cost(g);
    if (g->nation[0].gold < cost) { *msg = "Not enough gold"; return false; }
    g->nation[0].gold -= cost;
    int d = g->ext2.work_done[0] + 5;
    g->ext2.work_done[0] = (uint8_t)clampi(d, 0, BE_WORK_MONTHS);
    *msg = "Five months faster";
    if (d >= BE_WORK_MONTHS) { work_done(g, BE_PLAYER); *msg = "It is finished!"; }
    return true;
}

const char *be_building_desc(int b)
{
    static const char *const d[BE_B_COUNT] = {
        "+24 food a month", "+8 metal a month", "+5 science a month", "+6 gold a month, mood +2", "Trains soldiers, guards the city",
        "+6 rocket fuel a month", "Room for 20 colonists", "Air for 12 colonists", "Water for the colony", "Food for the colony", "Power for the colony",
        "Health +4", "Mood +3",
    };
    return b >= 0 && b < BE_B_COUNT ? d[b] : "";
}

bool be_act_attack(be_game_t *g, int ci, const char **msg)
{
    be_city_t *c = &g->city[ci];
    if (!c->used || c->owner == 0 || c->site != BE_SITE_EARTH) { *msg = "Not a target"; return false; }
    if (!((g->nation[0].war >> c->owner) & 1)) { *msg = "Not at war with them"; return false; }
    if (g->nation[0].army < 50) { *msg = "Army too small"; return false; }
    int32_t cost = be_attack_cost(g);
    if (g->nation[0].gold < cost) { *msg = "No gold for supplies"; return false; }
    g->nation[0].gold -= cost;
    if (g->ext.attacks < 250) g->ext.attacks++;
    for (int i = 0; i < BE_CITIES; i++)   // every offensive wears the people down
        if (g->city[i].used && g->city[i].owner == BE_PLAYER)
            g->city[i].happy = (uint8_t)clampi(g->city[i].happy - 2 - clampi(g->ext.attacks, 0, 8), 0, 100);
    bool win = battle(g, 0, c->owner, ci, 50);
    *msg = win ? "Victory! City taken" : "Our attack was repelled";
    return true;
}

bool be_act_diplo(be_game_t *g, int n, int what, const char **msg)
{
    if (n <= 0 || n >= BE_NATIONS || !g->nation[n].alive) { *msg = "No such nation"; return false; }
    be_nation_t *P = &g->nation[0], *T = &g->nation[n];
    bool war = (P->war >> n) & 1;
    switch (what) {
    case 0:
        if (P->gold < 60) { *msg = "Needs 60 gold"; return false; }
        P->gold -= 60; rel_add(g, n, 0, 15); *msg = "Gift received warmly"; return true;
    case 1:
        if (war) { *msg = "We are at war"; return false; }
        if ((P->pact >> n) & 1) { P->pact &= (uint8_t)~(1u << n); T->pact &= (uint8_t)~1u; rel_add(g, n, 0, -10); *msg = "Pact cancelled"; return true; }
        if (T->rel[0] < 20) { *msg = "They refuse (need 20)"; return false; }
        P->pact |= (uint8_t)(1u << n); T->pact |= 1u;
        be_log(g, BE_LOG_GOOD, "Trade pact with %s", T->name);
        *msg = "Trade pact signed"; return true;
    case 2:
        if (war) { *msg = "We are at war"; return false; }
        if ((P->ally >> n) & 1) { P->ally &= (uint8_t)~(1u << n); T->ally &= (uint8_t)~1u; rel_add(g, n, 0, -20); *msg = "Alliance ended"; return true; }
        if (T->rel[0] < 55 || !((P->pact >> n) & 1)) { *msg = "Need pact + 55 opinion"; return false; }
        P->ally |= (uint8_t)(1u << n); T->ally |= 1u;
        be_log(g, BE_LOG_GOOD, "Alliance with %s", T->name);
        *msg = "Alliance formed"; return true;
    case 3:
        if (war) { *msg = "Already at war"; return false; }
        declare_war(g, 0, n);
        *msg = "War declared"; return true;
    case 4:
        if (!war) { *msg = "We are at peace"; return false; }
        if (T->rel[0] > -40 || be_military_strength(g, n) * 10 < be_military_strength(g, 0) * 8 || T->war_months > 12) {
            make_peace(g, 0, n); *msg = "Peace agreed"; return true;
        }
        *msg = "They refuse peace"; return false;
    }
    return false;
}

bool be_act_care(be_game_t *g, int i, int what, const char **msg)
{
    be_citizen_t *c = &g->cit[i];
    if (!c->used) { *msg = "No one here"; return false; }
    be_nation_t *P = &g->nation[0];
    be_city_t *home = &g->city[c->city];
    if (what != 4 && home->owner != BE_PLAYER) { *msg = "Not one of your people"; return false; }
    switch (what) {
    case 0:
        if (home->site != BE_SITE_EARTH) {
            if (home->cfood < 8) { *msg = "Colony has no food"; return false; }
            home->cfood -= 8;
        } else {
            if (P->food < 8) { *msg = "Needs 8 food"; return false; }
            P->food -= 8;
        }
        c->food = (uint8_t)clampi(c->food + 35, 0, 100); *msg = "A hearty meal"; return true;
    case 1:
        if (P->gold < 20) { *msg = "Needs 20 gold"; return false; }
        P->gold -= 20; c->health = (uint8_t)clampi(c->health + 30, 0, 100); *msg = "Doctor visited"; return true;
    case 2:
        if (P->gold < 15) { *msg = "Needs 15 gold"; return false; }
        P->gold -= 15; c->mood = (uint8_t)clampi(c->mood + 30, 0, 100); *msg = "A feast with friends"; return true;
    case 3:
        if (c->age < 16) { *msg = "Too young to train"; return false; }
        if (P->science < 25) { *msg = "Needs 25 science"; return false; }
        P->science -= 25; c->skill = (uint8_t)clampi(c->skill + 8, 0, 100); *msg = "Skill improved"; return true;
    case 4:
        c->fav = !c->fav; *msg = c->fav ? "Following" : "Unfollowed"; return true;
    }
    return false;
}

bool be_act_appoint(be_game_t *g, int i, int title, const char **msg)
{
    be_citizen_t *c = &g->cit[i];
    if (!c->used) { *msg = "No one here"; return false; }
    if (title == 0) { c->title = 0; *msg = "Title removed"; return true; }
    if (g->city[c->city].owner != BE_PLAYER) { *msg = "Not one of your people"; return false; }
    if (c->age < 16) { *msg = "Too young"; return false; }
    if (title == 1 && g->city[c->city].site != BE_SITE_EARTH) { *msg = "Governors serve on Earth"; return false; }
    int prev = titled(g, title, title == 1 ? c->city : -1);
    if (prev >= 0) g->cit[prev].title = 0;
    c->title = (uint8_t)title;
    if (title == 4) c->role = BE_R_ASTRONAUT;
    be_log(g, BE_LOG_INFO, "%s %s named %s", c->first, g->fam[c->family].name, k_title[title]);
    *msg = "Appointed";
    return true;
}

int be_score(const be_game_t *g)
{
    int s = be_nation_pop(g, 0) / 100;
    for (int t = 0; t < BE_T_COUNT; t++) s += be_has_tech(g, t) * 40;
    s += g->nation[0].prestige;
    for (int b = 0; b < 6; b++) s += ((g->achievements >> b) & 1) * 200;
    s += be_ach_total(g) * 100;
    for (int w = 0; w < BE_W_COUNT; w++) s += be_has_wonder(g, BE_PLAYER, w) ? 250 : 0;
    return s;
}

int be_final_score(const be_game_t *g)
{
    int s = be_score(g);
    if (g->achievements & BE_ACH_INDEPENDENT) {
        int years = (int)(g->months / 12);
        s += 1000 + (years < 300 ? (300 - years) * 10 : 0);   // a fast win scores more
    }
    if (g->ext2.won & 2) {                                    // every rival conquered
        int years = (int)(g->months / 12);
        s += 800 + (years < 300 ? (300 - years) * 5 : 0);
    }
    static const uint16_t more[BE_END_COUNT] = { 0, 0, 0, 1000, 800, 700, 900, 1500, 400 };
    for (int e = BE_END_UNION; e < BE_END_COUNT; e++) if (be_end_done(g, e)) s += more[e];
    return s;
}

const char *be_advice(const be_game_t *g, bool *urgent)
{
    *urgent = true;
    int32_t food = 0;
    bool industry = false;
    for (int i = 0; i < BE_CITIES; i++) {
        if (!g->city[i].used || g->city[i].owner != BE_PLAYER) continue;
        int32_t f; be_city_flows(g, i, &f, NULL, NULL, NULL);
        food += f;
        if (g->city[i].site != BE_SITE_EARTH && be_colony_months_of_o2(g, i) < 6) return "A colony is running out of air!";
        if (g->city[i].site == BE_SITE_EARTH && g->city[i].focus == BE_F_INDUSTRY) industry = true;
    }
    if (food < 0 && g->nation[0].food < -food * 12) return "Food runs low: set a city to Farms";
    for (int n = 1; n < BE_NATIONS; n++)
        if (((g->nation[0].war >> n) & 1) && be_military_strength(g, n) > be_military_strength(g, 0))
            return "The enemy is stronger: set a city to Defense";
    *urgent = false;
    if (be_has_tech(g, BE_T_ROCKETRY) && !industry) return "Rockets need fuel: set a city to Industry";
    char l[40], h[8];
    if (be_space_next(g, l, sizeof(l), h, sizeof(h))) return "Space is ready: open Your realm";
    if (be_has_tech(g, BE_T_MARS_HABITAT) && !g->mars_city && be_mars_window(g)) return "The Mars window is open!";
    return "Your cities grow by themselves";
}

/* ------------------------------------------------------------------ */
/* simple play: focus, goals, the space button                         */
/* ------------------------------------------------------------------ */
static const char *const k_focus[BE_F_COUNT] = { "Farms", "Industry", "Science", "Defense" };
static const char *const k_focus_desc[BE_F_COUNT] = {
    "Builds farms, markets, theatres: food, gold, joy",
    "Builds mines and fuel refineries for rockets",
    "Builds labs and hospitals: research, health",
    "Builds barracks: a bigger, stronger army",
};
const char *be_focus_name(int f) { return (f >= 0 && f < BE_F_COUNT) ? k_focus[f] : "?"; }
const char *be_focus_desc(int f) { return (f >= 0 && f < BE_F_COUNT) ? k_focus_desc[f] : ""; }

bool be_act_focus(be_game_t *g, int ci, const char **msg)
{
    be_city_t *c = &g->city[ci];
    if (!c->used || c->owner != BE_PLAYER || c->site != BE_SITE_EARTH) { *msg = "Not your city"; return false; }
    c->focus = (uint8_t)((c->focus + 1) % BE_F_COUNT);
    *msg = k_focus_desc[c->focus];
    return true;
}

// the building a city wants next, or -1
static int wanted_building(const be_game_t *g, int ci)
{
    const be_city_t *c = &g->city[ci];
    if (c->site != BE_SITE_EARTH) {
        // colonies look after themselves: emergencies first, then the player's priority
        int cap = c->lvl[BE_B_HABITAT] * 20;
        int mo = be_colony_months_of_o2(g, ci);
        bool ls = be_has_tech(g, BE_T_LIFE_SUPPORT);
        if (c->power < 2) return BE_B_SOLAR;
        if (mo < 6) return BE_B_OXYGEN;
        if (c->water < 15) return BE_B_ICE;
        if (ls && c->cfood < c->pop * 2) return BE_B_GREENHOUSE;
        switch (c->focus) {
        case BE_CP_AIR: if (mo < 60) return BE_B_OXYGEN; if (c->power < 6) return BE_B_SOLAR; break;
        case BE_CP_FOOD: if (ls && c->cfood < c->pop * 12) return BE_B_GREENHOUSE; if (c->water < 80) return BE_B_ICE; break;
        case BE_CP_GROWTH: if (c->pop >= cap - 14) return BE_B_HABITAT; break;
        default: return c->site == BE_SITE_MOON ? BE_B_MINE : BE_B_LAB;
        }
        if (mo < 24) return BE_B_OXYGEN;
        if (c->water < 30) return BE_B_ICE;
        if (be_has_tech(g, BE_T_LIFE_SUPPORT) && c->cfood < c->pop * 6) return BE_B_GREENHOUSE;
        if (c->pop >= cap - 8) return BE_B_HABITAT;
        return c->site == BE_SITE_MOON ? BE_B_MINE : BE_B_LAB;
    }
    int32_t f; be_city_flows(g, ci, &f, NULL, NULL, NULL);
    if (f < 0 && g->nation[0].food < 200) return BE_B_FARM;       // never let a city starve
    int a, b;
    switch (c->focus) {
    case BE_F_FOOD: a = BE_B_FARM; b = c->lvl[BE_B_THEATRE] + 1 < c->lvl[BE_B_MARKET] ? BE_B_THEATRE : BE_B_MARKET; break;
    case BE_F_INDUSTRY: a = BE_B_MINE; b = be_has_tech(g, BE_T_ROCKETRY) ? BE_B_REFINERY : BE_B_MINE; break;
    case BE_F_SCIENCE: a = BE_B_LAB; b = c->lvl[BE_B_HOSPITAL] + 1 < c->lvl[BE_B_LAB] ? BE_B_HOSPITAL : BE_B_LAB; break;
    default: a = BE_B_BARRACKS; b = BE_B_BARRACKS; break;
    }
    int pick = c->lvl[b] < c->lvl[a] ? b : a;
    return c->lvl[pick] >= 9 ? -1 : pick;
}

static void auto_develop(be_game_t *g, int ci)
{
    int b = wanted_building(g, ci);
    if (b < 0) return;
    be_nation_t *P = &g->nation[0];
    int32_t cg, cm;
    be_building_cost(g, ci, b, &cg, &cm);
    // keep enough back for the next rocket once we can build them
    int32_t keep = be_has_tech(g, BE_T_ROCKETRY) && !g->rockets ? rk_gold(g) : 40;
    if (g->ext2.work[0]) keep += 60;          // a great work must not starve
    if (P->gold < cg + keep || P->metal < cm) return;
    P->gold -= cg; P->metal -= cm;
    g->city[ci].lvl[b]++;
}

int be_goal(const be_game_t *g, char *buf, size_t n, int *pct)
{
    int p = 0, st;
    if (!be_has_tech(g, BE_T_ROCKETRY)) {
        st = 0;
        snprintf(buf, n, "Discover Rocketry");
        static const uint8_t path[5] = { BE_T_METALLURGY, BE_T_EDUCATION, BE_T_ELECTRICITY, BE_T_ROCKETRY, BE_T_ROCKETRY };
        int k = 0;
        for (int i = 0; i < 4; i++) k += be_has_tech(g, path[i]);
        p = k * 25;
        if (g->research >= 0) p += be_research_progress_pct(g) / 4;
    } else if (!(g->achievements & BE_ACH_SATELLITE)) {
        st = 1;
        snprintf(buf, n, "Launch a satellite");
        p = g->rockets ? 80 : g->rocket_build ? 40 : 10;
    } else if (!(g->achievements & BE_ACH_MOON)) {
        st = 2;
        snprintf(buf, n, "Build a base on the Moon");
        p = be_has_tech(g, BE_T_LIFE_SUPPORT) ? 60 : 20 + (g->research == BE_T_LIFE_SUPPORT ? be_research_progress_pct(g) / 3 : 0);
    } else if (!(g->achievements & BE_ACH_MARS)) {
        st = 3;
        snprintf(buf, n, "Land a crew on Mars");
        p = (be_has_tech(g, BE_T_NUCLEAR_DRIVE) ? 30 : 0) + (be_has_tech(g, BE_T_MARS_HABITAT) ? 40 : 0);
        for (int i = 0; i < BE_MISSIONS; i++) if (g->mis[i].used && g->mis[i].kind == BE_M_MARS_CREW) p = 90;
    } else if (!(g->achievements & BE_ACH_INDEPENDENT)) {
        st = 4;
        snprintf(buf, n, "Mars: 40 people, on its own");
        if (g->mars_city) {
            const be_city_t *c = &g->city[g->mars_city - 1];
            p = clampi(c->selfsuff, 0, 12) * 50 / 12 + clampi(c->pop, 0, 40) * 50 / 40;
        }
    } else {
        st = 5;
        snprintf(buf, n, "Victory! Mars lives on its own");
        p = 100;
    }
    if (pct) *pct = clampi(p, 0, 100);
    return st;
}

// which flight the space button launches now, or -1
static int next_mission(const be_game_t *g)
{
    if (!(g->achievements & BE_ACH_SATELLITE)) return BE_M_SATELLITE;
    if (g->mars_city) {
        const be_city_t *c = &g->city[g->mars_city - 1];
        if (c->pop < c->lvl[BE_B_HABITAT] * 20 - 4 && be_has_tech(g, BE_T_MARS_HABITAT)) return BE_M_MARS_CREW;
        return BE_M_MARS_CARGO;
    }
    if (be_has_tech(g, BE_T_MARS_HABITAT)) return BE_M_MARS_CREW;
    if (!g->moon_city) return be_has_tech(g, BE_T_LIFE_SUPPORT) ? BE_M_MOON_CREW : BE_M_SATELLITE;
    const be_city_t *m = &g->city[g->moon_city - 1];
    if (m->cfood < m->pop * 4) return BE_M_MOON_CARGO;
    return BE_M_SATELLITE;
}

bool be_space_next(const be_game_t *g, char *label, size_t ln, char *hint, size_t hn)
{
    const be_nation_t *P = &g->nation[0];
    if (!be_has_tech(g, BE_T_ROCKETRY)) {
        snprintf(label, ln, "Space: needs Rocketry");
        snprintf(hint, hn, "Your scientists will get there. Labs (Science focus) help.");
        return false;
    }
    if (g->rocket_build) {
        snprintf(label, ln, "Rocket ready in %d mo", g->rocket_build);
        snprintf(hint, hn, "The rocket is being built on the pad.");
        return false;
    }
    if (!g->rockets) {
        snprintf(label, ln, "Build a rocket");
        snprintf(hint, hn, "Costs %d gold and %d metal. You have %ld and %ld.",
                 (int)rk_gold(g), (int)rk_metal(g), (long)P->gold, (long)P->metal);
        return P->gold >= rk_gold(g) && P->metal >= rk_metal(g);
    }
    int k = next_mission(g);
    const char *why = NULL;
    bool ok = be_mission_allowed(g, k, &why);
    snprintf(label, ln, "Launch: %s", k_mission[k]);
    if (ok) snprintf(hint, hn, "%d%% chance of success. Fuel %ld.", be_mission_chance(g, k), (long)P->fuel);
    else if (why && !strcmp(why, "Wait for Mars window"))
        snprintf(hint, hn, "Mars is close again in %d months.", be_months_to_mars_window(g));
    else snprintf(hint, hn, "%s. Fuel %ld (Industry cities make it).", why ? why : "Not now", (long)P->fuel);
    return ok;
}

bool be_act_space(be_game_t *g, const char **msg)
{
    if (!be_has_tech(g, BE_T_ROCKETRY)) { *msg = "Needs Rocketry"; return false; }
    if (g->rocket_build) { *msg = "Rocket still being built"; return false; }
    if (!g->rockets) return be_act_build_rocket(g, msg);
    return be_act_launch(g, next_mission(g), msg);
}

bool be_act_help(be_game_t *g, int i, const char **msg)
{
    be_citizen_t *c = &g->cit[i];
    if (!c->used) { *msg = "No one here"; return false; }
    if (g->city[c->city].owner != BE_PLAYER) { *msg = "Not one of your people"; return false; }
    be_nation_t *P = &g->nation[0];
    if (P->gold < 15 || P->food < 10) { *msg = "Needs 15 gold, 10 food"; return false; }
    if (c->food > 85 && c->health > 85 && c->mood > 85) { *msg = "They are doing fine"; return false; }
    P->gold -= 15; P->food -= 10;
    c->food = (uint8_t)clampi(c->food + 40, 0, 100);
    c->health = (uint8_t)clampi(c->health + 30, 0, 100);
    c->mood = (uint8_t)clampi(c->mood + 20, 0, 100);
    *msg = "Fed, healed and cheered";
    return true;
}

int be_title_for(const be_game_t *g, int i)
{
    const be_citizen_t *c = &g->cit[i];
    if (!c->used || c->age < 16 || g->city[c->city].owner != BE_PLAYER) return 0;
    switch (c->role) {
    case BE_R_SOLDIER: return 2;
    case BE_R_SCHOLAR: return 3;
    case BE_R_ASTRONAUT: return 4;
    default: return g->city[c->city].site == BE_SITE_EARTH ? 1 : 4;
    }
}

/* ------------------------------------------------------------------ */
/* achievements                                                        */
/* ------------------------------------------------------------------ */
static const char *const k_ach[BE_ACH_COUNT][2] = {
    { "First Light", "Put a satellite in orbit" },
    { "Moonwalkers", "Found a base on the Moon" },
    { "Red Planet", "Land a crew on Mars" },
    { "New World", "Mars lives on its own" },
    { "First on Mars", "Reach Mars before every rival" },
    { "Polymath", "Learn every science" },
    { "Growing Realm", "Reach 20,000 people" },
    { "Metropolis", "Grow one city to 10,000" },
    { "Empire", "Rule 8 cities on Earth" },
    { "Conqueror", "Take a city in war" },
    { "Peacemaker", "Make peace after a war" },
    { "Trade Network", "Trade pacts with every rival" },
    { "Beloved", "Every city at mood 75+" },
    { "Academy", "Send a gifted child to school" },
    { "Wedding Bells", "End a feud with a wedding" },
    { "Martian Born", "First child born on Mars" },
    { "Long Life", "One of your people reaches 80" },
    { "Big Family", "A family with 14 members" },
    { "Stargazers", "Build the comet observatory" },
    { "Healer", "Stop an epidemic" },
    { "Steady Hands", "10 successful launches" },
    { "Master Builder", "Any building at level 9" },
    { "Century", "Rule for 100 years" },
    { "Healthy Realm", "Every city at health 80+" },
    { "Storyteller", "Hear the whole story, six parts" },
    { "Great Builder", "Complete a great work" },
    { "Seven Wonders", "Hold seven of the great works" },
    { "Good Friends", "Form an alliance" },
    { "One World", "Conquer every rival nation" },
    { "Teller of Tales", "See two tales to their end" },
    { "Beyond", "Send off the star ship" },
    { "Many Roads", "Reach three different endings" },
};
const char *be_ach_name(int i) { return (i >= 0 && i < BE_ACH_COUNT) ? k_ach[i][0] : "?"; }
const char *be_ach_desc(int i) { return (i >= 0 && i < BE_ACH_COUNT) ? k_ach[i][1] : ""; }
int be_ach_total(const be_game_t *g) { return __builtin_popcount(g->ach); }

void unlock(be_game_t *g, int i)
{
    if (i < 0 || i >= BE_ACH_COUNT || be_has_ach(g, i)) return;
    g->ach |= 1u << i;
    g->ach_new = (uint8_t)(i + 1);
    g->celebrate = 2;
    g->nation[0].prestige = (uint16_t)clampi(g->nation[0].prestige + 20, 0, 60000);
    be_log(g, BE_LOG_GOOD, "Achievement: %s", k_ach[i][0]);
}

static void check_achievements(be_game_t *g)
{
    if (g->achievements & BE_ACH_SATELLITE) unlock(g, 0);
    if (g->achievements & BE_ACH_MOON) unlock(g, 1);
    if (g->achievements & BE_ACH_MARS) unlock(g, 2);
    if (g->achievements & BE_ACH_INDEPENDENT) unlock(g, 3);
    if (g->achievements & BE_ACH_FIRST_MARS) unlock(g, 4);
    if (g->achievements & BE_ACH_ALL_TECH) unlock(g, 5);
    if (be_nation_pop(g, 0) >= 20000) unlock(g, 6);
    int earth = 0, moods = 1, healthy = 1, any = 0;
    for (int i = 0; i < BE_CITIES; i++) {
        const be_city_t *c = &g->city[i];
        if (!c->used || c->owner != BE_PLAYER || c->site != BE_SITE_EARTH) continue;
        any = 1; earth++;
        if (c->pop >= 10000) unlock(g, 7);
        if (c->happy < 75) moods = 0;
        if (c->health < 80) healthy = 0;
        for (int b = 0; b < BE_B_COUNT; b++) if (c->lvl[b] >= 9) unlock(g, 21);
    }
    if (earth >= 8) unlock(g, 8);
    if (any && moods) unlock(g, 12);
    if (any && healthy) unlock(g, 23);
    int rivals = 0, pacts = 0;
    for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].alive) { rivals++; pacts += (g->nation[0].pact >> n) & 1; }
    if (rivals && pacts == rivals) unlock(g, 11);
    int works = 0;
    for (int w = 0; w < BE_W_COUNT; w++) works += be_has_wonder(g, BE_PLAYER, w) ? 1 : 0;
    if (works >= 7) unlock(g, 26);
    if (g->nation[0].ally) unlock(g, 27);
    for (int i = 0; i < BE_CITIZENS; i++)
        if (g->cit[i].used && g->cit[i].age >= 80 && g->city[g->cit[i].city].owner == BE_PLAYER) unlock(g, 16);
    for (int f = 0; f < BE_FAMILIES; f++)
        if (g->fam[f].used && g->fam[f].members >= 14 && g->city[g->fam[f].city].owner == BE_PLAYER) unlock(g, 17);
    if (g->launches >= g->failures + 10) unlock(g, 20);
    if (g->months >= 1200) unlock(g, 22);
}

/* ------------------------------------------------------------------ */
/* invading: what we would face                                        */
/* ------------------------------------------------------------------ */
int32_t be_city_garrison(const be_game_t *g, int ci) { return defenders(g, ci); }
int32_t be_attack_cost(const be_game_t *g) { return 20 + g->nation[0].army / 40; }
int32_t be_recruit_gold(const be_game_t *g) { (void)g; return 40; }

int be_attack_odds(const be_game_t *g, int ci)
{
    const be_city_t *c = &g->city[ci];
    if (!c->used || c->owner == BE_PLAYER || c->site != BE_SITE_EARTH) return 0;
    int64_t a = (int64_t)(g->nation[0].army / 2) * attack_bonus(g, 0);
    int64_t d = (int64_t)defenders(g, ci) * defend_bonus(g, c->owner);
    return win_chance(a, d);
}

/* ------------------------------------------------------------------ */
/* personal decisions for one of your people                           */
/* ------------------------------------------------------------------ */
int be_retrain_role(const be_game_t *g, int i)
{
    const be_citizen_t *c = &g->cit[i];
    const be_city_t *h = &g->city[c->city];
    if (h->site != BE_SITE_EARTH) return -1;
    static const uint8_t want[BE_F_COUNT] = { BE_R_FARMER, BE_R_MINER, BE_R_SCHOLAR, BE_R_SOLDIER };
    int r = want[h->focus % BE_F_COUNT];
    if (c->role == r) r = be_has_tech(g, BE_T_ROCKETRY) && c->role != BE_R_ASTRONAUT ? BE_R_ASTRONAUT : BE_R_MERCHANT;
    return c->role == r ? -1 : r;
}

int be_person_colony(const be_game_t *g, int i)
{
    const be_citizen_t *c = &g->cit[i];
    if (g->mars_city && c->city != g->mars_city - 1) return g->mars_city - 1;
    if (g->moon_city && c->city != g->moon_city - 1) return g->moon_city - 1;
    return -1;
}

bool be_person_can(const be_game_t *g, int i, int what, const char **why)
{
    const be_citizen_t *c = &g->cit[i];
    const char *w = NULL;
    if (!c->used) w = "No one here";
    else if (g->city[c->city].owner != BE_PLAYER) w = "Not one of your people";
    else switch (what) {
    case BE_P_RETRAIN: if (c->age < 16) w = "Too young to work"; else if (be_retrain_role(g, i) < 0) w = "No other job needed"; break;
    case BE_P_ACADEMY: if (c->flags & BE_CF_SCHOOLED) w = "Already studied"; else if (c->age > 40) w = "Too old for school"; break;
    case BE_P_WEDDING: if (c->flags & BE_CF_MARRIED) w = "Already married"; else if (c->age < 18 || c->age > 50) w = "Not of marrying age"; break;
    case BE_P_EMIGRATE: if (c->age < 18) w = "Too young to fly"; else if (be_person_colony(g, i) < 0) w = "No colony yet"; break;
    case BE_P_REWARD: break;
    default: w = "?"; break;
    }
    if (why) *why = w;
    return w == NULL;
}

bool be_act_person(be_game_t *g, int i, int what, const char **msg)
{
    if (!be_person_can(g, i, what, msg)) return false;
    be_citizen_t *c = &g->cit[i];
    be_nation_t *P = &g->nation[0];
    be_family_t *f = &g->fam[c->family];
    switch (what) {
    case BE_P_RETRAIN: {
        if (P->science < 20) { *msg = "Needs 20 science"; return false; }
        P->science -= 20;
        c->role = (uint8_t)be_retrain_role(g, i);
        c->skill = (uint8_t)(c->skill / 2 + 10);
        be_log(g, BE_LOG_FAMILY, "%s %s becomes a %s", c->first, f->name, be_role_name(c->role));
        *msg = "A new job";
        return true;
    }
    case BE_P_ACADEMY:
        if (P->gold < 30) { *msg = "Needs 30 gold"; return false; }
        P->gold -= 30;
        c->flags |= BE_CF_SCHOOLED;
        c->skill = (uint8_t)clampi(c->skill + 25, 0, 100);
        c->mood = (uint8_t)clampi(c->mood + 10, 0, 100);
        *msg = "Off to the academy: skill +25";
        return true;
    case BE_P_WEDDING:
        if (P->gold < 20) { *msg = "Needs 20 gold"; return false; }
        P->gold -= 20;
        c->flags |= BE_CF_MARRIED;
        c->mood = (uint8_t)clampi(c->mood + 25, 0, 100);
        f->members++; f->wealth = (int16_t)clampi(f->wealth + 15, -50, 2000);
        g->celebrate = 1;
        be_log(g, BE_LOG_FAMILY, "%s %s marries in %s", c->first, f->name, g->city[c->city].name);
        *msg = "A wedding! The family grows";
        return true;
    case BE_P_EMIGRATE: {
        int col = be_person_colony(g, i);
        if (P->fuel < 40) { *msg = "Needs 40 fuel"; return false; }
        P->fuel -= 40;
        g->city[c->city].pop -= g->city[c->city].site == BE_SITE_EARTH ? 0 : 1;
        c->city = (uint8_t)col;
        c->flags |= BE_CF_SETTLER;
        g->city[col].pop++;
        if (c->title == 1) c->title = 0;
        be_log(g, BE_LOG_SPACE, "%s %s moves to %s", c->first, f->name, g->city[col].name);
        *msg = "Moved to the colony";
        return true;
    }
    case BE_P_REWARD:
        if (P->gold < 25) { *msg = "Needs 25 gold"; return false; }
        P->gold -= 25;
        c->mood = (uint8_t)clampi(c->mood + 30, 0, 100);
        f->wealth = (int16_t)clampi(f->wealth + 20, -50, 2000);
        *msg = "Rewarded: mood +30";
        return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* colony actions                                                      */
/* ------------------------------------------------------------------ */
const char *be_colony_prio_name(const be_game_t *g, int ci)
{
    switch (g->city[ci].focus) {
    case BE_CP_AIR: return "Air";
    case BE_CP_FOOD: return "Food";
    case BE_CP_GROWTH: return "Growth";
    default: return g->city[ci].site == BE_SITE_MOON ? "Mining" : "Science";
    }
}

const char *be_colony_prio_desc(const be_game_t *g, int ci)
{
    switch (g->city[ci].focus) {
    case BE_CP_AIR: return "Builds air plants and solar: a safe colony";
    case BE_CP_FOOD: return "Builds greenhouses and ice mines";
    case BE_CP_GROWTH: return "Builds housing, more babies are born";
    default: return g->city[ci].site == BE_SITE_MOON ? "Builds mines: more metal and fuel" : "Builds labs: more science";
    }
}

int be_colony_next_build(const be_game_t *g, int ci) { return wanted_building(g, ci); }

const char *be_colony_job(int role)
{
    static const char *const j[BE_R_COUNT] = { "Botanist", "Ice miner", "Researcher", "Supplier", "Engineer", "Pilot" };
    return j[role < BE_R_COUNT ? role : 0];
}

int be_settlers(const be_game_t *g, int ci, int *from_earth, int *born_here)
{
    int n = 0, e = 0, b = 0;
    for (int i = 0; i < BE_CITIZENS; i++) {
        const be_citizen_t *p = &g->cit[i];
        if (!p->used || p->city != ci) continue;
        n++;
        if (p->flags & BE_CF_SPACEBORN) b++; else e++;
    }
    if (from_earth) *from_earth = e;
    if (born_here) *born_here = b;
    return n;
}

void be_colony_cost(const be_game_t *g, int ci, int what, int32_t *gold, int32_t *fuel)
{
    int32_t cg = 0, cf = 0, cm = 0;
    switch (what) {
    case BE_C_SUPPLY: cg = 30; cf = 15; break;
    case BE_C_RUSH: { int b = wanted_building(g, ci); if (b >= 0) { be_building_cost(g, ci, b, &cg, &cm); cg = cg * 3 / 2; } break; }
    case BE_C_SETTLERS: cg = 30; cf = 50; break;
    case BE_C_EVACUATE: cf = 20; break;
    default: break;
    }
    if (gold) *gold = cg;
    if (fuel) *fuel = cf;
}

static int player_capital(const be_game_t *g)
{
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site == BE_SITE_EARTH) return i;
    return -1;
}

bool be_colony_can(const be_game_t *g, int ci, int what, const char **why)
{
    const be_city_t *c = &g->city[ci];
    const be_nation_t *P = &g->nation[0];
    const char *w = NULL;
    int32_t cg, cf;
    be_colony_cost(g, ci, what, &cg, &cf);
    if (!c->used || c->owner != BE_PLAYER || c->site == BE_SITE_EARTH) w = "Not one of our colonies";
    else switch (what) {
    case BE_C_RUSH: if (wanted_building(g, ci) < 0) w = "Nothing to build"; break;
    case BE_C_SETTLERS: if (c->pop + 3 > c->lvl[BE_B_HABITAT] * 20) w = "No room: needs more housing"; break;
    case BE_C_SHIP: if (c->pop < 5) w = "Too few colonists"; else if (c->happy < 40) w = "Colonists are too unhappy"; break;
    case BE_C_EVACUATE: if (player_capital(g) < 0) w = "No home city to go to"; break;
    default: break;
    }
    if (!w && what == BE_C_RUSH) {
        int32_t cm2 = 0, g2;
        be_building_cost(g, ci, wanted_building(g, ci), &g2, &cm2);
        if (P->metal < cm2) w = "Not enough metal";
    }
    if (!w && P->gold < cg) w = "Not enough gold";
    if (!w && P->fuel < cf) w = "Not enough fuel";
    if (why) *why = w;
    return w == NULL;
}

bool be_act_colony(be_game_t *g, int ci, int what, const char **msg)
{
    if (!be_colony_can(g, ci, what, msg)) return false;
    be_city_t *c = &g->city[ci];
    be_nation_t *P = &g->nation[0];
    bool moon = c->site == BE_SITE_MOON;
    int32_t cg, cf;
    be_colony_cost(g, ci, what, &cg, &cf);
    switch (what) {
    case BE_C_PRIORITY:
        c->focus = (uint8_t)((c->focus + 1) % BE_CP_COUNT);
        *msg = be_colony_prio_desc(g, ci);
        return true;
    case BE_C_SUPPLY:
        c->o2 = (int16_t)clampi(c->o2 + 40 + c->pop * 3, 0, 3000);
        c->cfood = (int16_t)clampi(c->cfood + 40 + c->pop * 3, 0, 3000);
        c->water = (int16_t)clampi(c->water + 30, 0, 3000);
        c->happy = (uint8_t)clampi(c->happy + 5, 0, 100);
        be_log(g, BE_LOG_SPACE, "Supplies land at %s", c->name);
        *msg = "Supplies sent: air, food, water";
        break;
    case BE_C_RUSH: {
        int b = wanted_building(g, ci);
        int32_t g2, cm;
        be_building_cost(g, ci, b, &g2, &cm);
        P->metal -= cm;
        c->lvl[b]++;
        be_log(g, BE_LOG_SPACE, "%s rushes a new %s", c->name, be_building_name(b));
        *msg = "Built right away";
        break;
    }
    case BE_C_SETTLERS:
        c->pop += 3;
        send_volunteer(g, ci);
        be_log(g, BE_LOG_SPACE, "A settler flight lands at %s", c->name);
        *msg = "3 settlers on their way down";
        break;
    case BE_C_SHIP: {
        int k = c->focus == BE_CP_WORK ? 3 : 2;
        if (moon) {
            P->metal += (20 + c->lvl[BE_B_MINE] * 10) * k / 2;
            P->fuel += (10 + c->lvl[BE_B_MINE] * 5) * k / 2;
            *msg = "Metal and fuel shipped home";
        } else {
            P->science += (20 + c->lvl[BE_B_LAB] * 10) * k / 2;
            *msg = "Research data sent home";
        }
        c->happy = (uint8_t)clampi(c->happy - 15, 0, 100);
        break;
    }
    case BE_C_EVACUATE: {
        int home = player_capital(g);
        g->city[home].pop += c->pop;
        for (int i = 0; i < BE_CITIZENS; i++)
            if (g->cit[i].used && g->cit[i].city == ci) g->cit[i].city = (uint8_t)home;
        be_log(g, BE_LOG_BAD, "%s is evacuated: %ld people come home", c->name, (long)c->pop);
        c->pop = 0;
        c->used = 0;
        if (g->moon_city == ci + 1) g->moon_city = 0;
        if (g->mars_city == ci + 1) g->mars_city = 0;
        P->prestige = (uint16_t)clampi(P->prestige - 40, 0, 60000);
        *msg = "Everyone is safe at home";
        break;
    }
    default: return false;
    }
    P->gold -= cg; P->fuel -= cf;
    return true;
}
