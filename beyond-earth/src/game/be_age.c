// Beyond Earth - the world changes: ages that last for years, new towns, more events, and the ways a story can end well.
// Original code, MIT licence.
#include "be_int.h"
#include <stdio.h>
#include <string.h>

static int eraof(int era) { return era >= 0 && era < BE_ERA_COUNT ? era : 0; }

/* ------------------------------------------------------------------ */
/* ages                                                                */
/* ------------------------------------------------------------------ */
const char *be_age_name(int era, int age)
{
    static const char *const n[BE_ERA_COUNT][BE_AGE_COUNT] = {
        { "", "The Long Winter", "The Grey Fever", "The Golden Years", "The Great Trade", "The War Drums", "The Rising Sea" },
        { "", "The Ice Queen's Reign", "The Witch Fever", "The Golden Court", "The Caravan Years", "The War Horns", "The Drowning" },
        { "", "The Frozen Seas", "The Ship Fever", "The Golden Age", "The Spice Boom", "The War Drums", "The Great Tides" },
        { "", "The Ash Winter", "The Rust Fever", "The Second Dawn", "The Barter Years", "The Warband Years", "The Black Tide" },
    };
    return age > 0 && age < BE_AGE_COUNT ? n[eraof(era)][age] : "";
}
const char *be_age_desc(int age)
{
    static const char *const d[BE_AGE_COUNT] = {
        "", "A quarter less food, snow everywhere", "Health falls in every city", "Happier people, better science",
        "A third more gold, trade pacts pay double", "Rivals go to war more easily", "The coast floods, less food",
    };
    return age > 0 && age < BE_AGE_COUNT ? d[age] : "";
}

void ages_new(be_game_t *g, int months) { g->ext4.age_due = (uint16_t)(g->months + (uint32_t)(months + rnd(g, months / 2 + 1))); }

// Finds a free place near the cities of a nation and founds a town there. Two places stay free for the colonies.
static int found_city(be_game_t *g, int owner)
{
    int slot = -1, room = 0;
    for (int i = BE_CITIES - 1; i >= 0; i--) if (!g->city[i].used) { slot = i; room++; }
    if (room <= (g->moon_city ? 0 : 1) + (g->mars_city ? 0 : 1)) return -1;
    for (int t = 0; t < 300; t++) {
        int home = random_city_of(g, owner);
        if (home < 0) return -1;
        int x = g->city[home].x + rnd(g, 13) - 6, y = g->city[home].y + rnd(g, 11) - 5, ter = be_terrain(g, x, y);
        if (x < 1 || y < 1 || x >= BE_MAP_W - 1 || y >= BE_MAP_H - 1 || ter < BE_TER_PLAIN || ter == BE_TER_SNOW) continue;
        bool ok = true;
        for (int i = 0; i < BE_CITIES && ok; i++) {
            const be_city_t *c = &g->city[i];
            int dx = c->x - x, dy = c->y - y;
            if (c->used && c->site == BE_SITE_EARTH && dx * dx + dy * dy < 9) ok = false;
        }
        if (!ok) continue;
        be_city_t *c = &g->city[slot];
        memset(c, 0, sizeof(*c));
        c->used = 1; c->owner = (uint8_t)owner; c->site = BE_SITE_EARTH;
        c->x = (uint8_t)x; c->y = (uint8_t)y;
        make_city_name(g, c->name);
        c->pop = 500; c->happy = 75; c->health = 70;
        c->lvl[BE_B_FARM] = 2; c->lvl[BE_B_MINE] = 1; c->lvl[BE_B_MARKET] = 1; c->lvl[BE_B_BARRACKS] = 1;
        g->ext.burn[slot] = 0;
        for (int k = 0; k < 2; k++) {
            int f = new_family(g, slot, rnd(g, BE_R_ASTRONAUT));
            if (f >= 0 && owner == BE_PLAYER) new_citizen(g, f, slot, 20 + rnd(g, 20));
        }
        be_log(g, owner == BE_PLAYER ? BE_LOG_GOOD : BE_LOG_INFO, "%s founds a new town: %s", g->nation[owner].name, c->name);
        return slot;
    }
    return -1;
}

static bool room_for_town(const be_game_t *g)
{
    int room = 0;
    for (int i = 0; i < BE_CITIES; i++) room += !g->city[i].used;
    return room > (g->moon_city ? 0 : 1) + (g->mars_city ? 0 : 1);
}

