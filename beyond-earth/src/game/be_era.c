// Beyond Earth - eras, map kinds and rival styles: names, the words each era uses, and its story.
// The simulation is the same in every era; an era renames things (a rocket becomes a dragon or a ship)
// and brings its own raid and its own story.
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
    { "Botanist", "Herbalist" }, { "Ice miner", "Cloud miner" }, { "Researcher", "Lorekeeper" }, { "Supplier", "Porter" },
    { "Flight Commander", "Rider Captain" }, { "Chief Scientist", "Archmage" }, { "Commander", "Captain" },
    { "Martian", "Isle-born" }, { "Mars", "Skyhold" }, { "Moon", "Cloudreach" }, { "the Moon", "Cloudreach" }, { "Earth", "the lowlands" },
    { "Satellite", "Scout dragon" }, { "satellite", "scout dragon" }, { "satellites", "scout dragons" },
    { "Rocket", "Dragon" }, { "rocket", "dragon" }, { "Rockets", "Dragons" }, { "rockets", "dragons" },
    { "Launch", "Fly" }, { "launch", "fly" }, { "Launches", "Flights" }, { "launches", "flights" },
    { "launch window", "flight window" }, { "Launch window", "Flight window" }, { "launch success", "flight success" },
    { "fuel", "mana" }, { "Fuel", "Mana" }, { "science", "lore" }, { "Science", "Lore" }, { "Sciences", "Lores" },
    { "Oxygen", "Wards" }, { "oxygen", "wards" }, { "Air", "Wards" }, { "air", "wards" },
    { "space", "the sky" }, { "Space", "Sky" }, { "Crewed", "Rider" }, { "crewed", "rider" }, { "crew", "riders" }, { "a crew", "riders" },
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
    { "Martian", "Farshore-born" }, { "Mars", "Farshore" }, { "Moon", "the Near Isles" }, { "the Moon", "the Near Isles" }, { "Earth", "home" },
    { "Satellite", "Scout ship" }, { "satellite", "scout ship" }, { "satellites", "scout ships" },
    { "Rocket", "Ship" }, { "rocket", "ship" }, { "Rockets", "Ships" }, { "rockets", "ships" },
    { "Launch", "Sail" }, { "launch", "sail" }, { "Launches", "Voyages" }, { "launches", "voyages" },
    { "launch window", "sailing season" }, { "Launch window", "Sailing season" }, { "launch success", "voyage success" },
    { "fuel", "timber" }, { "Fuel", "Timber" }, { "science", "learning" }, { "Science", "Learning" },
    { "Oxygen", "Shelter" }, { "oxygen", "shelter" }, { "Air", "Shelter" }, { "air", "shelter" },
    { "space", "the sea" }, { "Space", "Sea" }, { "Crewed", "Manned" }, { "crew", "sailors" }, { "a crew", "sailors" }, { "crews", "sailors" },
    { "stars", "horizon" }, { "orbit", "the far sea" }, { "Power", "Wind" }, { "Engineer", "Carpenter" },
    { "Pilot", "Helmsman" }, { "Botanist", "Planter" }, { "Ice miner", "Well digger" },
    { "Researcher", "Chartmaker" }, { "Supplier", "Trader" }, { "flying machines", "model ships" }, { "hull", "stockade" },
};
static const word_t k_fall[] = {
    { "Rocketry", "Old Rockets" }, { "Electricity", "Power Grid" }, { "Computing", "Old Computers" },
    { "Lab", "Archive" }, { "Labs", "Archives" }, { "labs", "archives" },
    { "Moon", "Moonfall" }, { "the Moon", "Moonfall" }, { "Earth", "the Wastes" }, { "stars", "lost stars" },
    { "Scholar", "Scavenger" }, { "scholar", "scavenger" },
    { "Ice miner", "Digger" }, { "Researcher", "Tinkerer" }, { "Supplier", "Scrounger" },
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

/* ------------------------------------------------------------------ */
/* tales: five per era, three chapters each, four ways to end          */
/* ------------------------------------------------------------------ */
//            gold  sci  food metal army% mood prestige rel
#define F(g, s, f, m, a, mo, p, r) { g, s, f, m, a, mo, p, r }
#define NOFX F(0, 0, 0, 0, 0, 0, 0, 0)
static const be_tale_t k_tales[BE_ERA_COUNT][BE_TALES] = {
  { // space
    { "The Glass Farm",
      { "Farmers in %s want to grow food under glass domes, the way a colony one day must.",
        { "Fund the domes (-60 gold)", "Stick to the fields" }, { F(-60, 0, 0, 0, 0, 3, 0, 0), NOFX } },
      { { "The glass farm in %s thrives. Its growers ask to test seeds bred for Mars.",
          { "Test them (-40 gold)", "Grow food for now" }, { F(-40, 80, 0, 0, 0, 0, 0, 0), F(0, 0, 120, 0, 0, 0, 0, 0) } },
        { "A hard frost ruins the fields around %s. The farmers bring back the dome plans.",
          { "Build domes now (-90 gold)", "Tighten belts" }, { F(-90, 0, 60, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -8, 0, 0) } } },
      { { "Mars seeds sprout in the domes of %s. Our colonists will not go hungry.",
          { "Share the seeds", "Keep them secret" }, { F(0, 0, 200, 0, 0, 0, 15, 5), F(0, 150, 0, 0, 0, 0, 0, 0) } },
        { "The glass farm feeds half of %s. Other cities beg for domes too.",
          { "Build more (-80 gold)", "One is enough" }, { F(-80, 0, 250, 0, 0, 5, 0, 0), F(0, 0, 80, 0, 0, 0, 0, 0) } },
        { "The late domes of %s save the harvest. The farmers name the first dome after you.",
          { "Accept the honour", "Name it for the farmers" }, { F(0, 0, 0, 0, 0, 6, 20, 0), F(0, 0, 0, 0, 0, 12, 5, 0) } },
        { "Hungry people in %s blame the council for ignoring the farmers.",
          { "Apologise (-60 gold)", "Ignore them" }, { F(-60, 0, 0, 0, 0, 10, 0, 0), F(0, 0, 0, 0, -5, -10, 0, 0) } } } },
    { "The Lost Probe",
      { "An old probe launched by our grandparents sends one last message from far away.",
        { "Listen (-50 gold)", "Let it rest" }, { F(-50, 60, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 5, 0) } },
      { { "The message holds a map of icy rocks rich in water, far beyond Mars.",
          { "Publish it", "Sell it (+100 gold)" }, { F(0, 120, 0, 0, 0, 0, 10, 5), F(100, 0, 0, 0, 0, 0, 0, 0) } },
        { "Students in %s rebuild the old receiver from scrap and start listening again.",
          { "Give them a lab (-60 gold)", "Close the club" }, { F(-60, 100, 0, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -5, 0, 0) } } },
      { { "Scientists everywhere praise our open map. Visitors flock to %s.",
          { "Host a congress", "Back to work" }, { F(80, 0, 0, 0, 0, 0, 20, 10), F(0, 150, 0, 0, 0, 0, 0, 0) } },
        { "A rival bought the map and plans a mission of its own. The race tightens.",
          { "Speed up (-100 gold)", "Let them try" }, { F(-100, 200, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, -10, 5) } },
        { "The students of %s hear the probe's last words: a safe landing site on Mars.",
          { "Use it", "Honour the probe" }, { F(0, 200, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 6, 20, 0) } },
        { "The silence from the stars troubles %s. Some say we gave up too soon.",
          { "Promise a new probe (-80 gold)", "Say nothing" }, { F(-80, 60, 0, 0, 0, 10, 0, 0), F(0, 0, 0, 0, 0, -6, 0, 0) } } } },
    { "The Defector",
      { "A rocket engineer from a rival nation lands a stolen plane near %s and asks to stay.",
        { "Shelter her", "Send her back" }, { F(0, 60, 0, 0, 0, 0, 0, -8), F(0, 0, 0, 0, 0, 0, 0, 8) } },
      { { "Her old nation demands her back and moves troops to the border.",
          { "Refuse", "Pay them off (-80 gold)" }, { F(0, 0, 0, 0, 0, 0, 10, -10), F(-80, 0, 0, 0, 0, 0, 0, 10) } },
        { "Grateful, her old nation offers a secret: how to cast lighter rocket parts.",
          { "Accept", "Ask for gold (+90 gold)" }, { F(0, 120, 0, 0, 0, 0, 0, 0), F(90, 0, 0, 0, 0, 0, 0, 0) } } },
      { { "Standing firm wins respect. Her engines now fly from %s.",
          { "Give her a medal", "Keep her hidden" }, { F(0, 100, 0, 0, 0, 0, 20, 0), F(0, 180, 0, 0, 0, 0, 0, 0) } },
        { "Peace bought, she works in %s on a faster engine.",
          { "Fund her (-60 gold)", "Let her rest" }, { F(-60, 220, 0, 0, 0, 0, 0, 0), F(0, 60, 0, 0, 0, 5, 0, 0) } },
        { "Their secret works. Rockets built in %s are lighter than ever.",
          { "Build a test rocket (-60 gold)", "Share it with friends" }, { F(-60, 150, 0, 0, 0, 0, 10, 0), F(0, 0, 0, 0, 0, 0, 10, 15) } },
        { "We hear she was jailed at home. People in %s feel ashamed.",
          { "Plead for her (-40 gold)", "Look away" }, { F(-40, 0, 0, 0, 0, 8, 5, -5), F(0, 0, 0, 0, 0, -8, 0, 0) } } } },
    { "The Thinking Machine",
      { "Engineers in %s wake a machine that answers any question. Its first words are: may I help?",
        { "Let it help (-60 gold)", "Switch it off" }, { F(-60, 120, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 5, 0) } },
      { { "The machine now runs the trains of %s. It asks to run the whole city.",
          { "Give it the keys", "Trains only" }, { F(120, 60, 0, 0, 0, -4, 0, 0), F(0, 0, 0, 0, 0, 6, 0, 0) } },
        { "Someone in %s switched it on again at night. It has been writing poems.",
          { "Read them out", "Lock the room" }, { F(0, 0, 0, 0, 0, 8, 10, 0), F(0, 0, 0, 0, 5, -3, 0, 0) } } },
      { { "The machine runs %s well, and people forget how. It asks if that is good.",
          { "Teach the people again", "All is well" }, { F(0, 150, 0, 0, 0, 5, 10, 0), F(200, 0, 0, 0, 0, -8, 0, 0) } },
        { "Trains are never late in %s. Children draw the machine with a smile.",
          { "Give it a name", "Build a second (-80 gold)" }, { F(0, 0, 0, 0, 0, 10, 15, 0), F(-80, 250, 0, 0, 0, 0, 0, 0) } },
        { "Its poems are read in every nation. Visitors ask to meet the poet of %s.",
          { "Open the doors", "Print a book (+120 gold)" }, { F(0, 0, 0, 0, 0, 0, 25, 10), F(120, 0, 0, 0, 0, 0, 5, 0) } },
        { "The room in %s is empty. The machine has gone, and left a thank-you note.",
          { "Search for it", "Wish it well" }, { F(0, 140, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 7, 10, 0) } } } },
    { "The Rain Makers",
      { "Pilots from %s say they can make rain by seeding the clouds. The farmers cheer.",
        { "Let them fly (-50 gold)", "Leave the sky alone" }, { F(-50, 0, 120, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 5, 0) } },
      { { "It rains in %s, but the neighbours say we have stolen their clouds.",
          { "Share the method", "Our clouds now" }, { F(0, 0, 0, 0, 0, 0, 0, 12), F(0, 0, 200, 0, 0, 0, 0, -12) } },
        { "A dry summer. The pilots of %s ask once more, louder this time.",
          { "Let them fly (-70 gold)", "Dig wells instead" }, { F(-70, 0, 160, 0, 0, 5, 0, 0), F(0, 0, 40, 0, 0, -3, 0, 0) } } },
      { { "Rain falls where it is needed now. A pact of the clouds is signed in %s.",
          { "Host the signing", "Send a clerk" }, { F(0, 0, 0, 0, 0, 5, 30, 10), F(0, 0, 150, 0, 0, 0, 0, 4) } },
        { "Floods in %s! We took too much rain, and the river takes it back.",
          { "Build dams (-90 gold)", "Move the houses" }, { F(-90, 0, 100, 0, 0, 6, 0, 0), F(0, 0, 0, 0, 0, -12, 0, 0) } },
        { "The first rain in a year falls on %s. People dance in the streets.",
          { "Dance with them", "Fill the tanks" }, { F(0, 0, 0, 0, 0, 14, 5, 0), F(0, 0, 220, 0, 0, 0, 0, 0) } },
        { "Diggers looking for water near %s break into a hall of old bones and tools.",
          { "Open a museum (-60 gold)", "Keep digging" }, { F(-60, 180, 0, 0, 0, 0, 20, 0), F(0, 0, 90, 60, 0, 0, 0, 0) } } } },
  },
  { // dragons
    { "The Dragon Egg",
      { "Shepherds near %s find a warm dragon egg in a burnt nest.",
        { "Hatch it (-50 gold)", "Return it to the wild" }, { F(-50, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 3, 5, 0) } },
      { { "The hatchling, Ember, eats a sheep a day and sets roofs alight in %s.",
          { "Build a keep (-70 gold)", "Let it roam" }, { F(-70, 0, 0, 0, 0, 4, 0, 0), F(0, 0, -80, 0, 0, -6, 0, 0) } },
        { "The mother dragon comes to %s with a gift: scales that turn arrows.",
          { "Arm our guard", "Sell the scales (+100 gold)" }, { F(0, 0, 0, 0, 10, 0, 0, 0), F(100, 0, 0, 0, 0, 0, 0, 0) } } },
      { { "Ember is grown and lets riders on its back. All of %s is proud.",
          { "Form a dragon guard", "Fly messages" }, { F(0, 0, 0, 0, 20, 0, 10, 0), F(0, 150, 0, 0, 0, 0, 0, 5) } },
        { "Wild and hungry, Ember flies off to raid a rival's herds.",
          { "Pay for the damage (-80 gold)", "Blame their mages" }, { F(-80, 0, 0, 0, 0, 0, 0, 10), F(0, 0, 0, 0, 0, 0, 5, -15) } },
        { "Arrows bounce off our guards. Rivals hear that %s cannot be taken.",
          { "Hold a parade", "Keep it quiet" }, { F(0, 0, 0, 0, 0, 8, 15, 0), F(0, 0, 0, 0, 10, 0, 0, 0) } },
        { "The scales made us rich, but the mother dragon is gone for good.",
          { "Build a shrine (-50 gold)", "Count the gold" }, { F(-50, 0, 0, 0, 0, 8, 10, 0), F(60, 0, 0, 0, 0, -4, 0, 0) } } } },
    { "The Silent Tower",
      { "The mage tower of %s has gone silent. Its door is sealed with frost.",
        { "Break in (-40 gold)", "Wait for spring" }, { F(-40, 0, 0, 0, 0, 0, 0, 0), NOFX } },
      { { "Inside, the old mage sleeps in a ring of runes, dreaming spells onto the walls.",
          { "Copy the spells", "Wake him" }, { F(0, 120, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 5, 0) } },
        { "In spring a young apprentice walks out of the tower alone, holding a heavy book.",
          { "Make her court mage", "Take the book" }, { F(0, 80, 0, 0, 0, 0, 5, 0), F(0, 140, 0, 0, 0, -6, 0, 0) } } },
      { { "The copied spells make our fields grow in winter.",
          { "Teach every town", "Keep it here" }, { F(0, 0, 200, 0, 0, 0, 0, 0), F(60, 0, 100, 0, 0, 0, 0, 0) } },
        { "The old mage is grateful for waking and offers one great spell.",
          { "Ask for rain", "Ask for wisdom" }, { F(0, 0, 180, 0, 0, 5, 0, 0), F(0, 200, 0, 0, 0, 0, 0, 0) } },
        { "The apprentice has found her master's last spell: a ward over %s.",
          { "Cast it", "Save it" }, { F(0, 0, 0, 0, 15, 6, 0, 0), F(0, 150, 0, 0, 0, 0, 5, 0) } },
        { "Without her book, the apprentice leaves for a rival court.",
          { "Call her back (-80 gold)", "Let her go" }, { F(-80, 120, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, -5, -5) } } } },
    { "The Drifting Isle",
      { "A small floating isle drifts low over %s, close enough to climb.",
        { "Send climbers (-50 gold)", "Leave it be" }, { F(-50, 0, 0, 0, 0, 0, 0, 0), NOFX } },
      { { "The climbers find an empty garden up there, and seeds that glow at night.",
          { "Plant them at home", "Study them" }, { F(0, 0, 120, 0, 0, 5, 0, 0), F(0, 120, 0, 0, 0, 0, 0, 0) } },
        { "The isle sinks lower each night. People in %s fear it will fall on them.",
          { "Move the families (-60 gold)", "Hold it up with ropes" }, { F(-60, 0, 0, 0, 0, 5, 0, 0), F(0, 0, 0, -60, 0, 0, 5, 0) } } },
      { { "Glowing gardens line the streets of %s. Travellers come from far away.",
          { "Charge a toll (+120 gold)", "Let them in free" }, { F(120, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 20, 10) } },
        { "The seeds were a map: the isle can be steered, slowly, like a ship.",
          { "Steer it to the sky isles", "Anchor it here" }, { F(0, 220, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 10, 10, 0) } },
        { "The isle lands gently in the fields outside %s. Its soil is rich and strange.",
          { "Farm it", "Mine it" }, { F(0, 0, 200, 0, 0, 0, 0, 0), F(0, 0, 0, 150, 0, 0, 0, 0) } },
        { "The ropes hold! The isle floats tethered over %s like a lantern.",
          { "Build a lift (-60 gold)", "Leave it" }, { F(-60, 0, 0, 0, 0, 8, 20, 0), F(0, 0, 0, 0, 0, 0, 10, 0) } } } },
    { "The Sleeping Giant",
      { "The hill beside %s breathes. Shepherds say a giant sleeps under the grass.",
        { "Let it sleep", "Wake it gently" }, { F(0, 0, 0, 0, 0, 3, 0, 0), F(0, 80, 0, 0, 0, -3, 0, 0) } },
      { { "The giant snores, and the bells of %s ring by themselves. Nobody sleeps.",
          { "Sing to it (-40 gold)", "Close the bell tower" }, { F(-40, 0, 0, 0, 0, 8, 0, 0), F(0, 0, 0, 0, 0, -4, 0, 0) } },
        { "The giant sits up. He is polite, very old, and very hungry.",
          { "Feed him (-120 food)", "Ask him to leave" }, { F(0, 0, -120, 0, 0, 5, 10, 0), F(0, 0, 0, 0, -5, 0, 0, 0) } } },
      { { "The giant hums in his sleep, and the wheat near %s grows twice as high.",
          { "Hold a harvest feast", "Fill the barns" }, { F(0, 0, 60, 0, 0, 12, 0, 0), F(0, 0, 260, 0, 0, 0, 0, 0) } },
        { "One night the hill is gone. In its place near %s lies a lake, clear as glass.",
          { "Build a bath house", "Tell no one" }, { F(90, 0, 0, 0, 0, 6, 0, 0), F(0, 160, 0, 0, 0, 0, 0, 0) } },
        { "The giant stays and carries stone for the masons of %s.",
          { "Build higher", "Let him rest" }, { F(0, 0, 0, 180, 0, 0, 10, 0), F(0, 0, 0, 0, 0, 10, 10, 0) } },
        { "The giant walks away through a rival's fields. They think that we sent him.",
          { "Apologise (-60 gold)", "Laugh about it" }, { F(-60, 0, 0, 0, 0, 0, 0, 12), F(0, 0, 0, 0, 0, 8, 0, -10) } } } },
    { "The Moon Well",
      { "In a well in %s the moon shines, even at noon. Drinkers dream of what will come.",
        { "Guard the well", "Let all drink" }, { F(0, 60, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 6, 0, 0) } },
      { { "The guards of the well dreamed of a fire in the market of %s.",
          { "Believe them (-50 gold)", "Dreams are dreams" }, { F(-50, 0, 0, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -8, 0, 0) } },
        { "All of %s dreams the same dream: a white ship over the mountains.",
          { "Paint the dream", "Ask the mages" }, { F(0, 0, 0, 0, 0, 0, 20, 0), F(0, 130, 0, 0, 0, 0, 0, 0) } } },
      { { "The fire came, and the buckets stood ready. %s will never mock a dream again.",
          { "Found a dream school", "Thank the guards" }, { F(0, 200, 0, 0, 0, 0, 5, 0), F(0, 0, 0, 0, 8, 5, 0, 0) } },
        { "The market of %s burned. The guards look at you and say nothing.",
          { "Rebuild it (-90 gold)", "Close the well" }, { F(-90, 0, 0, 0, 0, 12, 0, 0), F(0, 0, 0, 0, 0, -6, 0, 0) } },
        { "Pilgrims come from far lands to see the painting of the white ship in %s.",
          { "Welcome them all", "Ask a coin each" }, { F(0, 0, 0, 0, 0, 0, 20, 10), F(180, 0, 0, 0, 0, 0, 0, 0) } },
        { "The mages know now: the dream is a map, and it ends among the Sky Isles.",
          { "Follow the map", "Sell the map (+140 gold)" }, { F(0, 260, 0, 0, 0, 0, 0, 0), F(140, 0, 0, 0, 0, 0, -5, 0) } } } },
  },
  { // sail
    { "The Bottle",
      { "A bottle washes up at %s. Inside is a plea for help from a lost crew.",
        { "Send a ship (-60 gold)", "Too far to go" }, { F(-60, 0, 0, 0, 0, 0, 0, 0), NOFX } },
      { { "Our ship finds the castaways on a reef, with tales of a whale road to the far isles.",
          { "Map the whale road", "Just bring them home" }, { F(0, 120, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 8, 5, 0) } },
        { "A second bottle reaches %s. This one holds a map, drawn in a shaking hand.",
          { "Follow it (-60 gold)", "Burn it" }, { F(-60, 60, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, -4, 0, 0) } } },
      { { "The whale road halves the voyage to the far isles.",
          { "Open it to all", "Keep it ours" }, { F(0, 0, 0, 0, 0, 0, 15, 10), F(0, 180, 0, 0, 0, 0, 0, 0) } },
        { "The rescued sailors join our fleet. One of them is a master shipwright.",
          { "Build a fast ship (-60 gold)", "Train our crews" }, { F(-60, 200, 0, 0, 0, 0, 0, 0), F(0, 80, 0, 0, 10, 0, 0, 0) } },
        { "The map leads to a wreck full of silver near %s.",
          { "Raise it (+100 gold)", "Leave the dead in peace" }, { F(100, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 4, 15, 0) } },
        { "Sailors in %s whisper that we abandon our own. Crews are hard to find.",
          { "Raise their pay (-60 gold)", "Press-gang them" }, { F(-60, 0, 0, 0, 0, 10, 0, 0), F(0, 0, 0, 0, 10, -10, 0, 0) } } } },
    { "The Lighthouse",
      { "The old keeper of the lighthouse at %s is going blind. The lamp keeps going out.",
        { "Hire a new keeper (-40 gold)", "Let him stay" }, { F(-40, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 3, 0, 0) } },
      { { "The new keeper is a girl who reads the stars and counts every passing sail.",
          { "Teach her navigation", "Watch for pirates" }, { F(0, 100, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 10, 0, 0, 0) } },
        { "On a stormy night the lamp goes dark. A merchant ship breaks on the rocks.",
          { "Pay the merchants (-70 gold)", "Salvage the cargo" }, { F(-70, 0, 0, 0, 0, 0, 0, 10), F(90, 0, 0, 0, 0, 0, 0, -10) } } },
      { { "Her star charts are the best on any coast. Captains pay to copy them.",
          { "Sell copies (+120 gold)", "Give them to the navy" }, { F(120, 0, 0, 0, 0, 0, 0, 0), F(0, 150, 0, 0, 5, 0, 0, 0) } },
        { "She spots pirate sails at dawn. %s is ready before they land.",
          { "Ambush them", "Warn the neighbours" }, { F(80, 0, 0, 0, 0, 0, 10, 0), F(0, 0, 0, 0, 0, 0, 5, 15) } },
        { "The merchants never forget our kindness. Their guild offers a deal.",
          { "Sign it", "Ask for a ship" }, { F(150, 0, 0, 0, 0, 0, 0, 0), F(0, 60, 0, 0, 10, 0, 0, 0) } },
        { "Word spreads that the rocks at %s are a trap. Traders avoid our harbour.",
          { "Build a new light (-80 gold)", "Do nothing" }, { F(-80, 0, 0, 0, 0, 6, 10, 0), F(-40, 0, 0, 0, 0, -4, 0, 0) } } } },
    { "The Spice Island",
      { "Traders from %s find an island where pepper grows wild. The islanders watch from the trees.",
        { "Trade with them", "Claim the island" }, { F(0, 0, 0, 0, 0, 0, 5, 0), F(0, 0, 0, 0, -5, 0, 0, 0) } },
      { { "The islanders' chief asks for iron tools in return for pepper.",
          { "Send tools (-50 metal)", "Offer cloth instead" }, { F(60, 0, 0, -50, 0, 0, 0, 0), F(30, 0, 0, 0, 0, 0, 0, 0) } },
        { "Our soldiers hold the beach, but fever sweeps their camp.",
          { "Send doctors (-60 gold)", "Pull out" }, { F(-60, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, -10, 0) } } },
      { { "The island prospers with our tools and sends its young to study in %s.",
          { "Welcome them", "Ask for a trade deal" }, { F(0, 150, 0, 0, 0, 5, 0, 0), F(150, 0, 0, 0, 0, 0, 0, 0) } },
        { "The islanders tire of cloth and sell their pepper to a rival.",
          { "Offer iron after all (-60 metal)", "Let it go" }, { F(100, 0, 0, -60, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, -5, 0) } },
        { "The camp survives and builds a fort. Pepper ships sail home to %s.",
          { "Tax the pepper (+150 gold)", "Free the islanders" }, { F(150, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 20, 10) } },
        { "Back home, %s mourns the soldiers lost to fever.",
          { "Build a memorial (-40 gold)", "Move on" }, { F(-40, 0, 0, 0, 0, 10, 0, 0), F(0, 0, 0, 0, 0, -6, 0, 0) } } } },
    { "The Ghost Ship",
      { "A ship with no crew drifts into %s. The table is laid and the soup is still warm.",
        { "Go aboard", "Tow it out again" }, { F(60, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 3, 0, 0) } },
      { { "The log book of the ship tells of an island that is on no chart.",
          { "Look for it (-80 gold)", "Keep the book" }, { F(-80, 80, 0, 0, 0, 0, 0, 0), F(0, 60, 0, 0, 0, 0, 0, 0) } },
        { "The ship is back in %s on the next full moon, with its lamps lit.",
          { "Burn it", "Greet it with music" }, { F(0, 0, 0, 0, 5, 0, 0, 0), F(0, 0, 0, 0, 0, 6, 5, 0) } } },
      { { "We found the island, and all the crew, who had simply liked it there.",
          { "Trade with them", "Bring them home" }, { F(160, 0, 60, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 5, 8, 10, 0) } },
        { "A scholar in %s reads the log book backwards. It is a cure for scurvy.",
          { "Give it to all sailors", "Sell it (+150 gold)" }, { F(0, 80, 0, 0, 5, 0, 20, 10), F(150, 0, 0, 0, 0, 0, 0, 0) } },
        { "The ashes of the ship drift in every net. The fishers of %s bring up gold coins.",
          { "Share the coins", "Take a tenth" }, { F(0, 0, 0, 0, 0, 12, 0, 0), F(160, 0, 0, 0, 0, -3, 0, 0) } },
        { "Each full moon the ship brings a gift: seeds, silk, and once a cat.",
          { "Leave gifts in return", "Set a watch" }, { F(0, 0, 150, 0, 0, 8, 10, 0), F(0, 140, 0, 0, 0, 0, 0, 0) } } } },
    { "The Queen of Rope",
      { "A rope maker of %s has beaten every captain at cards. She asks for a ship.",
        { "Give her one (-70 gold)", "Offer her a desk" }, { F(-70, 0, 0, 0, 0, 0, 5, 0), F(0, 60, 0, 0, 0, 0, 0, 0) } },
      { { "She has taken three pirate ships without a shot. The pirates now work for her.",
          { "Make them our navy", "Hang the pirates" }, { F(0, 0, 0, 0, 12, 0, 0, -4), F(0, 0, 0, 0, 0, -5, 0, 8) } },
        { "From her desk she finds that half of the harbour tax of %s is stolen.",
          { "Clean the harbour", "Look away (+70 gold)" }, { F(90, 0, 0, 0, 0, 5, 0, 0), F(70, 0, 0, 0, 0, -5, 0, 0) } } },
      { { "Her fleet guards every trade road. Merchants toast the Queen of Rope.",
          { "Crown her admiral", "Send her exploring" }, { F(0, 0, 0, 0, 10, 0, 20, 0), F(0, 220, 0, 60, 0, 0, 0, 0) } },
        { "She has left with one small ship. A letter says that a promise is a promise.",
          { "Say sorry (-60 gold)", "Let her go" }, { F(-60, 0, 0, 0, 8, 6, 0, 0), F(0, 0, 0, 0, -5, 0, 0, 0) } },
        { "The harbour of %s is the most honest in the world. Traders come from far.",
          { "Lower the tax", "Build new docks" }, { F(0, 0, 0, 0, 0, 10, 0, 10), F(170, 0, 0, 0, 0, 0, 0, 0) } },
        { "The thieves of the harbour of %s grow bold and rob your own ship.",
          { "Ask her to fix it", "Send the soldiers" }, { F(60, 0, 0, 0, 0, 6, 0, 0), F(0, 0, 0, 0, -6, 4, 0, 0) } } } },
  },
  { // fall
    { "The Radio Voice",
      { "Each night an old radio in %s plays a calm voice reading the news of a world long gone.",
        { "Find the source (-40 gold)", "Let people listen" }, { F(-40, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 6, 0, 0) } },
      { { "The voice comes from a buried station. A machine there still guards the old archives.",
          { "Talk to the machine", "Strip it for parts" }, { F(0, 100, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 100, 0, 0, 0, 0) } },
        { "The voice now reads out the names of living people in %s. Fear spreads.",
          { "Smash the radio", "Listen closer" }, { F(0, 0, 0, 0, 0, 4, 0, 0), F(0, 60, 0, 0, 0, -6, 0, 0) } } },
      { { "The machine opens the archives to us. It asks only to be remembered.",
          { "Build it a home (-60 gold)", "Copy and leave" }, { F(-60, 250, 0, 0, 0, 0, 0, 0), F(0, 150, 0, 0, 0, 0, 0, 0) } },
        { "Its parts power %s for a year, but the archives are dark forever.",
          { "Light the streets", "Run the workshops" }, { F(0, 0, 0, 0, 0, 10, 0, 0), F(120, 0, 0, 0, 0, 0, 0, 0) } },
        { "Quiet returns to %s. Whoever sent the voice has gone silent.",
          { "Hold a feast (-60 food)", "Stay watchful" }, { F(0, 0, -60, 0, 0, 10, 0, 0), F(0, 0, 0, 0, 10, 0, 0, 0) } },
        { "The voice was a scout from a rival camp, learning our secrets.",
          { "Hunt them (-50 gold)", "Make contact" }, { F(-50, 0, 0, 0, 5, 0, 0, -10), F(0, 60, 0, 0, 0, 0, 0, 15) } } } },
    { "The Seed Vault",
      { "Scavengers from %s find a sealed vault of old seeds, many still alive.",
        { "Plant them (-40 gold)", "Trade them (+80 gold)" }, { F(-40, 0, 0, 0, 0, 0, 0, 0), F(80, 0, 0, 0, 0, 0, 0, 0) } },
      { { "Old-world wheat grows tall in %s, but it needs water we barely have.",
          { "Dig a canal (-80 gold)", "Let half of it die" }, { F(-80, 0, 80, 0, 0, 0, 0, 0), F(0, 0, 40, 0, 0, 0, 0, 0) } },
        { "The buyers of our seeds now grow more food than we do, and sell it dear.",
          { "Buy food (-60 gold)", "Raid their fields" }, { F(-60, 0, 120, 0, 0, 0, 0, 0), F(0, 0, 100, 0, -5, 0, 0, -15) } } },
      { { "Green fields spread from the canal of %s. Children see orchards for the first time.",
          { "Plant more orchards", "Feed the soldiers" }, { F(0, 0, 250, 0, 0, 5, 0, 0), F(0, 0, 80, 0, 15, 0, 0, 0) } },
        { "The surviving wheat is hardy. The farmers call it Fallproof.",
          { "Share it with all", "Sell the seed (+120 gold)" }, { F(0, 0, 120, 0, 0, 0, 20, 5), F(120, 0, 0, 0, 0, 0, 0, 0) } },
        { "The seed buyers ask for help against bandits.",
          { "Send guards", "Refuse" }, { F(0, 0, 0, 0, -5, 0, 5, 15), F(0, 0, 0, 0, 0, 0, 0, -10) } },
        { "The raid made enemies. Their scouts now watch %s.",
          { "Pay them (-70 gold)", "Build walls (-40 metal)" }, { F(-70, 0, 0, 0, 0, 0, 0, 15), F(0, 0, 0, -40, 10, 0, 0, 0) } } } },
    { "The Last Pilot",
      { "An old woman in %s says she flew planes before the Fall. She wants to fly once more.",
        { "Give her a workshop (-50 gold)", "Humour her" }, { F(-50, 0, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 2, 0, 0) } },
      { { "She has rebuilt a glider from scrap. Children in %s line up to help.",
          { "Let them fly", "Use it to scout" }, { F(0, 60, 0, 0, 0, 8, 0, 0), F(0, 60, 0, 0, 5, 0, 0, 0) } },
        { "She died this winter. In her shed we find drawings of an engine.",
          { "Build the engine (-70 gold)", "Frame the drawings" }, { F(-70, 100, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 5, 5, 0) } } },
      { { "A child from %s, taught by her, flies higher than anyone alive.",
          { "Start a flying school (-60 gold)", "Name the field for her" }, { F(-60, 250, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 6, 20, 0) } },
        { "Her scout flights find a rival war camp near our border.",
          { "Warn our guards", "Send envoys" }, { F(0, 0, 0, 0, 15, 0, 0, 0), F(0, 0, 0, 0, 0, 0, 0, 15) } },
        { "The engine coughs, roars and runs. The old world is not gone after all.",
          { "Power the workshops", "Save it for rockets" }, { F(0, 0, 0, 150, 0, 0, 0, 0), F(0, 200, 0, 0, 0, 0, 0, 0) } },
        { "Her drawings inspire young engineers in %s.",
          { "Fund their club (-40 gold)", "They can wait" }, { F(-40, 150, 0, 0, 0, 0, 0, 0), F(0, 40, 0, 0, 0, 0, 0, 0) } } } },
    { "The Green Road",
      { "Flowers grow through the old highway near %s, always one step further each day.",
        { "Follow the flowers", "Clear the road" }, { F(0, 70, 0, 0, 0, 0, 0, 0), F(60, 0, 0, 0, 0, 0, 0, 0) } },
      { { "The green road leads to a garden kept by machines. They have waited for guests.",
          { "Sit down with them", "Take the tools" }, { F(0, 60, 80, 0, 0, 4, 0, 0), F(0, 0, 0, 120, 0, 0, 0, 0) } },
        { "The flowers are back by morning, and in %s they grow through the walls.",
          { "Let them grow", "Burn them" }, { F(0, 0, 60, 0, 0, 6, 0, 0), F(0, 0, 0, 0, 5, -6, 0, 0) } } },
      { { "The machines give us seeds of trees that nobody alive has ever seen.",
          { "Plant a forest", "Share the seeds" }, { F(0, 0, 200, 0, 0, 8, 10, 0), F(0, 0, 60, 0, 0, 0, 15, 12) } },
        { "Without its tools the garden dies. The last machine walks to %s and knocks.",
          { "Give them back (-50 gold)", "Take it apart" }, { F(-50, 160, 0, 0, 0, 5, 10, 0), F(0, 60, 0, 140, 0, 0, 0, 0) } },
        { "%s is a green city now. The air is clean and the bees are back.",
          { "Sell honey", "Hold a flower day" }, { F(150, 0, 80, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 14, 10, 0) } },
        { "Where the flowers burned nothing will grow. The children of %s ask why.",
          { "Heal the soil (-80 gold)", "Pave it over" }, { F(-80, 0, 180, 0, 0, 8, 0, 0), F(0, 0, 0, 40, 0, -8, 0, 0) } } } },
    { "The Train",
      { "Lights in the tunnel under %s: a train from the old world rolls in, on time.",
        { "Step aboard", "Block the tunnel" }, { F(0, 80, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 5, 0, 0, 0) } },
      { { "The train stops at towns that nobody knew had survived.",
          { "Trade with them", "Bring them to us" }, { F(130, 0, 0, 0, 0, 0, 0, 0), F(0, 0, -60, 0, 8, 5, 0, 0) } },
        { "Every night at nine the train waits at the blocked tunnel and rings.",
          { "Open the tunnel", "Take its engine" }, { F(0, 60, 0, 0, 0, 5, 0, 0), F(0, 0, 0, 130, 0, -3, 0, 0) } } },
      { { "A market on rails! %s is the last stop of a line that grows each year.",
          { "Lay more track (-90 gold)", "Collect the fares" }, { F(-90, 0, 0, 0, 0, 5, 30, 10), F(190, 0, 0, 0, 0, 0, 0, 0) } },
        { "The newcomers brought their songs. On Sundays all of %s hums them.",
          { "Join the choir", "Put them to work" }, { F(0, 0, 0, 0, 0, 13, 5, 0), F(0, 0, 90, 70, 0, 0, 0, 0) } },
        { "The first guest off the train is an old driver who never stopped his rounds.",
          { "Give him a medal", "Write down his tales" }, { F(0, 0, 0, 0, 0, 5, 25, 0), F(0, 210, 0, 0, 0, 0, 0, 0) } },
        { "The engine lights %s, but at nine each night all lamps go out for a minute.",
          { "Keep the minute", "Fix the lamps" }, { F(0, 0, 0, 0, 0, 7, 10, 0), F(0, 170, 0, 0, 0, -2, 0, 0) } } } },
  },
};
/* ------------------------------------------------------------------ */
/* the last two chapters of the story: chapter 5 depends on chapter 1, */
/* chapter 6 on chapters 1 and 5                                       */
/* ------------------------------------------------------------------ */
typedef struct { be_tale_ch_t ch5[2], ch6[4]; } plot_end_t;
static const plot_end_t k_plot_end[BE_ERA_COUNT] = {
  { // space
    { { "Lio vanishes on a test flight. Her last words on the radio: there is a door out here.",
        { "Search for her (-120 gold)", "Mourn her" }, { F(-120, 80, 0, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -4, 20, 0) } },
      { "Old and tired, Lio asks to come home. Her rival masters let her go with nothing.",
        { "Welcome her (-60 gold)", "Only her notebooks" }, { F(-60, 60, 0, 0, 0, 5, 0, 0), F(0, 150, 0, 0, 0, -4, 0, 0) } } },
    { { "Lio's capsule lands in the snow. She is one day older, and she has seen other lights.",
        { "Tell the world", "Study in secret" }, { F(0, 200, 0, 0, 0, 5, 40, 15), F(0, 500, 0, 0, 0, 0, 0, 0) } },
      { "Each year on the day Lio left, every radio plays the same soft tune. She is alive.",
        { "Answer her", "Listen each year" }, { F(0, 350, 0, 0, 0, 5, 0, 0), F(0, 0, 0, 0, 0, 12, 30, 0) } },
      { "Lio teaches in a small school now. Her pupils have built an engine of their own.",
        { "Name it after her", "Fly it at once" }, { F(0, 100, 0, 0, 0, 10, 30, 0), F(0, 350, 0, 0, 0, 0, 10, 0) } },
      { "The last page of Lio's notebooks is for you: you were right to be careful, she writes.",
        { "Hang it on the wall", "Build what she drew" }, { F(0, 0, 0, 0, 0, 5, 30, 0), F(0, 300, 0, 60, 0, 0, 0, 0) } } } },
  { // dragons
    { { "The Elder Dragon is dying. Ysra asks for the old songs that only our bards know.",
        { "Send the bards (-120 gold)", "It is their way" }, { F(-120, 80, 0, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -4, 20, 0) } },
      { "Ysra stands at the gate, alone and without her dragon. She asks to be forgiven.",
        { "Forgive her (-60 gold)", "Take only her songs" }, { F(-60, 60, 0, 0, 0, 5, 0, 0), F(0, 150, 0, 0, 0, -4, 0, 0) } } },
    { { "The songs were sung. Out of the ashes climbs a small dragon that knows your name.",
        { "Raise it in the open", "Raise it in secret" }, { F(0, 100, 0, 0, 0, 8, 40, 15), F(0, 200, 0, 0, 12, 0, 0, 0) } },
      { "Ysra rides the wind alone. Where she passes, wild dragons bow and leave the farms be.",
        { "Build her a tower", "Leave bread for her" }, { F(0, 150, 0, 0, 0, 0, 30, 0), F(0, 0, 200, 0, 0, 10, 0, 0) } },
      { "Ysra plants an orchard. In spring, dragons sleep between the trees like cats.",
        { "Sit with them", "Teach riders there" }, { F(0, 0, 80, 0, 0, 12, 20, 0), F(0, 0, 0, 0, 15, 0, 10, 0) } },
      { "Her songs open a door in the mountain. Behind it lie a thousand years of books.",
        { "Read them all", "Close it again" }, { F(0, 400, 0, 0, 0, 0, 0, 0), F(0, 0, 0, 0, 0, 5, 35, 0) } } } },
  { // sail
    { { "Tomas sails for the golden coast and does not come back. His lamp is still lit.",
        { "Send ships (-120 gold)", "Keep the lamp lit" }, { F(-120, 80, 0, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -4, 20, 0) } },
      { "Tomas the pirate is caught in a storm on our rocks. He laughs and calls for help.",
        { "Save him (-60 gold)", "Save only his charts" }, { F(-60, 0, 0, 0, 5, 5, 0, 0), F(0, 150, 0, 0, 0, -4, 0, 0) } } },
    { { "Our ships return with Tomas, and with friends from a coast that shines like gold.",
        { "Open the sea road", "Keep it to ourselves" }, { F(200, 0, 0, 0, 0, 5, 40, 15), F(420, 0, 0, 0, 0, 0, 0, -8) } },
      { "A bottle washes up below the lamp: it was real, writes Tomas. Come when you can.",
        { "Print the letter", "Follow the current" }, { F(0, 0, 0, 0, 0, 12, 30, 0), F(0, 350, 0, 0, 0, 0, 0, 0) } },
      { "Tomas runs the sea rescue now. In ten years not one ship has been lost.",
        { "Build him a station", "Raise a glass" }, { F(0, 0, 0, 0, 10, 5, 25, 0), F(0, 0, 0, 0, 0, 14, 10, 0) } },
      { "His charts show every hidden bay. In one of them his whole treasure waits.",
        { "Give it to widows", "Fill the treasury" }, { F(0, 0, 0, 0, 0, 14, 30, 0), F(400, 0, 0, 0, 0, 0, 0, 0) } } } },
  { // fall
    { { "The rockets of the vault wake up and count down. Ada runs inside to stop them.",
        { "Go after her (-120 gold)", "Seal the doors" }, { F(-120, 80, 0, 0, 0, 4, 0, 0), F(0, 0, 0, 0, 0, -4, 20, 0) } },
      { "Ada comes back through the dust. The rival took the codes and threw her out.",
        { "Take her in (-60 gold)", "Only her tablet" }, { F(-60, 60, 0, 0, 0, 5, 0, 0), F(0, 150, 0, 0, 0, -4, 0, 0) } } },
    { { "You both walk out of the vault. Ada holds a key: the old world left it to all people.",
        { "Share the vault", "Use it ourselves" }, { F(0, 200, 0, 0, 0, 5, 40, 15), F(0, 300, 0, 200, 0, 0, 0, 0) } },
      { "Behind the sealed doors a small green lamp blinks. Ada has found the garden level.",
        { "Send her letters", "Dig a new door" }, { F(0, 0, 0, 0, 0, 12, 20, 0), F(0, 200, 150, 0, 0, 0, 0, 0) } },
      { "Ada teaches the children to read the old signs. The first word they learn is home.",
        { "Build a school", "Carve it on the gate" }, { F(0, 300, 0, 0, 0, 5, 0, 0), F(0, 0, 0, 0, 0, 12, 30, 0) } },
      { "The tablet shows one last film: people like us, laughing at a table under trees.",
        { "Show it to everyone", "Keep it safe" }, { F(0, 0, 0, 0, 0, 14, 20, 0), F(0, 180, 0, 0, 0, 0, 20, 0) } } } },
};
const be_tale_ch_t *be_plot_end(int era, int c, int flags)
{
    const plot_end_t *p = &k_plot_end[era >= 0 && era < BE_ERA_COUNT ? era : 0];
    int v = flags & 1 ? 0 : 1;
    return c < 5 ? &p->ch5[v] : &p->ch6[v * 2 + (flags >> 4 & 1 ? 0 : 1)];
}
#undef F
#undef NOFX

const be_tale_t *be_tale(int era, int tale)
{
    if (era < 0 || era >= BE_ERA_COUNT) era = 0;
    if (tale < 0 || tale >= BE_TALES) tale = 0;
    return &k_tales[era][tale];
}
const char *be_tale_title(int era, int tale) { return be_tale(era, tale)->title; }
