// Beyond Earth - civilization and space colony simulation.
// Pure C, no ESP-IDF dependencies, so it also builds and runs on a PC for tests.
// One step = one month.
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define BE_SAVE_VERSION 8

#define BE_NATIONS   4    // nation 0 is the player
#define BE_CITIES    18   // Earth cities + Moon base + Mars base
#define BE_FAMILIES  56
#define BE_CITIZENS  96
#define BE_MAP_W     30   // world map tiles (8 px each)
#define BE_MAP_H     19
#define BE_LOG       40
#define BE_MISSIONS  6
#define BE_NAME      14
#define BE_LOG_TEXT  60
#define BE_PLAYER    0

typedef enum { BE_SITE_EARTH = 0, BE_SITE_MOON, BE_SITE_MARS } be_site_t;

typedef enum {
    // Earth buildings
    BE_B_FARM = 0, BE_B_MINE, BE_B_LAB, BE_B_MARKET, BE_B_BARRACKS, BE_B_REFINERY,
    // Colony modules
    BE_B_HABITAT, BE_B_OXYGEN, BE_B_ICE, BE_B_GREENHOUSE, BE_B_SOLAR,
    // later Earth buildings
    BE_B_HOSPITAL, BE_B_THEATRE,
    BE_B_COUNT
} be_building_t;

typedef enum {
    BE_T_IRRIGATION = 0, BE_T_MEDICINE, BE_T_METALLURGY, BE_T_BANKING, BE_T_EDUCATION,
    BE_T_TACTICS, BE_T_ELECTRICITY, BE_T_ROCKETRY, BE_T_COMPUTING, BE_T_TREATIES,
    BE_T_ORBITAL, BE_T_LIFE_SUPPORT, BE_T_LUNAR_MINING, BE_T_NUCLEAR_DRIVE,
    BE_T_MARS_HABITAT, BE_T_HYDROPONICS, BE_T_TERRAFORMING, BE_T_FUSION,
    BE_T_GENETICS, BE_T_ROBOTICS, BE_T_ASTEROID_MINING, BE_T_SPACE_ELEVATOR,
    BE_T_COUNT
} be_tech_t;

typedef enum {
    BE_L_CONSCRIPTION = 0, BE_L_HIGH_TAXES, BE_L_RATIONING, BE_L_SCIENCE, BE_L_FREE_TRADE,
    BE_L_SPACE_ACT, BE_L_HEALTHCARE, BE_L_OPEN_BORDERS,
    BE_L_COUNT
} be_law_t;
#define BE_MAX_LAWS 3

typedef enum {
    BE_R_FARMER = 0, BE_R_MINER, BE_R_SCHOLAR, BE_R_MERCHANT, BE_R_SOLDIER, BE_R_ASTRONAUT,
    BE_R_COUNT
} be_role_t;

typedef enum {
    BE_M_SATELLITE = 0, BE_M_MOON_CREW, BE_M_MARS_CREW, BE_M_MOON_CARGO, BE_M_MARS_CARGO,
    BE_M_COUNT
} be_mission_kind_t;

typedef enum {
    BE_LOG_INFO = 0, BE_LOG_GOOD, BE_LOG_BAD, BE_LOG_WAR, BE_LOG_SPACE, BE_LOG_FAMILY
} be_log_kind_t;

typedef enum {
    BE_D_NONE = 0, BE_D_DROUGHT, BE_D_REFUGEES, BE_D_INVENTOR, BE_D_LEAK, BE_D_TRIBUTE,
    BE_D_STRIKE, BE_D_DUST_STORM, BE_D_PEACE_OFFER,
    BE_D_PRODIGY, BE_D_FEUD, BE_D_VOLUNTEER, BE_D_RACE,
    BE_D_EPIDEMIC, BE_D_COMET, BE_D_SPY, BE_D_FESTIVAL, BE_D_COLLAPSE, BE_D_MARS_BABY,
    BE_D_ERA_RAID, BE_D_PLOT,
    BE_D_ECHO,                    // an old decision comes back (d_a = echo slot)
    BE_D_EXPLORERS, BE_D_GOLD_RUSH, BE_D_ARTIST, BE_D_EXCHANGE, BE_D_TAX_REVOLT, BE_D_WORKS,
    BE_D_TALE,                    // a chapter of one of the era's tales (d_a = chapter)
    BE_D_AGE,                     // a new age begins (d_a = be_age_kind_t)
    BE_D_SETTLERS, BE_D_CIRCUS, BE_D_RELIC, BE_D_FLOOD, BE_D_SCHOOL, BE_D_FIRE, BE_D_BEAST, BE_D_HEIR, BE_D_BANKERS, BE_D_PILGRIMS,
    BE_D_LOAN_DUE, BE_D_BEG, BE_D_JOIN_WAR, BE_D_WEDDING, BE_D_CIVIL_WAR, BE_D_FREEDOM,    // d_a = the rival
    BE_D_REPUBLIC, BE_D_RETURN,
    BE_D_COUNT
} be_decision_t;