void ages_step(be_game_t *g)
{
    be_ext4_t *X = &g->ext4;
    if (X->age) {
        if (X->age_left) X->age_left--;
        if (!X->age_left) {
            be_log(g, BE_LOG_INFO, "It is over: %s", be_age_name(g->era, X->age));
            X->age_last = X->age; X->age = BE_AGE_NONE;
            ages_new(g, 150);
        }
    } else if (g->decision == BE_D_NONE && g->months >= X->age_due && be_nation_cities(g, 0) > 0) {
        int a;
        do a = 1 + rnd(g, BE_AGE_COUNT - 1); while (a == X->age_last || (a == BE_AGE_SEAS && X->sea >= 14));
        X->age = (uint8_t)a;
        X->age_left = (uint16_t)(72 + rnd(g, 73));
        if (X->age_n < 255) X->age_n++;
        if (a == BE_AGE_SEAS) X->sea = (int8_t)clampi(X->sea + 7, -14, 14);       // the coast stays changed
        if (a == BE_AGE_WINTER) X->sea = (int8_t)clampi(X->sea - 7, -14, 14);     // the water is bound in ice
        be_log(g, BE_LOG_INFO, "A new age: %s", be_age_name(g->era, a));
        g->decision = BE_D_AGE; g->d_a = (uint8_t)a;
    }
    if (g->month == 9 && g->months > 120) {          // rivals settle empty land too
        int n = 1 + rnd(g, BE_NATIONS - 1);
        if (g->nation[n].alive && !g->nation[n].war && g->nation[n].gold > 400 && chance(g, 60) && found_city(g, n) >= 0) g->nation[n].gold -= 200;
    }
}

/* ------------------------------------------------------------------ */
/* more events                                                         */
/* ------------------------------------------------------------------ */
bool is_age_decision(int d) { return (d >= BE_D_AGE && d <= BE_D_PILGRIMS) || d == BE_D_REPUBLIC || d == BE_D_RETURN; }

bool age_event(be_game_t *g, int d, int ci)
{
    const be_city_t *c = &g->city[ci];
    if (c->site != BE_SITE_EARTH) return false;
    switch (d) {
    case BE_D_SETTLERS: if (!room_for_town(g) || c->pop < 1500) return false; break;
    case BE_D_FLOOD: if (c->lvl[BE_B_FARM] < 2) return false; break;
    case BE_D_HEIR: if (g->months < 240) return false; break;
    case BE_D_BANKERS: if (g->nation[0].gold < 150) return false; break;
    default: break;
    }
    g->decision = (uint8_t)d; g->d_a = (uint8_t)ci;
    return true;
}

static const char *const k_age_text[BE_AGE_COUNT] = {
    "", "Snow falls in summer. The old ones say that this winter will last for years.",
    "A fever spreads from city to city and across every border.",
    "The harvests are good, the roads are safe and new ideas are everywhere. This will be a good time.",
    "Caravans and ships arrive from everywhere. All the world wants to trade.",
    "In every land the smiths make swords. Everyone speaks of war.",
    "The sea climbs over the harbour walls and does not go back.",
};
static const char *const k_age_opt[BE_AGE_COUNT][2] = {
    { "OK", "OK" },
    { "Fill the granaries (-100 gold)", "Trust in spring" },
    { "Train doctors (-80 gold)", "Keep the markets open (+80 gold)" },
    { "Pay for the arts (-80 gold)", "Let the people enjoy it" },
    { "Hold a great fair (-60 gold)", "Tax the caravans (+150 gold)" },
    { "Arm the realm (-100 gold)", "Send envoys to all (-60 gold)" },
    { "Build sea walls (-120 gold)", "Move away from the shore" },
};

