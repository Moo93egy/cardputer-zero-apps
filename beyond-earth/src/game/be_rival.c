// Beyond Earth - rivals: what the player can ask of them, offer, sign or threaten, and what they come to ask of us.
// Original code, MIT licence. The big events of diplomacy (wars, peace, battles) live in be_sim.c.
#include "be_int.h"
#include <stdio.h>
#include <string.h>

enum { LOAN = 300, LOAN_BACK = 360, LOAN_YEARS = 8 };

int be_deal_group(int d) { return d < BE_X_GIFT ? BE_G_ASK : d < BE_X_PACT ? BE_G_OFFER : d < BE_X_PEACE ? BE_G_TREATY : BE_G_THREAT; }

// our strength in percent of theirs
static int ratio(const be_game_t *g, int n)
{
    int them = be_military_strength(g, n);
    return clampi((int)((int64_t)be_military_strength(g, 0) * 100 / (them > 0 ? them : 1)), 0, 1000);
}
static int ask_gold(const be_game_t *g, int n)
{
    const be_nation_t *T = &g->nation[n];
    int v = clampi(60 + T->rel[0] * 3, 60, 300);
    return T->gold / 2 < v ? (int)(T->gold / 2) : v;
}
static int demand_chance(const be_game_t *g, int n) { return clampi((ratio(g, n) - 70) * 6 / 10, 5, 90); }
static int our_enemy(const be_game_t *g, int n)      // someone we fight and n does not, or -1
{
    for (int k = 1; k < BE_NATIONS; k++) if (k != n && g->nation[k].alive && at_war(g, 0, k) && !at_war(g, n, k)) return k;
    return -1;
}
static int their_enemy(const be_game_t *g, int n)    // another rival that n fights, or -1
{
    for (int k = 1; k < BE_NATIONS; k++) if (k != n && g->nation[k].alive && at_war(g, n, k)) return k;
    return -1;
}

