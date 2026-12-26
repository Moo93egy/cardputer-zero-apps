// Beyond Earth - what the parts of the simulation share: be_sim.c, be_rival.c and be_age.c. Not for the screens.
#pragma once
#include "be_sim.h"

static inline int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

// be_sim.c
int rnd(be_game_t *g, int n);                        // 0 .. n - 1
bool chance(be_game_t *g, int per_mille);
bool pay(be_game_t *g, int32_t gold, const char **msg);
void rel_add(be_game_t *g, int a, int b, int d);     // what a thinks of b
void declare_war(be_game_t *g, int a, int b);
void make_peace(be_game_t *g, int a, int b);
void capture_city(be_game_t *g, int ci, int to);
void unlock(be_game_t *g, int achievement);
void echo_add(be_game_t *g, int kind, int a, int b, int min_years, int max_years);
int player_city_random(be_game_t *g);
int random_city_of(be_game_t *g, int n);
int new_family(be_game_t *g, int city, int trade);
int new_citizen(be_game_t *g, int fam, int city, int age);
void make_city_name(be_game_t *g, char *out);
const char *random_name(be_game_t *g);
static inline void add_prestige(be_game_t *g, int n, int d) { g->nation[n].prestige = (uint16_t)clampi(g->nation[n].prestige + d, 0, 60000); }
static inline void add_mood(be_city_t *c, int d) { c->happy = (uint8_t)clampi(c->happy + d, 0, 100); }
static inline void add_health(be_city_t *c, int d) { c->health = (uint8_t)clampi(c->health + d, 0, 100); }
static inline bool at_war(const be_game_t *g, int a, int b) { return (g->nation[a].war >> b) & 1; }
void realm_mood(be_game_t *g, int d);                // in all our cities

// be_rival.c: rivals who come to us. Each works like its namesake in be_sim.c.
void rivals_step(be_game_t *g);
bool rival_text(const be_game_t *g, char *buf, size_t n);              // false: not a decision of this file
const char *rival_option(const be_game_t *g, int opt);                 // NULL: not of this file
bool rival_decide(be_game_t *g, int opt, const char **msg);            // false: can't pay
bool is_rival_decision(int d);

// be_age.c: ages, more events, endings
void ages_step(be_game_t *g);
void ages_new(be_game_t *g, int months);             // the next age begins after about this time
bool age_event(be_game_t *g, int decision, int city);                  // true if it can happen now
bool age_text(const be_game_t *g, char *buf, size_t n);
const char *age_option(const be_game_t *g, int opt);
bool age_decide(be_game_t *g, int opt, const char **msg);
bool is_age_decision(int d);
void end_reached(be_game_t *g, int end, const char *news);
void ends_step(be_game_t *g);
