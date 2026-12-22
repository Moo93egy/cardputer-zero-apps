// Beyond Earth - eras, map kinds and rival styles: names, the words each era uses, and its story.
// The simulation is the same in every era; an era renames things (a rocket becomes a dragon or a ship)
// and brings its own raid and its own four-chapter story.
#include "be_sim.h"
#include <string.h>
#include <ctype.h>

static const char *const k_era[BE_ERA_COUNT] = { "Space Age", "Age of Dragons", "Age of Sail", "After the Fall" };
static const char *const k_era_desc[BE_ERA_COUNT] = {
    "Rockets, the Moon and a living base on Mars",
    "Magic, not machines. Tame dragons, reach the Sky Isles",
    "Tall ships, far islands and pirates. Found a new world",
    "Rebuild from ruins and reclaim the lost stars",
};
static const char *const k_map[BE_MAPK_COUNT] = { "Continents", "Archipelago", "Pangaea", "Frozen" };
static const char *const k_map_desc[BE_MAPK_COUNT] = {
    "A few large lands and open seas",
    "Many small islands, cities spread thin",
    "One great land: borders touch, wars come fast",
    "An ice age: wide polar caps, less food",
};
static const char *const k_riv[BE_RIV_COUNT] = { "Mixed", "Warlords", "Merchants", "Scholars" };
static const char *const k_riv_desc[BE_RIV_COUNT] = {
    "A bit of everything",
    "Every rival is hungry for land",
    "Rivals trade and rarely fight",
    "Rivals race you for knowledge",
};

const char *be_era_name(int e) { return (e >= 0 && e < BE_ERA_COUNT) ? k_era[e] : "?"; }
const char *be_era_desc(int e) { return (e >= 0 && e < BE_ERA_COUNT) ? k_era_desc[e] : ""; }
const char *be_map_kind_name(int k) { return (k >= 0 && k < BE_MAPK_COUNT) ? k_map[k] : "?"; }
const char *be_map_kind_desc(int k) { return (k >= 0 && k < BE_MAPK_COUNT) ? k_map_desc[k] : ""; }
const char *be_rival_kind_name(int k) { return (k >= 0 && k < BE_RIV_COUNT) ? k_riv[k] : "?"; }
const char *be_rival_kind_desc(int k) { return (k >= 0 && k < BE_RIV_COUNT) ? k_riv_desc[k] : ""; }
int be_era_start_year(int e)
{
    static const int y[BE_ERA_COUNT] = { 2030, 830, 1620, 2240 };
    return (e >= 0 && e < BE_ERA_COUNT) ? y[e] : 2030;
}

/* ------------------------------------------------------------------ */
/* words                                                               */
/* ------------------------------------------------------------------ */
typedef struct { const char *from, *to; } word_t;