void be_deal_info(const be_game_t *g, int n, int deal, be_deal_info_t *o)
{
    const be_nation_t *P = &g->nation[0], *T = &g->nation[n];
    const be_ext4_t *X = &g->ext4;
    bool war = at_war(g, 0, n), pact = (P->pact >> n) & 1, ally = (P->ally >> n) & 1, vassal = be_is_vassal(g, n);
    int op = T->rel[0], cd = X->cd[n][clampi(be_deal_group(deal), 0, BE_CD_COUNT - 1)], need = -101, gold = 0, enemy;
    bool waits = false;                              // this one has to wait for the cooldown of its group
    memset(o, 0, sizeof(*o));
    o->here = !war;
#define SAY(field, ...) snprintf(o->field, sizeof(o->field), __VA_ARGS__)
    switch (deal) {
    case BE_X_GOLD:
        SAY(name, "Ask for gold"); SAY(value, "+%d gold", ask_gold(g, n)); need = vassal ? -101 : 20; waits = true;
        SAY(hint, "The more they like us, the more they give. Opinion -15");
        if (T->gold < 60) { SAY(hint, "Their own treasury is empty"); need = 101; }
        break;
    case BE_X_FOOD:
        SAY(name, "Ask for food"); SAY(value, "+150 food"); need = vassal ? -101 : 5; waits = true;
        SAY(hint, "Grain for our cities. Opinion -8");
        break;
    case BE_X_LOAN:
        if (X->debt[n]) {
            int left = (int)X->debt_due[n] - (int)g->months;
            SAY(name, "Pay back the loan"); SAY(value, "-%d gold", X->debt[n]); gold = X->debt[n]; o->here = true;
            if (left > 0) SAY(hint, "They want it back in %d years. Opinion +10", (left + 11) / 12);
            else SAY(hint, "They want it back now. Opinion +10");
        } else {
            SAY(name, "Borrow gold"); SAY(value, "+%d gold", LOAN); need = 0;
            SAY(hint, "We pay back %d gold within %d years", LOAN_BACK, LOAN_YEARS);
            if (T->gold < LOAN) { SAY(hint, "They have too little gold themselves"); need = 101; }
        }
        break;
    case BE_X_TEACHER:
        SAY(name, "Ask for their teachers"); SAY(value, "+250 sci"); need = ally || vassal ? -101 : 40; waits = true;
        SAY(hint, "Their best minds teach in our cities. Opinion -10");
        break;
    case BE_X_GIFT:
        SAY(name, "Send a gift"); SAY(value, "60 gold"); gold = 60; o->here = true;
        SAY(hint, "Opinion +15. At 30 they sign a trade pact by themselves");
        break;
    case BE_X_SELL:
        SAY(name, "Sell them food"); SAY(value, "+60 gold"); need = -20; waits = true;
        SAY(hint, "150 food for 60 gold. Opinion +3");
        if (P->food < 150) { SAY(hint, "We need 150 food to sell"); need = 101; }
        break;
    case BE_X_SHARE:
        SAY(name, "Share our science"); SAY(value, "150 sci");
        SAY(hint, "Opinion +18, but it helps them to reach space");
        if (P->science < 150) { SAY(hint, "Our scholars must first collect 150 science"); need = 101; }
        break;
    case BE_X_WED:
        SAY(name, "Propose a wedding"); SAY(value, "120 gold"); gold = 120; need = 45; o->here = !war && !be_is_wed(g, n);
        SAY(hint, "Two ruling houses become one family: they stay friendly");
        break;
    case BE_X_PACT:
        SAY(name, pact ? "End the trade pact" : "Trade pact"); need = pact ? -101 : 20; o->drastic = pact;
        SAY(hint, pact ? "We lose 7 gold a month and 10 opinion" : "+7 gold a month, twice that with the Free Trade law");
        break;
    case BE_X_ALLY:
        SAY(name, ally ? "End the alliance" : "Form an alliance"); need = ally ? -101 : 55; o->drastic = ally;
        SAY(hint, ally ? "They stand by us in every war" : "They will stand by us in every war");
        if (!ally && !pact) { SAY(hint, "Needs a trade pact first"); need = 101; }
        break;
    case BE_X_EXPEDITION:
        SAY(name, "Joint expedition"); SAY(value, "150 gold"); gold = 150; waits = true;
        SAY(hint, "One flight, two flags: +350 science, +80 fuel, opinion +10");
        if (!be_has_tech(g, BE_T_ROCKETRY)) { SAY(hint, "We need Rocketry first"); need = 101; }
        else if (!pact) { SAY(hint, "Needs a trade pact first"); need = 101; }
        break;
    case BE_X_JOIN:
        enemy = our_enemy(g, n);
        o->here = !war && enemy > 0;
        SAY(name, "Ask them to join our war"); SAY(value, "100 gold"); gold = 100; need = ally || vassal ? -101 : 50;
        if (enemy > 0) SAY(hint, "They attack the %s at our side", g->nation[enemy].name);
        break;
    case BE_X_MEDIATE:
        enemy = their_enemy(g, n);
        o->here = !war && enemy > 0 && !at_war(g, 0, enemy);
        SAY(name, "Make peace for them"); SAY(value, "80 gold"); gold = 80; need = 0; waits = true;
        if (enemy > 0) SAY(hint, "End their war with the %s. Both like us more", g->nation[enemy].name);
        break;
    case BE_X_PEACE:
        SAY(name, "Offer peace"); o->here = war;
        SAY(hint, "They accept if tired of war or losing it");
        break;
    case BE_X_WAR:
        SAY(name, "Declare war"); o->drastic = true;
        SAY(hint, vassal ? "They will no longer obey us" : ally ? "It breaks our alliance" : "Then pick one of their cities to attack it");
        break;
    case BE_X_DEMAND:
        SAY(name, "Demand gold"); SAY(value, "%d%% yes", demand_chance(g, n)); waits = true; o->here = !war && !vassal; o->drastic = true;
        SAY(hint, "200 gold if they fear our army. Opinion -30, or even war");
        break;
    case BE_X_SPY:
        SAY(name, "Send a spy"); SAY(value, "50 gold"); gold = 50; waits = true; o->here = true;
        SAY(hint, war ? "6 in 10 come home. Success: their army shrinks" : "6 in 10 come home. Success: +200 science");
        break;
    case BE_X_VASSAL:
        o->here = true;
        if (vassal) { SAY(name, "Set them free"); SAY(hint, "We lose their yearly tribute. Opinion +40"); o->drastic = true; break; }
        SAY(name, "Make them obey us"); o->drastic = true;
        SAY(hint, "They keep their cities and pay us gold every month");
        if (ratio(g, n) < 300) { SAY(hint, "Our army must be 3 times theirs. Now it is %d.%d times", ratio(g, n) / 100, ratio(g, n) / 10 % 10); need = 101; }
        break;
    default: o->here = false; return;
    }
    o->can = o->here;
    if (need > 100) o->can = false;
    else if (waits && cd) { o->can = false; SAY(hint, "Too soon after the last time. Try again in %d months", cd); }
    else if (T->rel[0] < need) { o->can = false; SAY(hint, "They must like us more: opinion %d, now %d", need, op); }
    else if (P->gold < gold) { o->can = false; SAY(hint, "We need %d gold", gold); }
#undef SAY
}