bool age_text(const be_game_t *g, char *buf, size_t n)
{
    const char *city = g->city[g->d_a % BE_CITIES].name;
    switch (g->decision) {
    case BE_D_AGE: snprintf(buf, n, "%s. %s", be_age_name(g->era, g->d_a), k_age_text[g->d_a < BE_AGE_COUNT ? g->d_a : 0]); break;
    case BE_D_SETTLERS: snprintf(buf, n, "%s is crowded. Forty families want to found a new town on empty land.", city); break;
    case BE_D_CIRCUS: snprintf(buf, n, "A travelling circus stands before %s: fire eaters, a dancing bear and very loud drums.", city); break;
    case BE_D_RELIC: snprintf(buf, n, "A farmer near %s ploughs up a golden mask. It is older than any realm we know of.", city); break;
    case BE_D_FLOOD: snprintf(buf, n, "The river rises around %s. The dams will not hold until morning.", city); break;
    case BE_D_SCHOOL: snprintf(buf, n, "The teachers of %s ask for a school where every child may learn to read.", city); break;
    case BE_D_FIRE: snprintf(buf, n, "Half of %s has burned down in one night. The people stand in the ashes and wait for a word.", city); break;
    case BE_D_BEAST: snprintf(buf, n, "A creature as long as a street lies on the beach near %s. Nobody has ever seen one like it.", city); break;
    case BE_D_HEIR: snprintf(buf, n, "The council asks who shall lead the realm after you: the clever cousin or the brave one?"); break;
    case BE_D_BANKERS: snprintf(buf, n, "Bankers in %s promise to double 100 gold within a week. They smile a lot.", city); break;
    case BE_D_PILGRIMS: snprintf(buf, n, "Pilgrims stream through %s to a holy mountain. They sleep in the streets.", city); break;
    case BE_D_REPUBLIC: snprintf(buf, n, "Crowds fill the squares of every city. They no longer want a ruler. They want to vote."); break;
    case BE_D_RETURN: snprintf(buf, n, "%s has had enough of its rulers. Its people look up and ask us to come home from the stars.", g->city[g->d_b % BE_CITIES].name); break;
    default: return false;
    }
    return true;
}
const char *age_option(const be_game_t *g, int opt)
{
    static const char *const o[][2] = {
        { "Found the town (-120 gold)", "There is no need" },
        { "Let them in (-30 gold)", "No time for games" },
        { "Show it to the people", "Sell it (+130 gold)" },
        { "Send the soldiers", "Save what we can" },
        { "Build the school (-90 gold)", "Another year" },
        { "Rebuild in stone (-100 gold)", "Rebuild quickly" },
        { "Let the scholars study it", "Feed the city" },
        { "The clever one", "The brave one" },
        { "Give them the gold (-100 gold)", "Smile back" },
        { "Build an inn (-50 gold)", "Send them on" },
    };
    opt = opt ? 1 : 0;
    if (g->decision == BE_D_AGE) return k_age_opt[g->d_a < BE_AGE_COUNT ? g->d_a : 0][opt];
    if (g->decision >= BE_D_SETTLERS && g->decision <= BE_D_PILGRIMS) return o[g->decision - BE_D_SETTLERS][opt];
    if (g->decision == BE_D_REPUBLIC) return opt ? "Never!" : "Let the people vote";
    if (g->decision == BE_D_RETURN) return opt ? "Not yet" : "Go home";
    return NULL;
}

static bool age_answer(be_game_t *g, int opt, const char **msg)
{
    be_nation_t *P = &g->nation[0];
    switch (g->d_a) {
    case BE_AGE_WINTER:
        if (opt == 0) { if (!pay(g, 100, msg)) return false; P->food += 400; *msg = "+400 food"; }
        else { realm_mood(g, -3); *msg = "The people stack firewood"; }
        break;
    case BE_AGE_FEVER:
        if (opt == 0) {
            if (!pay(g, 80, msg)) return false;
            for (int i = 0; i < BE_CITIES; i++) if (g->city[i].used && g->city[i].owner == BE_PLAYER) add_health(&g->city[i], 20);
            *msg = "Doctors go to every city";
        } else {
            P->gold += 80;
            for (int i = 0; i < BE_CITIES; i++) if (g->city[i].used && g->city[i].owner == BE_PLAYER) add_health(&g->city[i], -10);
            *msg = "+80 gold, and more fever";
        }
        break;
    case BE_AGE_GOLDEN:
        if (opt == 0) { if (!pay(g, 80, msg)) return false; add_prestige(g, 0, 50); P->science += 150; *msg = "Our fame grows"; }
        else { realm_mood(g, 8); *msg = "The people cheer"; }
        break;
    case BE_AGE_TRADE:
        if (opt == 0) {
            if (!pay(g, 60, msg)) return false;
            for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].alive) rel_add(g, n, 0, 12);
            *msg = "Every nation comes";
        } else { P->gold += 150; realm_mood(g, -3); *msg = "+150 gold"; }
        break;
    case BE_AGE_DRUMS:
        if (opt == 0) { if (!pay(g, 100, msg)) return false; P->army += 100 + P->army / 5; *msg = "The army grows"; }
        else {
            if (P->gold < 60) { *msg = "The envoys walk, with empty hands"; break; }      // one answer must always be possible
            P->gold -= 60;
            for (int n = 1; n < BE_NATIONS; n++) if (g->nation[n].alive) rel_add(g, n, 0, 12);
            *msg = "They listen, for now";
        }
        break;
    default:
        if (opt == 0) { if (!pay(g, 120, msg)) return false; add_prestige(g, 0, 20); *msg = "The walls hold"; }
        else {
            for (int i = 0; i < BE_CITIES; i++) {
                be_city_t *c = &g->city[i];
                if (c->used && c->owner == BE_PLAYER && c->site == BE_SITE_EARTH) { c->pop -= c->pop / 20; add_mood(c, -4); }
            }
            *msg = "Streets sink into the sea";
        }
        break;
    }
    return true;
}