// what a player city works on; it builds by itself to match
typedef enum { BE_F_FOOD = 0, BE_F_INDUSTRY, BE_F_SCIENCE, BE_F_DEFENSE, BE_F_COUNT } be_focus_t;

typedef struct {
    char name[BE_NAME];
    uint8_t alive;
    uint8_t personality;          // 0 aggressive, 1 trader, 2 scholar
    uint8_t space_stage;          // AI: 0 none 1 satellite 2 moon 3 mars
    uint8_t war;                  // bitmask of nations at war with
    uint8_t pact;                 // trade pacts
    uint8_t ally;                 // alliances
    int8_t rel[BE_NATIONS];       // opinion of other nations, -100..100
    int32_t gold, food, metal, fuel, science;
    int32_t army;                 // soldiers
    int32_t tech_pts;             // AI research progress
    uint16_t war_months;
    uint16_t prestige;
    char leader[10];              // ruler's first name
    uint8_t leader_age;
    uint8_t leader_trait;         // see be_leader_title
} be_nation_t;

typedef struct {
    char name[BE_NAME];
    uint8_t used;
    uint8_t owner;
    uint8_t site;                 // be_site_t
    uint8_t happy;                // 0..100
    uint8_t health;               // 0..100
    uint8_t unrest;               // months of low happiness
    uint8_t lvl[BE_B_COUNT];
    int32_t pop;                  // people (colonies: colonists)
    int16_t o2, water, cfood, power; // colony stocks (o2/water/food), power balance
    uint8_t selfsuff;             // months a colony has been self-sufficient
    uint8_t x, y;                 // map tile (Earth cities)
    uint8_t focus;                // player cities: be_focus_t, what the city builds by itself
} be_city_t;

typedef struct {
    char name[BE_NAME];
    uint8_t used;
    uint8_t city;
    uint8_t trade;                // be_role_t
    uint8_t gen;                  // generation
    uint16_t members;
    int16_t wealth;
    uint8_t feud;                 // family index + 1, or 0
    uint8_t pad;
} be_family_t;

typedef struct {
    char first[10];
    uint8_t used;
    uint8_t family;
    uint8_t city;
    uint8_t role;
    uint8_t age;                  // years
    uint8_t birth_month;
    uint8_t food, health, mood;   // needs 0..100
    uint8_t skill;                // 0..100
    uint8_t fav;                  // followed by the player
    uint8_t title;                // 0 none 1 governor 2 general 3 lead scientist 4 commander
    uint8_t trait;                // personality, see be_trait_name
    uint8_t flags;                // BE_CF_*
} be_citizen_t;

typedef struct {
    uint8_t used;
    uint8_t kind;                 // be_mission_kind_t
    uint8_t eta;                  // months left
    uint8_t crew;                 // colonists aboard
    uint8_t commander;            // citizen index + 1, or 0
    uint8_t pad;
    int16_t cargo;                // supplies
} be_mission_t;

typedef struct {
    uint16_t year;
    uint8_t month;
    uint8_t kind;
    char text[BE_LOG_TEXT];
} be_log_t;