static bool lucky(be_game_t *g, int pct) { return rnd(g, 100) < pct; }
static void tidy(be_game_t *g, int n)                // what a war or a fall ends
{
    be_ext4_t *X = &g->ext4;
    if (g->nation[n].alive && !at_war(g, 0, n)) return;
    X->vassal &= (uint8_t)~(1u << n);
    X->wed &= (uint8_t)~(1u << n);
    if (!g->nation[n].alive) X->debt[n] = 0;
}

bool be_act_deal(be_game_t *g, int n, int deal, const char **msg)
{
    static char say[48];
    if (n <= 0 || n >= BE_NATIONS || !g->nation[n].alive || deal < 0 || deal >= BE_X_DEALS) { *msg = "No such nation"; return false; }
    be_deal_info_t d;
    be_deal_info(g, n, deal, &d);
    be_nation_t *P = &g->nation[0], *T = &g->nation[n];
    be_ext4_t *X = &g->ext4;
    uint8_t *cd = &X->cd[n][clampi(be_deal_group(deal), 0, BE_CD_COUNT - 1)];
    if (!d.here) { *msg = "Not possible now"; return false; }
    if (!d.can) { *msg = T->rel[0] < 20 ? "They refuse" : "Not possible now"; return false; }
    int k;
    switch (deal) {
    case BE_X_GOLD:
        k = ask_gold(g, n);
        T->gold -= k; P->gold += k; rel_add(g, n, 0, -15); *cd = 18;
        be_log(g, BE_LOG_GOOD, "%s helps us with %d gold", T->name, k);
        snprintf(say, sizeof(say), "They send %d gold", k); *msg = say; return true;
    case BE_X_FOOD:
        P->food += 150; T->food = T->food > 150 ? T->food - 150 : 0; rel_add(g, n, 0, -8); *cd = 18;
        be_log(g, BE_LOG_GOOD, "%s sends us grain", T->name);
        *msg = "+150 food"; return true;
    case BE_X_LOAN:
        if (X->debt[n]) {
            P->gold -= X->debt[n]; T->gold += X->debt[n]; X->debt[n] = 0; rel_add(g, n, 0, 10);
            be_log(g, BE_LOG_GOOD, "Our debt to %s is paid", T->name);
            *msg = "We owe them nothing"; return true;
        }
        T->gold -= LOAN; P->gold += LOAN;
        X->debt[n] = LOAN_BACK; X->debt_due[n] = (uint16_t)(g->months + LOAN_YEARS * 12);
        be_log(g, BE_LOG_INFO, "%s lends us %d gold", T->name, LOAN);
        *msg = "+300 gold, on trust"; return true;
    case BE_X_TEACHER:
        P->science += 250; rel_add(g, n, 0, -10); *cd = 18;
        be_log(g, BE_LOG_GOOD, "Teachers from %s: +250 sci", T->name);
        *msg = "+250 science"; return true;
    case BE_X_GIFT: return be_act_diplo(g, n, 0, msg);
    case BE_X_SELL:
        P->food -= 150; T->food += 150; T->gold = T->gold > 60 ? T->gold - 60 : 0; P->gold += 60; X->trade += 60; rel_add(g, n, 0, 3); *cd = 6;
        *msg = "+60 gold"; return true;
    case BE_X_SHARE:
        P->science -= 150; T->tech_pts += 500; rel_add(g, n, 0, 18);
        be_log(g, BE_LOG_GOOD, "Our scholars teach in %s", T->name);
        *msg = "They will remember it"; return true;
    case BE_X_WED:
        P->gold -= 120; X->wed |= (uint8_t)(1u << n); rel_add(g, n, 0, 20); rel_add(g, 0, n, 20); add_prestige(g, 0, 30); g->celebrate = 3;
        be_log(g, BE_LOG_FAMILY, "A wedding binds us to %s", T->name);
        *msg = "The bells ring in every city"; return true;
    case BE_X_PACT: return be_act_diplo(g, n, 1, msg);
    case BE_X_ALLY: return be_act_diplo(g, n, 2, msg);
    case BE_X_EXPEDITION:
        P->gold -= 150; *cd = 30;
        if (!lucky(g, 85)) {
            be_log(g, BE_LOG_BAD, "The joint expedition with %s is lost", T->name);
            rel_add(g, n, 0, -5); *msg = "The expedition is lost"; return true;
        }
        P->science += 350; P->fuel += 80; T->tech_pts += 600; rel_add(g, n, 0, 10); rel_add(g, 0, n, 10);
        add_prestige(g, 0, 15); add_prestige(g, n, 15); g->launch_fx = 3;
        be_log(g, BE_LOG_SPACE, "One crew, two flags: we fly with %s", T->name);
        *msg = "+350 science, +80 fuel"; return true;
    case BE_X_JOIN:
        k = our_enemy(g, n);
        P->gold -= 100; rel_add(g, n, 0, -10);
        declare_war(g, n, k);
        *msg = "They march with us"; return true;
    case BE_X_MEDIATE:
        k = their_enemy(g, n);
        P->gold -= 80; *cd = 12;
        make_peace(g, n, k);
        rel_add(g, n, 0, 12); rel_add(g, k, 0, 12); add_prestige(g, 0, 20);
        *msg = "They sign the peace here"; return true;
    case BE_X_PEACE: return be_act_diplo(g, n, 4, msg);
    case BE_X_WAR:
        k = be_act_diplo(g, n, 3, msg);
        tidy(g, n);
        return k;
    case BE_X_DEMAND:
        *cd = 24;
        if (lucky(g, demand_chance(g, n))) {
            k = T->gold < 200 ? (int)T->gold : 200;
            T->gold -= k; P->gold += k; rel_add(g, n, 0, -30);
            be_log(g, BE_LOG_GOOD, "%s pays us %d gold out of fear", T->name, k);
            *msg = "They pay"; return true;
        }
        rel_add(g, n, 0, -20);
        if (T->personality == 0 && lucky(g, 50)) { declare_war(g, n, 0); tidy(g, n); *msg = "They answer with war!"; }
        else { be_log(g, BE_LOG_BAD, "%s laughs at our demand", T->name); *msg = "They laugh at us"; }
        return true;
    case BE_X_SPY:
        P->gold -= 50; *cd = 8;
        if (!lucky(g, 60)) {
            rel_add(g, n, 0, -25);
            be_log(g, BE_LOG_BAD, "Our spy is caught in %s", T->name);
            *msg = "Our spy is caught"; return true;
        }
        if (at_war(g, 0, n)) { T->army -= T->army / 10; be_log(g, BE_LOG_WAR, "Our spy burns the stores of %s", T->name); *msg = "Their army shrinks"; }
        else { P->science += 200; be_log(g, BE_LOG_GOOD, "Our spy returns from %s: +200 sci", T->name); *msg = "+200 science"; }
        return true;
    case BE_X_VASSAL:
        if (be_is_vassal(g, n)) {
            X->vassal &= (uint8_t)~(1u << n); rel_add(g, n, 0, 40);
            be_log(g, BE_LOG_GOOD, "We set %s free", T->name);
            *msg = "They thank us"; return true;
        }
        if (at_war(g, 0, n)) make_peace(g, 0, n);
        X->vassal |= (uint8_t)(1u << n); P->pact |= (uint8_t)(1u << n); T->pact |= 1u;
        add_prestige(g, 0, 40);
        be_log(g, BE_LOG_WAR, "%s bows to us and pays tribute", T->name);
        *msg = "They bow to us"; return true;
    }
    return false;
}