bool age_decide(be_game_t *g, int opt, const char **msg)
{
    int a = g->d_a % BE_CITIES;
    be_nation_t *P = &g->nation[0];
    be_city_t *c = &g->city[a];
    switch (g->decision) {
    case BE_D_AGE: return age_answer(g, opt, msg);
    case BE_D_SETTLERS:
        if (opt == 0) {
            if (P->gold < 120) { *msg = "Not enough gold"; return false; }
            int ci = found_city(g, BE_PLAYER);
            if (ci < 0) { *msg = "They find no good land"; break; }
            P->gold -= 120; c->pop -= 400; if (c->pop < 100) c->pop = 100;
            *msg = "A new town is born";
        } else { add_mood(c, -4); *msg = "They stay, and grumble"; }
        break;
    case BE_D_CIRCUS:
        if (opt == 0) { if (!pay(g, 30, msg)) return false; add_mood(c, 14); g->celebrate = 1; *msg = "The bear bows to you"; }
        else { add_mood(c, -3); *msg = "The drums fade away"; }
        break;
    case BE_D_RELIC:
        if (opt == 0) { add_prestige(g, 0, 35); add_mood(c, 5); be_log(g, BE_LOG_GOOD, "All of %s comes to see the golden mask", c->name); *msg = "Our fame grows"; }
        else { P->gold += 130; *msg = "+130 gold"; }
        break;
    case BE_D_FLOOD:
        if (opt == 0) {
            P->army -= P->army / 25; add_mood(c, 10);
            be_log(g, BE_LOG_GOOD, "Soldiers save %s from the river", c->name); *msg = "The dams hold";
        } else {
            if (c->lvl[BE_B_FARM] > 1) c->lvl[BE_B_FARM]--;
            add_mood(c, -5);
            be_log(g, BE_LOG_BAD, "The river takes the fields of %s", c->name); *msg = "Fields are lost";
        }
        break;
    case BE_D_SCHOOL:
        if (opt == 0) {
            if (!pay(g, 90, msg)) return false;
            P->science += 80; add_mood(c, 6);
            echo_add(g, BE_E_SCHOOL, a, 0, 6, 12);
            be_log(g, BE_LOG_GOOD, "The first free school opens in %s", c->name); *msg = "The first bell rings";
        } else { add_mood(c, -3); *msg = "The teachers sigh"; }
        break;
    case BE_D_FIRE:
        if (opt == 0) { if (!pay(g, 100, msg)) return false; add_health(c, 20); add_mood(c, 8); be_log(g, BE_LOG_GOOD, "%s is built again, in stone", c->name); *msg = "Stone does not burn"; }
        else {
            int lost = c->pop / 20; c->pop -= lost; g->died += (uint32_t)lost; add_mood(c, -8);
            if (c->lvl[BE_B_MARKET] > 1) c->lvl[BE_B_MARKET]--;
            be_log(g, BE_LOG_BAD, "The great fire of %s: %d dead", c->name, lost); *msg = "Wooden huts, once more";
        }
        break;
    case BE_D_BEAST:
        if (opt == 0) { P->science += 160; *msg = "+160 science"; }
        else { P->food += 200; add_health(c, -4); *msg = "+200 food. It tastes odd"; }
        break;
    case BE_D_HEIR:
        if (opt == 0) { P->science += 200; add_prestige(g, 0, 10); *msg = "+200 science"; }
        else { P->army += 60 + P->army / 10; *msg = "The soldiers cheer"; }
        break;
    case BE_D_BANKERS:
        if (opt == 0) {
            if (!pay(g, 100, msg)) return false;
            if (chance(g, 520)) { P->gold += 200; *msg = "They kept their word: +200"; }
            else { be_log(g, BE_LOG_BAD, "The bankers of %s have left in the night", c->name); *msg = "They left in the night"; }
        } else *msg = "They stop smiling";
        break;
    case BE_D_PILGRIMS:
        if (opt == 0) { if (!pay(g, 50, msg)) return false; P->gold += 20; add_prestige(g, 0, 20); add_mood(c, 6); *msg = "They bless the city"; }
        else { add_health(c, -5); *msg = "They walk on"; }
        break;
    case BE_D_REPUBLIC:
        g->ext4.republic_due = (uint16_t)(g->months + 180);
        g->ext4.anger = 0;
        if (opt == 0) {
            g->laws &= (uint16_t)~((1u << BE_L_HIGH_TAXES) | (1u << BE_L_CONSCRIPTION));
            for (int i = 0; i < BE_CITIES; i++) {
                if (!g->city[i].used || g->city[i].owner != BE_PLAYER) continue;
                if (g->city[i].happy < 65) g->city[i].happy = 65;
                g->city[i].unrest = 0;
            }
            end_reached(g, BE_END_REPUBLIC, "The people rule themselves now");
            *msg = "The people vote";
        } else { P->army -= P->army / 8; realm_mood(g, -5); be_log(g, BE_LOG_BAD, "Soldiers clear the squares"); *msg = "The squares are empty"; }
        break;
    case BE_D_RETURN:
        g->ext4.exile = 0;
        if (opt == 0) {
            int ci = g->d_b % BE_CITIES;
            if (!g->city[ci].used || g->city[ci].owner == BE_PLAYER) break;
            capture_city(g, ci, BE_PLAYER);
            g->city[ci].happy = 80;
            P->army += 300; P->food += 300;
            be_log(g, BE_LOG_GOOD, "We are home. %s opens its gates to us", g->city[ci].name); *msg = "We are home";
        } else *msg = "Home can wait";
        break;
    default: break;
    }
    return true;
}