// echoes: a decision that comes back years later
#define BE_ECHOES 8
typedef enum {
    BE_E_NONE = 0, BE_E_REFUGEE_GOOD, BE_E_REFUGEE_BAD, BE_E_PRODIGY, BE_E_TRIBUTE, BE_E_SPY, BE_E_FEVER,
    BE_E_FEUD, BE_E_WEDDING, BE_E_STRIKE, BE_E_REVOLT, BE_E_INVENTOR,
    BE_E_HELPED, BE_E_REFUSED, BE_E_SCHOOL, BE_E_REBELS,
    BE_E_COUNT
} be_echo_kind_t;
typedef struct {
    uint16_t due;                 // g->months when it comes back
    uint16_t year;                // the year of the first decision
    uint8_t kind, a, b, pad;
} be_echo_t;
// a battle shown on the map: an army marches from one city to another
#define BE_BATTLES 3
typedef struct { uint8_t from, to, att, months; } be_battle_t;
typedef struct {
    be_echo_t echo[BE_ECHOES];
    be_battle_t battle[BE_BATTLES];
    uint8_t burn[BE_CITIES];      // months a city keeps burning after a battle
    uint8_t ended;                // 1 = the colony goal was just reached (ending screen), 2 = seen
    uint8_t recorded;             // this run is in the best-runs list
    uint8_t attacks;              // our offensives this war (each one is harder)
    uint8_t reserve[13];
} be_ext_t;

// yearly history for the charts; when it is full every second sample goes and the step doubles
#define BE_HIST 100
typedef enum { BE_H_PEOPLE = 0, BE_H_ARMY, BE_H_SCIENCE, BE_H_CITIES, BE_H_COUNT } be_hist_t;
typedef struct {
    uint8_t hist_n, hist_step;            // samples kept, years between them
    uint16_t hist_year0;
    uint16_t hist[BE_NATIONS][BE_H_COUNT][BE_HIST];
} be_ext3_t;

// Great works: each can stand only once in the world. Whoever holds the city holds its gift.
typedef enum {
    BE_W_LIBRARY = 0, BE_W_HARBOUR, BE_W_GARDENS, BE_W_FORTRESS, BE_W_CATHEDRAL, BE_W_SKYPORT, BE_W_ASSEMBLY, BE_W_ARK,
    BE_W_COUNT
} be_wonder_t;
#define BE_WORK_MONTHS 30
#define BE_TALES 5                // tales per era; a world tells four of them
#define BE_TALES_PER_WORLD 4
#define BE_CHAPTERS 6             // of the main story
// added in save v6; a v4 or v5 save loads with this zeroed
typedef struct {
    uint8_t wonder_city[BE_W_COUNT];      // city index + 1 where it stands, or 0
    uint16_t wonder_year[BE_W_COUNT];
    uint8_t work[BE_NATIONS];             // great work under construction + 1, or 0
    uint8_t work_city[BE_NATIONS];        // where
    uint8_t work_done[BE_NATIONS];        // months of work finished, of BE_WORK_MONTHS
    uint8_t research_goal;                // science the player aims for + 1, or 0 for the road to Mars
    uint8_t won;                          // bit n: ending n + 1 of be_end_t was reached
    uint8_t ending;                       // be_end_t shown while ext.ended == 1
    uint8_t tale_order;                   // saves before v8: the world's two tales, 2 bits each
    uint8_t tale_n;                       // tales finished
    uint8_t tale_step;                    // chapters played of the current tale (0..3)
    uint8_t tale_flags;                   // bit 0: first choice, bit 1: second choice (1 = first option)
    uint8_t tale_city;                    // the city the tale happens in
    uint16_t tale_due;                    // g->months when the next chapter may come
    uint32_t run_score;                   // score saved in the best-runs list for this run, 0 = none
    uint8_t reserve[12];
} be_ext2_t;