/* ------------------------------------------------------------------ */
/* rivals come to us                                                   */
/* ------------------------------------------------------------------ */
bool is_rival_decision(int d) { return d >= BE_D_LOAN_DUE && d <= BE_D_FREEDOM; }

static void new_ruler(be_game_t *g, int n)
{
    be_nation_t *N = &g->nation[n];
    snprintf(N->leader, sizeof(N->leader), "%s", random_name(g));
    N->leader_age = (uint8_t)(25 + rnd(g, 20));
    N->leader_trait = (uint8_t)rnd(g, 3);
}
static void rise_again(be_game_t *g, int n, int ci)  // a fallen nation gets a city back
{
    be_nation_t *N = &g->nation[n];
    capture_city(g, ci, n);
    N->alive = 1;
    N->war = N->pact = N->ally = 0;
    N->war_months = 0;
    N->army = 300; N->gold = 400; N->food = 400; N->metal = 200;
    for (int k = 0; k < BE_NATIONS; k++) N->rel[k] = g->nation[k].rel[n] = 0;
    new_ruler(g, n);
    add_mood(&g->city[ci], 40);
    be_log(g, BE_LOG_WAR, "%s rises again in %s", N->name, g->city[ci].name);
}

static void yearly(be_game_t *g)
{
    be_ext4_t *X = &g->ext4;
    // rivals quarrel among themselves; in the years of the war drums far more often
    int a = 1 + rnd(g, BE_NATIONS - 1), b = 1 + rnd(g, BE_NATIONS - 1);
    if (a != b && g->nation[a].alive && g->nation[b].alive && !at_war(g, a, b) && chance(g, X->age == BE_AGE_DRUMS ? 400 : 120)) {
        rel_add(g, a, b, -45); rel_add(g, b, a, -45);
        g->nation[a].pact &= (uint8_t)~(1u << b); g->nation[b].pact &= (uint8_t)~(1u << a);
        be_log(g, BE_LOG_INFO, "%s and %s quarrel over a border", g->nation[a].name, g->nation[b].name);
    }
    for (int n = 1; n < BE_NATIONS; n++) {
        be_nation_t *T = &g->nation[n];
        if (!T->alive) {                             // the old banner is not forgotten
            if (!chance(g, 50)) continue;
            int ci = rnd(g, BE_CITIES);
            const be_city_t *c = &g->city[ci];
            if (!c->used || c->site != BE_SITE_EARTH || be_nation_cities(g, c->owner) < 2) continue;
            if (c->owner != BE_PLAYER) rise_again(g, n, ci);
            else if (c->happy < 60 && g->decision == BE_D_NONE) { g->decision = BE_D_FREEDOM; g->d_a = (uint8_t)n; g->d_b = (uint8_t)ci; }
            continue;
        }
        if (be_is_wed(g, n) && T->rel[0] < 35) rel_add(g, n, 0, 8);
        if (be_is_vassal(g, n) && ratio(g, n) < 200 && chance(g, 300)) {
            X->vassal &= (uint8_t)~(1u << n);
            rel_add(g, n, 0, -20);
            be_log(g, BE_LOG_WAR, "%s no longer obeys us", T->name);
        }
    }
}