/* ------------------------------------------------------------------ */
/* endings                                                             */
/* ------------------------------------------------------------------ */
const char *be_end_name(int era, int e)
{
    static const char *const stars[BE_ERA_COUNT] = { "Beyond Earth", "Beyond the Sky", "Around the World", "Back to the Stars" };
    static const char *const n[BE_END_COUNT] = { "", "A New World", "One Crown", "The Great Union", "The Shining Realm", "The Golden Roads", "Lord of All Crowns", "", "The People Rule" };
    return e == BE_END_STARS ? stars[eraof(era)] : e > 0 && e < BE_END_COUNT ? n[e] : "";
}
const char *be_end_how(int e)
{
    static const char *const h[BE_END_COUNT] = {
        "", "The colony on Mars lives on its own", "Every rival nation has fallen", "Every rival is our ally for 10 years, with two or more rivals left",
        "Five of the eight great works are ours", "Earn 20,000 gold from trade with rivals", "Every rival left obeys us for 5 years",
        "All sciences, a free Mars, and the star ship", "When the people ask for a vote, let them",
    };
    return e > 0 && e < BE_END_COUNT ? h[e] : "";
}
const char *be_end_text(const be_game_t *g, int e, char *buf, size_t n)
{
    static const char *const ship[BE_ERA_COUNT] = {
        "The star ship leaves with a thousand people aboard. They will never see Earth again, and they are singing.",
        "The Elder Flight rises, a hundred dragons strong, to the lands above the sky. The songs begin tonight.",
        "The great fleet returns from the other side. The world is round, and we have drawn all of it.",
        "The first ship since the Fall climbs into the dark. Children who never saw one point at the sky.",
    };
    static const char *const t[BE_END_COUNT] = {
        "", "Its people grow their own food and make their own air. They no longer need us, and they send flowers.",
        "The last banner is lowered. From one coast to the other there is one realm and one law: yours.",
        "The rulers of the world sign one paper on one table. The swords go to the smiths, to make ploughs.",
        "Travellers cross the world to see what we have built. Long after us, they will still look up.",
        "Every coin in the world has passed through our markets. The roads we opened will never close.",
        "One after the other they kneel. They keep their thrones, but every one of them looks at yours.",
        "", "The crown goes into a glass case. You cast your vote like all the others, and walk home.",
    };
    snprintf(buf, n, "%s", e == BE_END_STARS ? ship[eraof(g->era)] : e > 0 && e < BE_END_COUNT ? t[e] : "");
    return buf;
}
bool be_end_done(const be_game_t *g, int e) { return e > 0 && e < BE_END_COUNT && (g->ext2.won >> (e - 1) & 1); }