// Ages: for some years the whole world changes.
typedef enum { BE_AGE_NONE = 0, BE_AGE_WINTER, BE_AGE_FEVER, BE_AGE_GOLDEN, BE_AGE_TRADE, BE_AGE_DRUMS, BE_AGE_SEAS, BE_AGE_COUNT } be_age_kind_t;
// The ways a story can end well. ext2.won has bit n - 1 for ending n.
typedef enum {
    BE_END_NONE = 0, BE_END_COLONY, BE_END_CONQUEST, BE_END_UNION, BE_END_WONDERS, BE_END_MERCHANT, BE_END_CROWNS, BE_END_STARS, BE_END_REPUBLIC,
    BE_END_COUNT
} be_end_t;
#define BE_UNION_YEARS 10
#define BE_CROWN_YEARS 5
#define BE_WONDERS_WIN 5
#define BE_TRADE_WIN 20000
#define BE_SHIP_PARTS 5
typedef enum { BE_CD_ASK = 0, BE_CD_OFFER, BE_CD_TREATY, BE_CD_THREAT, BE_CD_COUNT } be_cd_t;
// added in save v8; an older save loads with this zeroed, then world_more() fills in what may not be 0
typedef struct {
    uint8_t age, age_last;                // be_age_kind_t now, and the one before
    uint16_t age_left;                    // months
    uint16_t age_due;                     // g->months when the next one may begin
    uint8_t age_n;                        // ages seen
    int8_t sea;                           // the sea stands this much higher than when the world began
    uint8_t vassal, wed;                  // bit n: nation n obeys us; is bound to us by marriage
    uint8_t cd[BE_NATIONS][BE_CD_COUNT];  // months until they listen again
    uint16_t debt[BE_NATIONS];            // gold we owe them
    uint16_t debt_due[BE_NATIONS];        // g->months when they want it back
    uint32_t trade;                       // gold earned from trade with rivals
    uint8_t union_years, crown_years;     // years in a row that every rival is our ally, or obeys us
    uint8_t ship;                         // parts of the star ship finished; BE_SHIP_PARTS = it has left
    uint8_t anger;                        // months of deep unhappiness in the realm
    uint8_t rec_won;                      // ext2.won when this run went into the best-runs list
    uint8_t lost_to;                      // nation that took our last city + 1
    uint8_t tales[BE_TALES_PER_WORLD];    // tale numbers in the order they are told
    uint16_t exile;                       // months without a city on Earth
    uint16_t republic_due;                // no new vote before this month
    uint8_t reserve[32];
} be_ext4_t;

typedef struct {
    uint32_t magic;
    uint16_t version;
    uint16_t size;
    uint32_t rng;
    uint32_t months;              // months elapsed since start
    uint16_t year;
    uint8_t month;                // 0..11
    uint8_t era;                  // be_era_t
    uint8_t map_kind;             // be_map_kind_t
    uint8_t rival_kind;           // be_rival_kind_t
    uint8_t plot_step;            // story chapters played (0..BE_CHAPTERS)
    uint8_t plot_flags;           // story choices, bit per chapter (1 = first option)
    uint8_t pad0;
    uint32_t map_seed;

    be_nation_t nation[BE_NATIONS];
    be_city_t city[BE_CITIES];
    be_family_t fam[BE_FAMILIES];
    be_citizen_t cit[BE_CITIZENS];
    be_mission_t mis[BE_MISSIONS];

    // player progress
    uint32_t techs;               // bitmask
    int8_t research;              // tech being researched, -1 none
    uint8_t famine_cd;            // months until the next famine warning
    uint16_t laws;                // bitmask
    uint8_t rockets;              // ready rockets
    uint8_t rocket_build;         // months left on rocket under construction, 0 none
    uint8_t moon_city, mars_city; // city index + 1, or 0
    uint8_t achievements;         // bitmask, see BE_ACH_* (space milestones)
    uint8_t game_over;
    uint32_t ach;                 // achievements earned, see be_ach_name
    uint8_t ach_new;              // last achievement earned + 1, the app shows it and clears it
    uint8_t celebrate;            // months of fireworks left
    uint8_t launch_fx;            // months of launch smoke left
    uint8_t pad3;
    uint16_t launches, failures;
    uint32_t born, died;

    // pending decision (sim pauses until answered)
    uint8_t decision;             // be_decision_t
    uint8_t d_a, d_b;
    uint8_t pad2;

    uint8_t log_head, log_count;
    uint16_t log_total;
    be_log_t log[BE_LOG];
    be_ext_t ext;                 // added in save v5; a v4 save loads with this zeroed
    be_ext2_t ext2;               // added in save v6
    be_ext3_t ext3;               // added in save v7 (Sticky): history for the charts
    be_ext4_t ext4;               // added in save v8: ages, deals with rivals, more endings
    uint32_t checksum;
} be_game_t;

#define BE_ACH_SATELLITE  0x01
#define BE_ACH_MOON       0x02
#define BE_ACH_MARS       0x04
#define BE_ACH_INDEPENDENT 0x08
#define BE_ACH_FIRST_MARS 0x10
#define BE_ACH_ALL_TECH   0x20

#define BE_ROCKET_GOLD  150
#define BE_ROCKET_METAL 60

// ---------- core ----------
void be_init(be_game_t *g, uint32_t seed);   // Space Age, continents, mixed rivals
void be_init_world(be_game_t *g, uint32_t seed, int era, int map_kind, int rival_kind);