void rivals_step(be_game_t *g)
{
    be_ext4_t *X = &g->ext4;
    for (int n = 1; n < BE_NATIONS; n++) {
        tidy(g, n);
        for (int k = 0; k < BE_CD_COUNT; k++) if (X->cd[n][k]) X->cd[n][k]--;
        if (g->nation[n].alive && be_is_vassal(g, n)) g->nation[0].gold += 10 + 5 * be_nation_cities(g, n);
    }
    if (g->month == 6) yearly(g);
    if (g->decision != BE_D_NONE || be_nation_cities(g, 0) == 0) return;
    for (int n = 1; n < BE_NATIONS; n++)
        if (X->debt[n] && g->months >= X->debt_due[n] && !at_war(g, 0, n)) { g->decision = BE_D_LOAN_DUE; g->d_a = (uint8_t)n; return; }
    if (g->months < 36 || !chance(g, 14)) return;
    int n = 1 + rnd(g, BE_NATIONS - 1), d = BE_D_NONE, b = 0;
    const be_nation_t *T = &g->nation[n];
    if (!T->alive || at_war(g, 0, n)) return;
    switch (rnd(g, 5)) {
    case 0: case 1: if (T->rel[0] >= -20) d = BE_D_BEG; break;
    case 2:
        b = their_enemy(g, n);
        if (b > 0 && T->rel[0] >= 10 && !at_war(g, 0, b)) d = BE_D_JOIN_WAR;
        break;
    case 3: if (T->rel[0] >= 35 && !be_is_wed(g, n)) d = BE_D_WEDDING; break;
    default: if (be_nation_cities(g, n) >= 3 && (T->rel[0] < 20 || chance(g, 300))) d = BE_D_CIVIL_WAR; break;
    }
    if (d == BE_D_NONE) return;
    if (d == BE_D_CIVIL_WAR) b = random_city_of(g, n);
    g->decision = (uint8_t)d; g->d_a = (uint8_t)n; g->d_b = (uint8_t)(b < 0 ? 0 : b);
}