static int allies(const be_game_t *g) { int k = 0; for (int n = 1; n < BE_NATIONS; n++) k += g->nation[n].alive && (g->nation[0].ally >> n & 1); return k; }
static int vassals(const be_game_t *g) { int k = 0; for (int n = 1; n < BE_NATIONS; n++) k += g->nation[n].alive && be_is_vassal(g, n); return k; }
static int works(const be_game_t *g) { int k = 0; for (int w = 0; w < BE_W_COUNT; w++) k += be_has_wonder(g, BE_PLAYER, w); return k; }

int be_end_progress(const be_game_t *g, int e, char *buf, size_t n)
{
    const be_ext4_t *X = &g->ext4;
    int left = be_rivals_alive(g), v = 0, of = 1;
    char goal[48];
    buf[0] = 0;
    if (be_end_done(g, e)) { snprintf(buf, n, "reached"); return 100; }
    switch (e) {
    case BE_END_COLONY: { int pct, st = be_goal(g, goal, sizeof(goal), &pct); snprintf(buf, n, "%d of 5", st); return clampi(st * 20 + pct / 5, 0, 100); }
    case BE_END_CONQUEST: v = BE_NATIONS - 1 - left; of = BE_NATIONS - 1; break;
    case BE_END_UNION:
        if (left < 2) { snprintf(buf, n, "too late"); return 0; }
        if (allies(g) == left) { snprintf(buf, n, "year %d of %d", X->union_years, BE_UNION_YEARS); return 50 + X->union_years * 50 / BE_UNION_YEARS; }
        snprintf(buf, n, "%d of %d allies", allies(g), left); return allies(g) * 50 / left;
    case BE_END_WONDERS: v = works(g); of = BE_WONDERS_WIN; break;
    case BE_END_MERCHANT: snprintf(buf, n, "%lu gold", (unsigned long)X->trade); return (int)(X->trade * 100 / BE_TRADE_WIN > 100 ? 100 : X->trade * 100 / BE_TRADE_WIN);
    case BE_END_CROWNS:
        if (!left) { snprintf(buf, n, "too late"); return 0; }
        if (vassals(g) == left) { snprintf(buf, n, "year %d of %d", X->crown_years, BE_CROWN_YEARS); return 50 + X->crown_years * 50 / BE_CROWN_YEARS; }
        v = vassals(g); of = left; break;
    case BE_END_STARS: v = X->ship; of = BE_SHIP_PARTS; break;
    case BE_END_REPUBLIC: return 0;
    default: return 0;
    }
    if (v > of) v = of;
    snprintf(buf, n, "%d of %d", v, of);
    return v * 100 / of;
}

void end_reached(be_game_t *g, int e, const char *news)
{
    uint8_t bit = (uint8_t)(1u << (e - 1));
    if (g->ext2.won & bit) return;
    g->ext2.won |= bit;
    if (e != BE_END_COLONY) add_prestige(g, 0, 200);          // the colony has its own reward
    be_log(g, BE_LOG_GOOD, "%s", news);
    g->ext.ended = 1; g->ext2.ending = (uint8_t)e;
    g->celebrate = 6;
    if (__builtin_popcount(g->ext2.won) >= 3) unlock(g, 31);
}