// ---------- worlds: eras, maps, rivals (be_era.c) ----------
typedef enum { BE_ERA_SPACE = 0, BE_ERA_DRAGONS, BE_ERA_SAIL, BE_ERA_FALL, BE_ERA_COUNT } be_era_t;
typedef enum { BE_MAPK_CONTINENTS = 0, BE_MAPK_ISLANDS, BE_MAPK_PANGAEA, BE_MAPK_FROZEN, BE_MAPK_COUNT } be_map_kind_t;
typedef enum { BE_RIV_MIXED = 0, BE_RIV_WARLORDS, BE_RIV_MERCHANTS, BE_RIV_SCHOLARS, BE_RIV_COUNT } be_rival_kind_t;
const char *be_era_name(int era);
const char *be_era_desc(int era);
const char *be_map_kind_name(int k);
const char *be_map_kind_desc(int k);
const char *be_rival_kind_name(int k);
const char *be_rival_kind_desc(int k);
int be_era_start_year(int era);
// rewrite a text for the era in place: rocket -> dragon, Mars -> Skyhold, ...
void be_era_text(int era, char *s, size_t n);
// story chapters and era raids
typedef struct { int16_t gold, sci, food, metal; int8_t army, mood, prestige, rel; } be_fx_t;   // army in %, mood of the tale's city, rel with every rival
typedef struct { const char *text; const char *opt[2]; be_fx_t fx[2]; } be_tale_ch_t;     // text has one %s: the city
// chapter 2 depends on the first choice; chapter 3 on both: ch3[(first ? 0 : 2) + (second ? 0 : 1)]
typedef struct { const char *title; be_tale_ch_t ch1, ch2[2], ch3[4]; } be_tale_t;
const char *be_plot_text(int era, int chapter, int flags);
const char *be_plot_option(int era, int chapter, int flags, int opt);
const be_tale_ch_t *be_plot_end(int era, int chapter, int flags);    // chapters 5 and 6 (4, 5)
const char *be_raid_text(int era);
const char *be_raid_option(int era, int opt);
const char *be_leader_title(int era, int trait);
void be_step(be_game_t *g);                       // one month (no-op while a decision is pending)
size_t be_save(const be_game_t *g, uint8_t *buf, size_t cap);
bool be_load(be_game_t *g, const uint8_t *buf, size_t n);

// ---------- static data ----------
const char *be_building_name(int b);
const char *be_tech_name(int t);
const char *be_tech_desc(int t);
int be_tech_cost(int t);
bool be_tech_available(const be_game_t *g, int t);
const char *be_law_name(int l);
const char *be_law_desc(int l);
const char *be_role_name(int r);
const char *be_mission_name(int m);
const char *be_title_name(int t);
const char *be_site_name(int s);
const char *be_trait_name(const be_citizen_t *c, int idx);
const char *be_activity(const be_game_t *g, int cit);
const char *be_month_name(int m);
const char *be_decision_text(const be_game_t *g, char *buf, size_t n);
const char *be_decision_option(const be_game_t *g, int opt);

// ---------- queries ----------
typedef enum { BE_TER_SEA = 0, BE_TER_COAST, BE_TER_PLAIN, BE_TER_FOREST, BE_TER_HILL, BE_TER_DESERT, BE_TER_SNOW } be_terrain_t;
int be_terrain(const be_game_t *g, int x, int y);
const char *be_terrain_name(int t);
int be_city_families(const be_game_t *g, int city);
int be_city_citizens(const be_game_t *g, int city);
static inline bool be_has_tech(const be_game_t *g, int t) { return (g->techs >> t) & 1u; }
static inline bool be_has_law(const be_game_t *g, int l) { return (g->laws >> l) & 1u; }
int be_law_count(const be_game_t *g);
int32_t be_nation_pop(const be_game_t *g, int n);
int be_nation_cities(const be_game_t *g, int n);
int be_research_progress_pct(const be_game_t *g);
bool be_building_allowed(const be_game_t *g, int city, int b);
void be_building_cost(const be_game_t *g, int city, int b, int32_t *gold, int32_t *metal);
bool be_mars_window(const be_game_t *g);
int be_months_to_mars_window(const be_game_t *g);
int be_mission_chance(const be_game_t *g, int kind);
bool be_mission_allowed(const be_game_t *g, int kind, const char **why);
int be_score(const be_game_t *g);
// final score of a run: be_score plus a bonus for winning early; also used for the best-runs list
int be_final_score(const be_game_t *g);
void be_city_flows(const be_game_t *g, int c, int32_t *food, int32_t *gold, int32_t *sci, int32_t *metal);
int be_colony_months_of_o2(const be_game_t *g, int c);
int be_military_strength(const be_game_t *g, int n);
int be_army_cap(const be_game_t *g, int n);
const char *be_advice(const be_game_t *g, bool *urgent);