static const word_t k_dragons[] = {
    { "Space Elevator", "Sky Bridge" }, { "Asteroid Mining", "Star-iron" }, { "Orbital Station", "Eyrie Tower" },
    { "Life Support", "Sky Charms" }, { "Lunar Mining", "Cloud Mining" }, { "Nuclear Drive", "Wyrm Speed" },
    { "Mars Habitat", "Isle Halls" }, { "Hydroponics", "Sky Gardens" }, { "Terraforming", "Isle Blessing" },
    { "Fusion Power", "Dragonfire" }, { "Computing", "Runecraft" }, { "Electricity", "Runes" },
    { "Rocketry", "Dragon Taming" }, { "Robotics", "Golems" }, { "Genetics", "Herbalism" },
    { "Medicine", "Healing" }, { "Metallurgy", "Smithing" }, { "Education", "Scribes" }, { "Banking", "Guilds" },
    { "Tactics", "Chivalry" }, { "Space Act", "Sky Decree" }, { "Science Mandate", "Mage Decree" },
    { "Oxygen plant", "Wind shrine" }, { "Ice drill", "Cloud well" }, { "Solar array", "Sun crystal" },
    { "Greenhouse", "Sky garden" }, { "Habitat", "Sky hall" }, { "Refinery", "Alchemy lab" }, { "Lab", "Mage tower" },
    { "Labs", "Mage towers" }, { "labs", "mage towers" }, { "Theatre", "Bard hall" }, { "Hospital", "Healer hall" },
    { "Astronaut", "Dragon rider" }, { "astronaut", "dragon rider" }, { "Astronauts", "Dragon riders" },
    { "Scholar", "Mage" }, { "scholar", "mage" }, { "Scientist", "Mage" },
    { "Flight Commander", "Rider Captain" }, { "Chief Scientist", "Archmage" }, { "Commander", "Captain" },
    { "Martian", "Isle-born" }, { "Mars", "Skyhold" }, { "Moon", "Cloudreach" }, { "Earth", "the lowlands" },
    { "Satellite", "Scout dragon" }, { "satellite", "scout dragon" }, { "satellites", "scout dragons" },
    { "Rocket", "Dragon" }, { "rocket", "dragon" }, { "Rockets", "Dragons" }, { "rockets", "dragons" },
    { "Launch", "Fly" }, { "launch", "fly" }, { "Launches", "Flights" }, { "launches", "flights" },
    { "launch window", "flight window" }, { "Launch window", "Flight window" }, { "launch success", "flight success" },
    { "fuel", "mana" }, { "Fuel", "Mana" }, { "science", "lore" }, { "Science", "Lore" }, { "Sciences", "Lores" },
    { "Oxygen", "Wards" }, { "oxygen", "wards" }, { "Air", "Wards" }, { "air", "wards" },
    { "space", "the sky" }, { "Space", "Sky" }, { "Crewed", "Rider" }, { "crewed", "rider" }, { "crew", "riders" },
    { "crews", "riders" }, { "stars", "skies" }, { "orbit", "the clouds" }, { "colony", "sky town" },
    { "Colony", "Sky town" }, { "colonies", "sky towns" }, { "Colonies", "Sky towns" }, { "Power", "Light" },
    { "machines", "charms" }, { "flying machines", "kites and charms" }, { "Engineer", "Warden" }, { "Pilot", "Rider" },
    { "observatory", "star tower" }, { "hull", "ward" },
};
static const word_t k_sail[] = {
    { "Space Elevator", "Great Harbour" }, { "Asteroid Mining", "Whaling" }, { "Orbital Station", "Lighthouses" },
    { "Life Support", "Provisions" }, { "Lunar Mining", "Island Mines" }, { "Nuclear Drive", "Clipper Hulls" },
    { "Mars Habitat", "Royal Charter" }, { "Hydroponics", "Plantations" }, { "Terraforming", "Taming the Wild" },
    { "Fusion Power", "Steam Power" }, { "Computing", "Astronomy" }, { "Electricity", "Printing" },
    { "Rocketry", "Navigation" }, { "Robotics", "Clockwork" }, { "Genetics", "Botany" },
    { "Space Act", "Sea Charter" },
    { "Oxygen plant", "Stockade" }, { "Ice drill", "Well" }, { "Solar array", "Windmill" }, { "Greenhouse", "Plantation" },
    { "Habitat", "Lodge" }, { "Refinery", "Tar works" }, { "Lab", "Observatory" }, { "Labs", "Observatories" },
    { "labs", "observatories" },
    { "Astronaut", "Sailor" }, { "astronaut", "sailor" }, { "Astronauts", "Sailors" },
    { "Flight Commander", "Admiral" }, { "Chief Scientist", "Royal Astronomer" }, { "Commander", "Admiral" },
    { "Martian", "Farshore-born" }, { "Mars", "Farshore" }, { "Moon", "the Near Isles" }, { "Earth", "home" },
    { "Satellite", "Scout ship" }, { "satellite", "scout ship" }, { "satellites", "scout ships" },
    { "Rocket", "Ship" }, { "rocket", "ship" }, { "Rockets", "Ships" }, { "rockets", "ships" },
    { "Launch", "Sail" }, { "launch", "sail" }, { "Launches", "Voyages" }, { "launches", "voyages" },
    { "launch window", "sailing season" }, { "Launch window", "Sailing season" }, { "launch success", "voyage success" },
    { "fuel", "timber" }, { "Fuel", "Timber" }, { "science", "learning" }, { "Science", "Learning" },
    { "Oxygen", "Shelter" }, { "oxygen", "shelter" }, { "Air", "Shelter" }, { "air", "shelter" },
    { "space", "the sea" }, { "Space", "Sea" }, { "Crewed", "Manned" }, { "crew", "sailors" }, { "crews", "sailors" },
    { "stars", "horizon" }, { "orbit", "the far sea" }, { "Power", "Wind" }, { "Engineer", "Carpenter" },
    { "Pilot", "Helmsman" }, { "flying machines", "model ships" }, { "hull", "stockade" },
};
static const word_t k_fall[] = {
    { "Rocketry", "Old Rockets" }, { "Electricity", "Power Grid" }, { "Computing", "Old Computers" },
    { "Lab", "Archive" }, { "Labs", "Archives" }, { "labs", "archives" },
    { "Moon", "Moonfall" }, { "Earth", "the Wastes" }, { "stars", "lost stars" },
    { "Scholar", "Scavenger" }, { "scholar", "scavenger" },
};