bool rival_text(const be_game_t *g, char *buf, size_t n)
{
    const be_nation_t *T = &g->nation[g->d_a % BE_NATIONS];
    const char *title = be_leader_title(g->era, T->leader_trait);
    switch (g->decision) {
    case BE_D_LOAN_DUE: snprintf(buf, n, "%s %s of %s wants the %d gold back that we borrowed.", title, T->leader, T->name, g->ext4.debt[g->d_a % BE_NATIONS]); return true;
    case BE_D_BEG: snprintf(buf, n, "A bad year for the %s. %s %s swallows their pride and asks us for gold.", T->name, title, T->leader); return true;
    case BE_D_JOIN_WAR: snprintf(buf, n, "The %s fights the %s and asks us to join the war.", T->name, g->nation[g->d_b % BE_NATIONS].name); return true;
    case BE_D_WEDDING: snprintf(buf, n, "%s %s of %s proposes a wedding between our houses.", title, T->leader, T->name); return true;
    case BE_D_CIVIL_WAR: snprintf(buf, n, "Civil war in the %s! Rebels hold %s and offer to join our realm.", T->name, g->city[g->d_b % BE_CITIES].name); return true;
    case BE_D_FREEDOM: snprintf(buf, n, "The old banner of the %s flies over %s again. The people want their nation back.", T->name, g->city[g->d_b % BE_CITIES].name); return true;
    default: return false;
    }
}
const char *rival_option(const be_game_t *g, int opt)
{
    static char due[32];
    switch (g->decision) {
    case BE_D_LOAN_DUE: snprintf(due, sizeof(due), "Pay it back (-%d gold)", g->ext4.debt[g->d_a % BE_NATIONS]); return opt ? "We will not pay" : due;
    case BE_D_BEG: return opt ? "Send them away" : "Help them (-100 gold)";
    case BE_D_JOIN_WAR: return opt ? "Stay out of it" : "Join the war";
    case BE_D_WEDDING: return opt ? "Decline politely" : "Celebrate (-60 gold)";
    case BE_D_CIVIL_WAR: return opt ? "Send the ruler gold (-80 gold)" : "Take the city in";
    case BE_D_FREEDOM: return opt ? "Send the army" : "Let them go";
    default: return NULL;
    }
}