// ---------- player actions (return true on success; *msg gets a short result) ----------
bool be_act_build(be_game_t *g, int city, int b, const char **msg);
bool be_act_research(be_game_t *g, int tech, const char **msg);
bool be_act_toggle_law(be_game_t *g, int law, const char **msg);
bool be_act_build_rocket(be_game_t *g, const char **msg);
bool be_act_launch(be_game_t *g, int kind, const char **msg);
bool be_act_recruit(be_game_t *g, const char **msg);
bool be_act_attack(be_game_t *g, int city, const char **msg);
bool be_act_diplo(be_game_t *g, int nation, int what, const char **msg); // 0 gift 1 pact 2 alliance 3 war 4 peace
bool be_act_care(be_game_t *g, int cit, int what, const char **msg);    // 0 feed 1 heal 2 cheer 3 train 4 follow
bool be_act_appoint(be_game_t *g, int cit, int title, const char **msg);
bool be_act_decide(be_game_t *g, int option, const char **msg);

// ---------- simple play (v0.3) ----------
const char *be_focus_name(int f);
const char *be_focus_desc(int f);
bool be_act_focus(be_game_t *g, int city, const char **msg);           // cycle a city's focus
// current goal on the road to Mars; *pct 0..100, returns stage 0..5 (5 = won)
int be_goal(const be_game_t *g, char *buf, size_t n, int *pct);
// the one space button: what it does now, and whether it can be pressed
bool be_space_next(const be_game_t *g, char *label, size_t ln, char *hint, size_t hn);
bool be_act_space(be_game_t *g, const char **msg);
bool be_act_help(be_game_t *g, int cit, const char **msg);              // food + doctor for one person
int be_title_for(const be_game_t *g, int cit);                          // the title that suits them, 0 none

#define BE_CF_MARRIED  0x01
#define BE_CF_SCHOOLED 0x02
#define BE_CF_SETTLER  0x04       // came from Earth to a colony
#define BE_CF_SPACEBORN 0x08      // born on a colony

// ---------- colonies ----------
// a colony's priority lives in city.focus (colonies don't use the Earth focus)
typedef enum { BE_CP_AIR = 0, BE_CP_FOOD, BE_CP_GROWTH, BE_CP_WORK, BE_CP_COUNT } be_colony_prio_t;
typedef enum { BE_C_PRIORITY = 0, BE_C_SUPPLY, BE_C_RUSH, BE_C_SETTLERS, BE_C_SHIP, BE_C_EVACUATE, BE_C_COUNT } be_colony_act_t;
const char *be_colony_prio_name(const be_game_t *g, int ci);
const char *be_colony_prio_desc(const be_game_t *g, int ci);
int be_colony_next_build(const be_game_t *g, int ci);                 // what the colony builds next, or -1
void be_colony_cost(const be_game_t *g, int ci, int what, int32_t *gold, int32_t *fuel);
bool be_colony_can(const be_game_t *g, int ci, int what, const char **why);
bool be_act_colony(be_game_t *g, int ci, int what, const char **msg);
const char *be_colony_job(int role);                                  // a settler's job in the domes
int be_settlers(const be_game_t *g, int ci, int *from_earth, int *born_here); // tracked people there

// ---------- invading and personal decisions ----------
// our chance to take city ci with half the army: about 0..100 (50 = even fight)
int be_attack_odds(const be_game_t *g, int ci);
int32_t be_city_garrison(const be_game_t *g, int ci);
int32_t be_attack_cost(const be_game_t *g);              // gold for supplies, paid per offensive
int32_t be_recruit_gold(const be_game_t *g);