static const word_t *words(int era, int *n)
{
    switch (era) {
    case BE_ERA_DRAGONS: *n = (int)(sizeof(k_dragons) / sizeof(k_dragons[0])); return k_dragons;
    case BE_ERA_SAIL: *n = (int)(sizeof(k_sail) / sizeof(k_sail[0])); return k_sail;
    case BE_ERA_FALL: *n = (int)(sizeof(k_fall) / sizeof(k_fall[0])); return k_fall;
    default: *n = 0; return NULL;
    }
}

static bool wordch(char c) { return isalnum((unsigned char)c) || c == '-'; }

void be_era_text(int era, char *s, size_t n)
{
    int nw;
    const word_t *w = words(era, &nw);
    if (!w || !s || !s[0] || n < 2) return;
    char out[256];
    size_t cap = n < sizeof(out) ? n : sizeof(out), o = 0;
    bool changed = false;
    for (size_t i = 0; s[i] && o + 1 < cap;) {
        int best = -1;
        size_t bl = 0;
        if (i == 0 || !wordch(s[i - 1])) {
            for (int k = 0; k < nw; k++) {
                size_t l = strlen(w[k].from);
                if (l > bl && w[k].from[0] == s[i] && !strncmp(s + i, w[k].from, l) && !wordch(s[i + l])) { best = k; bl = l; }
            }
        }
        if (best >= 0) {
            for (const char *t = w[best].to; *t && o + 1 < cap; t++) out[o++] = *t;
            i += bl;
            changed = true;
        } else {
            out[o++] = s[i++];
        }
    }
    if (!changed) return;
    out[o] = 0;
    memcpy(s, out, o + 1);
}

/* ------------------------------------------------------------------ */
/* raids                                                               */
/* ------------------------------------------------------------------ */
const char *be_raid_text(int era)
{
    switch (era) {
    case BE_ERA_DRAGONS: return "A wild dragon circles %s, burning barns. The people scream for help.";
    case BE_ERA_SAIL: return "Pirate sails off %s! They demand gold or they burn the docks.";
    case BE_ERA_FALL: return "Scouts found sealed ruins near %s. Old treasures, or old dangers?";
    default: return "A solar storm hits %s. Power grids flicker and sparks fly.";
    }
}

const char *be_raid_option(int era, int opt)
{
    static const char *const o[BE_ERA_COUNT][2] = {
        { "Shield the grid (-60 gold)", "Ride it out" },
        { "Fight it (army)", "Offer gold (-80 gold)" },
        { "Fight them (army)", "Pay them (-80 gold)" },
        { "Explore them", "Seal them" },
    };
    return o[(era >= 0 && era < BE_ERA_COUNT) ? era : 0][opt ? 1 : 0];
}