void ends_step(be_game_t *g)
{
    be_ext4_t *X = &g->ext4;
    // deep unhappiness: the people ask for a vote
    int mood = 0, cities = 0;
    for (int i = 0; i < BE_CITIES; i++)
        if (g->city[i].used && g->city[i].owner == BE_PLAYER && g->city[i].site == BE_SITE_EARTH) { mood += g->city[i].happy; cities++; }
    if (cities && mood < cities * 35) { if (X->anger < 250) X->anger++; }
    else if (X->anger) X->anger--;
    if (g->decision == BE_D_NONE && X->anger >= 18 && g->months >= X->republic_due && !be_end_done(g, BE_END_REPUBLIC)) { g->decision = BE_D_REPUBLIC; g->d_a = 0; }
    // only the colonies are left: one day somebody calls us back
    if (!cities && (g->moon_city || g->mars_city)) {
        if (X->exile < 60000) X->exile++;
        if (X->exile >= 60 && g->decision == BE_D_NONE) {
            int best = -1;
            for (int i = 0; i < BE_CITIES; i++) {
                const be_city_t *c = &g->city[i];
                if (!c->used || c->site != BE_SITE_EARTH || c->owner == BE_PLAYER || be_nation_cities(g, c->owner) < 2) continue;
                if (best < 0 || c->happy < g->city[best].happy) best = i;
            }
            if (best >= 0) { g->decision = BE_D_RETURN; g->d_a = 0; g->d_b = (uint8_t)best; }
        }
    } else X->exile = 0;
    if (!cities || g->ext.ended == 1) return;
    // one at a time: the next one waits until this ending was seen
    if (works(g) >= BE_WONDERS_WIN && !be_end_done(g, BE_END_WONDERS)) end_reached(g, BE_END_WONDERS, "Our works are the wonder of the world");
    else if (X->trade >= BE_TRADE_WIN && !be_end_done(g, BE_END_MERCHANT)) end_reached(g, BE_END_MERCHANT, "All the roads of the world lead to us");
    if (g->month) return;
    int left = be_rivals_alive(g);
    X->union_years = left >= 2 && allies(g) == left ? (uint8_t)clampi(X->union_years + 1, 0, 200) : 0;
    X->crown_years = left >= 1 && vassals(g) == left ? (uint8_t)clampi(X->crown_years + 1, 0, 200) : 0;
    if (g->ext.ended == 1) return;
    if (X->union_years >= BE_UNION_YEARS && !be_end_done(g, BE_END_UNION)) end_reached(g, BE_END_UNION, "All nations join in one great union");
    else if (X->crown_years >= BE_CROWN_YEARS) end_reached(g, BE_END_CROWNS, "Every ruler of the world bows to us");
}

/* the star ship: the last great project of a world */
void be_ship_cost(int32_t *gold, int32_t *metal, int32_t *fuel, int32_t *sci) { *gold = 400; *metal = 300; *fuel = 150; *sci = 3000; }
bool be_ship_can(const be_game_t *g, const char **why)
{
    static char say[96];
    int32_t c[4];
    const be_nation_t *P = &g->nation[0];
    be_ship_cost(&c[0], &c[1], &c[2], &c[3]);
    const char *y = NULL;
    if (g->ext4.ship >= BE_SHIP_PARTS) y = "It has left. We still hear their songs";
    else if (!(g->achievements & BE_ACH_ALL_TECH)) y = "First learn every science";
    else if (!(g->achievements & BE_ACH_INDEPENDENT)) y = "First the colony on Mars must live on its own";
    else if (P->gold < c[0] || P->metal < c[1] || P->fuel < c[2] || P->science < c[3]) {
        snprintf(say, sizeof(say), "Next part: %ld gold, %ld metal, %ld fuel, %ld science", (long)c[0], (long)c[1], (long)c[2], (long)c[3]);
        y = say;
    }
    if (why) *why = y ? y : "";
    return !y;
}
bool be_act_ship(be_game_t *g, const char **msg)
{
    const char *why;
    if (!be_ship_can(g, &why)) { *msg = g->ext4.ship < BE_SHIP_PARTS && (g->achievements & BE_ACH_ALL_TECH) && (g->achievements & BE_ACH_INDEPENDENT) ? "We need more for it" : "Not yet"; return false; }
    int32_t c[4];
    be_nation_t *P = &g->nation[0];
    be_ship_cost(&c[0], &c[1], &c[2], &c[3]);
    P->gold -= c[0]; P->metal -= c[1]; P->fuel -= c[2]; P->science -= c[3];
    g->ext4.ship++;
    if (g->ext4.ship < BE_SHIP_PARTS) {
        be_log(g, BE_LOG_SPACE, "Part %d of %d of the great ship is finished", g->ext4.ship, BE_SHIP_PARTS);
        *msg = "One more part is finished";
        return true;
    }
    g->launch_fx = 6;
    unlock(g, 30);
    end_reached(g, BE_END_STARS, "The great ship leaves. The whole world watches");
    *msg = "It leaves!";
    return true;
}