// ---------- great works, science goal, buildings ----------
const char *be_wonder_name(int era, int w);
const char *be_wonder_desc(int w);
int be_wonder_tech(int w);                                              // the science it needs
void be_wonder_cost(const be_game_t *g, int w, int32_t *gold, int32_t *metal);   // the whole work
bool be_has_wonder(const be_game_t *g, int nation, int w);
int be_city_wonder(const be_game_t *g, int city);                       // what stands there, or -1
int be_wonder_owner(const be_game_t *g, int w);                         // nation, or -1
bool be_wonder_can(const be_game_t *g, int city, int w, const char **why);
bool be_act_wonder(be_game_t *g, int city, int w, const char **msg);    // start it
bool be_act_rush_wonder(be_game_t *g, const char **msg);                // gold for 5 months of work
int32_t be_rush_cost(const be_game_t *g);
bool be_act_goal(be_game_t *g, int tech, const char **msg);             // study the road to this science
int be_goal_steps(const be_game_t *g, int tech);                        // sciences still to learn, itself included
const char *be_building_desc(int b);
int be_rivals_alive(const be_game_t *g);
// tales: the current one, its title, and text of a chapter (city name filled in)
const be_tale_t *be_tale(int era, int tale);
const char *be_tale_title(int era, int tale);
int be_tale_current(const be_game_t *g);                                // tale number, or -1 when all are told
typedef enum { BE_P_RETRAIN = 0, BE_P_ACADEMY, BE_P_WEDDING, BE_P_EMIGRATE, BE_P_REWARD, BE_P_COUNT } be_person_act_t;
int be_retrain_role(const be_game_t *g, int cit);                       // the job their city needs, or -1
int be_person_colony(const be_game_t *g, int cit);                      // colony they could move to, or -1
bool be_person_can(const be_game_t *g, int cit, int what, const char **why);
bool be_act_person(be_game_t *g, int cit, int what, const char **msg);

// ---------- rivals: what one can ask, offer, sign or threaten (be_rival.c) ----------
typedef enum {
    BE_X_GOLD = 0, BE_X_FOOD, BE_X_LOAN, BE_X_TEACHER,
    BE_X_GIFT, BE_X_SELL, BE_X_SHARE, BE_X_WED,
    BE_X_PACT, BE_X_ALLY, BE_X_EXPEDITION, BE_X_JOIN, BE_X_MEDIATE,
    BE_X_PEACE, BE_X_WAR, BE_X_DEMAND, BE_X_SPY, BE_X_VASSAL,
    BE_X_DEALS
} be_deal_t;
typedef enum { BE_G_ASK = 0, BE_G_OFFER, BE_G_TREATY, BE_G_THREAT, BE_G_COUNT } be_deal_group_t;
int be_deal_group(int deal);
typedef struct {
    char name[40];               // what the button says
    char value[20];              // price or gain, may be empty
    char hint[96];               // what it does, or why it can't be done
    bool can;                    // false: they say no
    bool here;                   // false: makes no sense now, leave it out
    bool drastic;                // ask twice
} be_deal_info_t;
void be_deal_info(const be_game_t *g, int nation, int deal, be_deal_info_t *out);
bool be_act_deal(be_game_t *g, int nation, int deal, const char **msg);
static inline bool be_is_vassal(const be_game_t *g, int n) { return (g->ext4.vassal >> n) & 1u; }
static inline bool be_is_wed(const be_game_t *g, int n) { return (g->ext4.wed >> n) & 1u; }

// ---------- ages and endings (be_age.c) ----------
const char *be_age_name(int era, int age);
const char *be_age_desc(int age);                    // what it does, short
const char *be_end_name(int era, int end);           // "The Great Union"
const char *be_end_how(int end);                     // what it takes, short
const char *be_end_text(const be_game_t *g, int end, char *buf, size_t n);     // two or three sentences for the ending screen
bool be_end_done(const be_game_t *g, int end);
int be_end_progress(const be_game_t *g, int end, char *buf, size_t n);         // 0..100, and "3 of 5"
bool be_ship_can(const be_game_t *g, const char **why);
void be_ship_cost(int32_t *gold, int32_t *metal, int32_t *fuel, int32_t *sci);
bool be_act_ship(be_game_t *g, const char **msg);    // builds the next part; the last one sends it off

// value of nation n in sample i of the history
int32_t be_hist(const be_game_t *g, int nation, int what, int i);

// ---------- achievements ----------
#define BE_ACH_COUNT 32
const char *be_ach_name(int i);
const char *be_ach_desc(int i);
static inline bool be_has_ach(const be_game_t *g, int i) { return (g->ach >> i) & 1u; }
int be_ach_total(const be_game_t *g);

// ---------- log ----------
void be_log(be_game_t *g, int kind, const char *fmt, ...);
const be_log_t *be_log_get(const be_game_t *g, int i);   // 0 = newest

#ifdef __cplusplus
}
#endif