/* ------------------------------------------------------------------ */
/* story: four chapters per era. Chapter 1's choice (flag bit 0) shapes  */
/* how chapters 3 and 4 play out.                                      */
/* ------------------------------------------------------------------ */
typedef struct { const char *text, *a, *b; } chap_t;
// [era][chapter][variant]: variant 0 if chapter 1 was answered with the first option, else 1
static const chap_t k_plot[BE_ERA_COUNT][4][2] = {
    { // space
      { { "A young engineer named Lio claims her grandmother built the first engines. She asks to join us.", "Welcome her (-50 gold)", "Send her away" }, {0} },
      { { "Old radio telescopes pick up a strange repeating signal from deep space.", "Study it (-80 gold)", "Keep it secret" }, {0} },
      { { "Lio warns you: a general is selling rocket plans to a rival.", "Arrest him", "Trust the general" },
        { "Rumours say a general is selling rocket plans to a rival.", "Arrest him", "Trust the general" } },
      { { "Lio returns with an engine of her own design. It could change everything.", "Use it", "Museum piece" },
        { "Lio now builds rockets for a rival nation, and they are racing ahead.", "Hire her back (-150 gold)", "Race them" } },
    },
    { // dragons
      { { "A girl named Ysra says she can speak with dragons. The elders fear her.", "Protect her (-50 gold)", "Banish her" }, {0} },
      { { "A prophecy is carved into a fallen star: the sky will open for the worthy.", "Build a shrine (-80 gold)", "Ignore it" }, {0} },
      { { "Ysra hears dragons whisper: a knight plots to betray you.", "Seize the knight", "Trust the knight" },
        { "Whispers at court: a knight plots to betray you.", "Seize the knight", "Trust the knight" } },
      { { "Ysra returns riding the Elder Dragon. It offers to carry our people.", "Accept its gift", "Refuse politely" },
        { "Ysra returns riding the Elder Dragon, leading a rival's army.", "Pay her off (-150 gold)", "Stand and fight" } },
    },
    { // sail
      { { "A castaway called Tomas swears he has seen a golden coast beyond the storms.", "Hire him (-50 gold)", "Laugh him off" }, {0} },
      { { "A sea chart drawn on whale skin washes up on the beach.", "Buy it (-80 gold)", "Burn it" }, {0} },
      { { "Tomas warns you: an admiral is selling our maps to a rival.", "Arrest him", "Trust the admiral" },
        { "Rumours say an admiral is selling our maps to a rival.", "Arrest him", "Trust the admiral" } },
      { { "Tomas returns with a fleet of grateful islanders who want to sail with us.", "Welcome them", "Send them home" },
        { "Tomas now captains pirate ships, raiding our coasts.", "Buy peace (-150 gold)", "Hunt him down" } },
    },
    { // fall
      { { "A wanderer named Ada carries a working old-world tablet. She asks for shelter.", "Shelter her (-50 gold)", "Turn her away" }, {0} },
      { { "A buried vault hums under the ruins. Its door has a keypad.", "Open it (-80 gold)", "Leave it buried" }, {0} },
      { { "Ada's tablet shows a commander trading salvage to a rival.", "Arrest him", "Trust the commander" },
        { "Rumours say a commander is trading salvage to a rival.", "Arrest him", "Trust the commander" } },
      { { "Ada decodes the vault: plans for the old rockets. The stars are in reach again.", "Use the plans", "Destroy them" },
        { "Ada sold the vault codes to a rival. Their machines wake up.", "Buy them back (-150 gold)", "Raid their vault" } },
    },
};

static const chap_t *chap(int era, int c, int flags)
{
    if (era < 0 || era >= BE_ERA_COUNT) era = 0;
    if (c < 0 || c > 3) c = 0;
    int v = (c >= 2 && !(flags & 1)) ? 1 : 0;
    return &k_plot[era][c][v];
}
const char *be_plot_text(int era, int c, int flags) { return chap(era, c, flags)->text; }
const char *be_plot_option(int era, int c, int flags, int opt) { const chap_t *p = chap(era, c, flags); return opt ? p->b : p->a; }

const char *be_leader_title(int era, int trait)
{
    static const char *const t[BE_ERA_COUNT][3] = {
        { "Marshal", "Chancellor", "Director" },
        { "Warlord", "Queen", "Archmage" },
        { "Admiral", "Doge", "Sage" },
        { "Warboss", "Trader", "Keeper" },
    };
    return t[(era >= 0 && era < BE_ERA_COUNT) ? era : 0][trait % 3];
}

/* ------------------------------------------------------------------ */
/* great works                                                         */
/* ------------------------------------------------------------------ */
const char *be_wonder_name(int era, int w)
{
    static const char *const n[BE_ERA_COUNT][BE_W_COUNT] = {
        { "World Library", "Trade Tower", "Sky Gardens", "Iron Dome", "Hall of Joy", "Great Spaceport", "House of Nations", "Star Ark" },
        { "Tower of Lore", "Golden Bazaar", "Elven Gardens", "Dragon Wall", "Moonlight Temple", "Great Aerie", "Round Table", "Cloud Ark" },
        { "Grand Library", "Great Harbour", "Botanic Gardens", "Sea Fortress", "Cathedral", "Royal Shipyard", "Congress Hall", "Treasure Fleet" },
        { "Vault of Books", "Free Market", "Green Dome", "Steel Wall", "Hall of Songs", "Launch Tower", "Council Fire", "Seed Vault" },
    };
    return w >= 0 && w < BE_W_COUNT ? n[era & 3][w] : "?";
}