bool rival_decide(be_game_t *g, int opt, const char **msg)
{
    int a = g->d_a % BE_NATIONS, b = g->d_b;
    be_nation_t *P = &g->nation[0], *T = &g->nation[a];
    be_ext4_t *X = &g->ext4;
    switch (g->decision) {
    case BE_D_LOAN_DUE:
        if (opt == 0) {
            if (!pay(g, X->debt[a], msg)) return false;
            T->gold += X->debt[a]; rel_add(g, a, 0, 10);
            be_log(g, BE_LOG_GOOD, "Our debt to %s is paid", T->name); *msg = "We owe them nothing";
        } else {
            rel_add(g, a, 0, -45); add_prestige(g, 0, -20);
            be_log(g, BE_LOG_BAD, "We break our word to %s", T->name); *msg = "They will not forget this";
            if (T->rel[0] < -50 && rnd(g, 2)) declare_war(g, a, 0);
        }
        X->debt[a] = 0;
        break;
    case BE_D_BEG:
        if (opt == 0) {
            if (!pay(g, 100, msg)) return false;
            T->gold += 100; rel_add(g, a, 0, 22);
            be_log(g, BE_LOG_GOOD, "We help %s through a bad year", T->name);
            echo_add(g, BE_E_HELPED, a, 0, 3, 8); *msg = "They will remember it";
        } else { rel_add(g, a, 0, -12); echo_add(g, BE_E_REFUSED, a, 0, 3, 8); *msg = "They leave in silence"; }
        break;
    case BE_D_JOIN_WAR:
        if (opt == 0 && b > 0 && b < BE_NATIONS && g->nation[b].alive) { rel_add(g, a, 0, 30); declare_war(g, 0, b); *msg = "We march with them"; }
        else { rel_add(g, a, 0, -8); *msg = "They will fight alone"; }
        break;
    case BE_D_WEDDING:
        if (opt == 0) {
            if (!pay(g, 60, msg)) return false;
            X->wed |= (uint8_t)(1u << a); rel_add(g, a, 0, 15); rel_add(g, 0, a, 15); add_prestige(g, 0, 20); realm_mood(g, 4); g->celebrate = 3;
            be_log(g, BE_LOG_FAMILY, "A wedding binds us to %s", T->name); *msg = "The bells ring in every city";
        } else { rel_add(g, a, 0, -6); *msg = "They hide their hurt"; }
        break;
    case BE_D_CIVIL_WAR:
        if (opt == 0) {
            if (b < BE_CITIES && g->city[b].used && g->city[b].owner == a) {
                be_log(g, BE_LOG_WAR, "%s leaves %s and joins us", g->city[b].name, T->name);
                capture_city(g, b, BE_PLAYER); add_mood(&g->city[b], 25);
                echo_add(g, BE_E_REBELS, a, b, 3, 7);
            }
            rel_add(g, a, 0, -50); *msg = "A new city is ours";
        } else {
            if (!pay(g, 80, msg)) return false;
            rel_add(g, a, 0, 35); T->army -= T->army / 5;
            be_log(g, BE_LOG_GOOD, "We help %s keep its realm together", T->name); *msg = "The ruler thanks us";
        }
        break;
    case BE_D_FREEDOM:
        if (b >= BE_CITIES || !g->city[b].used || g->city[b].owner != BE_PLAYER || T->alive) break;
        if (opt == 0) { rise_again(g, a, b); rel_add(g, a, 0, 45); rel_add(g, 0, a, 30); add_prestige(g, 0, 25); *msg = "A nation returns, as a friend"; }
        else {
            P->army -= P->army * 15 / 100; add_mood(&g->city[b], -15);
            be_log(g, BE_LOG_BAD, "Our soldiers tear down the banner in %s", g->city[b].name); *msg = "The banner falls, at a cost";
        }
        break;
    default: break;
    }
    return true;
}
