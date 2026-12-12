// Simulated online's squad (sim_online.c): the BLADEs who stand in for the other players. A pool of 512 generated
// BLADEs, 64 per division (a name, a habit), the same for a profile; the squad is the ones online now, up to 32 as
// online. Its size follows the local clock and the Squad activity setting, from an overnight floor to the evening
// peak (Quiet: floor 3, weekend peak 14; Steady: floor 7, peak 24; Lively: floor 12, full most evenings); weekdays reach
// 80% of the weekend peak, Friday evening 90%.
// Divisions are mixed, as in the DE. Who is in it is drawn per quarter hour, so people come and go. Our own names and
// rules; nothing here comes from the game.
//
// Squad mates chip in to the running squad task (squad_local.c asks sim_roster_contribute every half minute), so a
// busier squad helps more. Each picks one target and sticks with it until it is done or they go offline,
// then picks another: their division's kind first, easy targets popular and tough ones (the mission
// table's bigger per-target ticket amounts) left to few, except Harriers, who go after the tough ones.
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "test_hooks.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <time.h>

enum { DIVS = 8, PER_DIV = 64, POOL = DIVS * PER_DIV, SQUAD_MAX = 32 };

static const char *const division_names[DIVS] = {"Pathfinder", "Interceptor", "Harrier", "Reclaimer",
                                                 "Curator", "Prospector", "Outfitter", "Mediator"};

// Names (our own lists): what players called their avatars online was a mix, so the pool's names are
// too: 40% a single first name, 14% first name and surname, 4% an initial and a surname, 5% a first name with a tag
// (Kyra_M, RaviPlays, ines.v), 37% a handle of two word parts typed the ways people type them: one word (Ashwalker)
// 12%, CamelCase (AshWalker) 8%, lowercase (ashwalker) 7%, an underscore (Ash_Walker, ash_walker) 5%, a dot
// (ash.walker) 1%, and with a number on the end (ashwalker92, Nova_04) 4%. A full name reads as a player naming a
// character, so it goes more often to those whose profile line is a quoted phrase and to the dedicated (the level
// they are headed for), less to casual drop-ins: the share stays 14%. Everyone on Mira came from Earth, so first
// names and surnames come from many places. Each full name is used once in the pool; names of the game's own cast
// are never made.
static const char *const first_names[] = {
    "Kyra", "Mateo", "Aiko", "Tomas", "Nadia", "Sol", "Imani", "Felix", "Priya", "Jonah", "Leila", "Ravi", "Ines",
    "Owen", "Mei", "Dario", "Freya", "Kofi", "Anya", "Hugo", "Yara", "Bram", "Selin", "Arjun", "Noor", "Elias",
    "Rosa", "Kenji", "Talia", "Marek", "Zuri", "Luca", "Hana", "Silas", "Amara", "Viktor", "Lena", "Omar", "Sakura",
    "Diego", "Ingrid", "Tariq", "Maya", "Pavel", "Esme", "Ade", "Clara", "Joon", "Farah", "Niko", "Beatriz",
    "Callum", "Asha", "Emil", "Lucia", "Darius", "Signe", "Kwame", "Teo", "Aditi", "Bjorn", "Camila",
    "Dmitri", "Eitan", "Fiona", "Gabriel", "Hiroshi", "Isla", "Jasper", "Keiko", "Lars", "Malik", "Nina", "Oskar",
    "Paola", "Quentin", "Rhea", "Sami", "Thea", "Umar", "Vera", "Wren", "Xavier", "Yusuf", "Zelie", "Abel", "Bianca",
    "Cyrus", "Dalia", "Ezra", "Fatima", "Gideon", "Helga", "Ivan", "Jade", "Kai", "Lyra", "Milo", "Naomi", "Orla",
    "Pedro", "Quinn", "Ronan", "Saoirse", "Tobias", "Uma", "Valentin", "Willa", "Yosef", "Zara", "Ayaan", "Bea",
    "Caio", "Dara", "Elif", "Finn", "Greta", "Hamza", "Ilse", "Jun", "Kalani", "Liam", "Mariam", "Nils", "Olu",
    "Pia", "Rafael", "Sienna", "Tenzin", "Ulla", "Vikram", "Wei", "Ximena", "Yuki", "Zane", "Ayla", "Boris",
    "Chiara", "Duc", "Emre", "Flora", "Goran", "Hye", "Iker", "Jana", "Kian", "Lotte", "Mikael", "Nalani", "Ozan",
    "Petra", "Ren", "Sana", "Tuan", "Una", "Vito", "Wanda", "Yerlan", "Zoya", "Anouk", "Baraka", "Cosmin", "Desta",
    "Eero", "Femi", "Gwen", "Haruto", "Ilya", "Jorge", "Kamala", "Leon", "Meera", "Nuno", "Oona", "Paz", "Rui",
    "Soren", "Tamsin", "Uzma", "Veda", "Wiremu", "Yael", "Zofia", "Aurelio", "Brielle", "Chidi", "Daisuke",
    "Emeka", "Faye", "Gianni", "Hollis", "Idris", "Jovana", "Kemal", "Liesel", "Mattias", "Nuria", "Ottilie",
    // more first names, so each is used once across all forms
    "Adaeze", "Alina", "Annika", "Ariadne", "Astrid", "Avani", "Beatrix", "Calla", "Cecile", "Dagny",
    "Delphine", "Divya", "Eilidh", "Elodie", "Emine", "Esra", "Eva", "Fenna", "Gaia", "Hedda", "Hira", "Ida",
    "Ifeoma", "Iolanthe", "Isadora", "Jessa", "Johanna", "Juliet", "Kaia", "Kamila", "Katya", "Laila", "Leona",
    "Liora", "Lucile", "Magnhild", "Malia", "Marisol", "Marta", "Matilde", "Mina", "Nadine", "Nkechi", "Odalys",
    "Olena", "Paloma", "Priyanka", "Rahel", "Renata", "Rina", "Rukmini", "Sabine", "Safiya", "Salma", "Sanne",
    "Serafina", "Shirin", "Solveig", "Suki", "Svetlana", "Tala", "Tove", "Valeria", "Vesna", "Xiadani",
    "Yasmin", "Ysolde", "Zainab", "Zhenya", "Malin", "Noemi", "Adrian", "Akira", "Alarik", "Amadou", "Anders",
    "Anton", "Aram", "Arvid", "Bastian", "Benedek", "Bilal", "Bodhi", "Casimir", "Cedric", "Dagfinn", "Davit",
    "Dimitri", "Eamon", "Edvard", "Emilio", "Enzo", "Fabian", "Faisal", "Florin", "Gaspard", "Gustav", "Hakon",
    "Hassan", "Ignacio", "Isak", "Jabari", "Jakub", "Joaquin", "Kasper", "Kazuki", "Kenzo", "Lorcan", "Lukas",
    "Magnus", "Mahir", "Marco", "Mathis", "Mehmet", "Nikhil", "Nnamdi", "Olaf", "Orhan", "Osric", "Pablo",
    "Pieter", "Raoul", "Rasmus", "Rohan", "Ruben", "Santiago", "Sefa", "Stellan", "Tadeo", "Thiago", "Timur",
    "Torsten", "Ulrich", "Vasil", "Wendell", "Yannick", "Yuto", "Zoltan", "Ansel", "Bertil", "Alex",
    "Avery", "Blair", "Cass", "Dakota", "Eden", "Ellis", "Emery", "Jules", "Kit", "Lane", "Morgan", "Nour",
    "Remy", "Rio", "Robin", "Rowan", "Sasha", "Shay", "Tal", "Yuri", "Ari", "Noa",
};
// First names that clearly read as female or male (the rest, and handles, could be anyone): the squad member's body
// type follows them (sim_looks.c).
static const char *const female_names[] = {
    "Kyra", "Aiko", "Nadia", "Imani", "Priya", "Leila", "Ines", "Mei", "Freya", "Anya", "Yara", "Selin", "Noor",
    "Rosa", "Talia", "Zuri", "Hana", "Amara", "Lena", "Sakura", "Ingrid", "Maya", "Esme", "Clara", "Farah",
    "Beatriz", "Asha", "Lucia", "Signe", "Aditi", "Camila", "Fiona", "Isla", "Keiko", "Nina", "Paola",
    "Rhea", "Thea", "Vera", "Wren", "Zelie", "Bianca", "Dalia", "Fatima", "Helga", "Jade", "Lyra", "Naomi", "Orla",
    "Saoirse", "Uma", "Willa", "Zara", "Bea", "Elif", "Greta", "Ilse", "Kalani", "Mariam", "Pia", "Sienna", "Ulla",
    "Ximena", "Ayla", "Chiara", "Flora", "Jana", "Lotte", "Nalani", "Petra", "Sana", "Una", "Wanda", "Zoya", "Anouk",
    "Gwen", "Kamala", "Meera", "Oona", "Tamsin", "Uzma", "Veda", "Zofia", "Brielle", "Faye", "Jovana", "Liesel",
    "Nuria", "Ottilie",
    // more first names, so each is used once across all forms
    "Adaeze", "Alina", "Annika", "Ariadne", "Astrid", "Avani", "Beatrix", "Calla", "Cecile", "Dagny",
    "Delphine", "Divya", "Eilidh", "Elodie", "Emine", "Esra", "Eva", "Fenna", "Gaia", "Hedda", "Hira", "Ida",
    "Ifeoma", "Iolanthe", "Isadora", "Jessa", "Johanna", "Juliet", "Kaia", "Kamila", "Katya", "Laila", "Leona",
    "Liora", "Lucile", "Magnhild", "Malia", "Marisol", "Marta", "Matilde", "Mina", "Nadine", "Nkechi", "Odalys",
    "Olena", "Paloma", "Priyanka", "Rahel", "Renata", "Rina", "Rukmini", "Sabine", "Safiya", "Salma", "Sanne",
    "Serafina", "Shirin", "Solveig", "Suki", "Svetlana", "Tala", "Tove", "Valeria", "Vesna", "Xiadani",
    "Yasmin", "Ysolde", "Zainab", "Zhenya", "Malin", "Noemi",
};
static const char *const male_names[] = {
    "Mateo", "Tomas", "Felix", "Jonah", "Ravi", "Owen", "Dario", "Kofi", "Hugo", "Bram", "Arjun", "Elias", "Kenji",
    "Marek", "Luca", "Silas", "Viktor", "Omar", "Diego", "Tariq", "Pavel", "Joon", "Niko", "Callum", "Emil",
    "Darius", "Kwame", "Teo", "Bjorn", "Dmitri", "Eitan", "Gabriel", "Hiroshi", "Jasper", "Lars", "Malik", "Oskar",
    "Quentin", "Umar", "Xavier", "Yusuf", "Abel", "Cyrus", "Ezra", "Gideon", "Ivan", "Milo", "Pedro", "Ronan",
    "Tobias", "Valentin", "Yosef", "Ayaan", "Caio", "Finn", "Hamza", "Liam", "Nils", "Rafael", "Vikram", "Zane",
    "Boris", "Duc", "Emre", "Goran", "Iker", "Kian", "Mikael", "Ozan", "Tuan", "Vito", "Yerlan", "Baraka", "Cosmin",
    "Eero", "Haruto", "Ilya", "Jorge", "Leon", "Nuno", "Rui", "Soren", "Wiremu", "Aurelio", "Chidi", "Daisuke",
    "Emeka", "Gianni", "Idris", "Kemal", "Mattias",
    // more first names, so each is used once across all forms
    "Adrian", "Akira", "Alarik", "Amadou", "Anders", "Anton", "Aram", "Arvid", "Bastian", "Benedek", "Bilal",
    "Bodhi", "Casimir", "Cedric", "Dagfinn", "Davit", "Dimitri", "Eamon", "Edvard", "Emilio", "Enzo", "Fabian",
    "Faisal", "Florin", "Gaspard", "Gustav", "Hakon", "Hassan", "Ignacio", "Isak", "Jabari", "Jakub", "Joaquin",
    "Kasper", "Kazuki", "Kenzo", "Lorcan", "Lukas", "Magnus", "Mahir", "Marco", "Mathis", "Mehmet", "Nikhil",
    "Nnamdi", "Olaf", "Orhan", "Osric", "Pablo", "Pieter", "Raoul", "Rasmus", "Rohan", "Ruben", "Santiago",
    "Sefa", "Stellan", "Tadeo", "Thiago", "Timur", "Torsten", "Ulrich", "Vasil", "Wendell", "Yannick", "Yuto",
    "Zoltan", "Ansel", "Bertil",
};
static const char *const last_names[] = {
    "Lindqvist", "Moreau", "Tanaka", "Novak", "Haddad", "Fischer", "Mensah", "Kowalski", "Sato", "Alvarez",
    "Iyer", "Dubois", "Petrov", "Nakamura", "Costa", "Holm", "Ferreira", "Quist", "Osei", "Larsen", "Mbeki",
    "Rossi", "Chen", "Duarte", "Kaur", "Andersen", "Yilmaz", "Kim", "Nwosu", "Castillo", "Berg", "Rahman",
    "Silva", "Horvat", "Morales", "Adeyemi", "Bauer", "Cruz", "Delacroix", "Eriksen", "Fontaine", "Garcia",
    "Hashimoto", "Ivanova", "Jensen", "Kapoor", "Laurent", "Moreno", "Nyberg", "Ortega", "Popescu", "Ramos",
    "Schmidt", "Takahashi", "Uchenna", "Vasquez", "Wagner", "Xu", "Yamada", "Zielinski", "Achebe", "Bianchi",
    "Carvalho", "Demir", "Esposito", "Faulkner", "Gallo", "Hoang", "Ishikawa", "Jovanovic", "Lambert", "Medina",
    "Nguyen", "Park", "Rocha", "Santos", "Tran", "Ueda", "Vidal", "Weber", "Yoon", "Zamora", "Akhtar", "Cohen",
    "Dimitrov", "Ekwueme", "Ferraro", "Gupta", "Haugen", "Inoue", "Jaramillo", "Kurt",
    // more surnames (each used at most twice)
    "Abernathy", "Acosta", "Adebayo", "Agarwal", "Aguilar", "Ahn", "Alexandrou", "Almeida", "Amari", "Anand",
    "Aranda", "Arslan", "Asante", "Babic", "Balogun", "Banerjee", "Barros", "Becker", "Benitez", "Bhatt",
    "Blom", "Bogdan", "Borg", "Bosch", "Calvo", "Campos", "Chaudhry", "Chiba", "Cisse", "Coelho", "Corsi",
    "Dahl", "Dang", "Diallo", "Dlamini", "Dogan", "Dossou", "Engel", "Eze", "Falk", "Farouk", "Feld", "Fonseca",
    "Fujita", "Gallagher", "Gashi", "Greco", "Grieg", "Guerrero", "Halvorsen", "Hamid", "Hartmann", "Herrera",
    "Hussain", "Ibarra", "Ilic", "Jaber", "Jovic", "Kader", "Kamau", "Karlsson", "Kato", "Keller", "Khalil",
    "Kimura", "Koch", "Kovac", "Kruger", "Lacroix", "Lagos", "Lund", "Maalouf", "Machado", "Maddox", "Marin",
    "Matsuda", "Mendes", "Mirza", "Mori", "Murphy", "Nair", "Nilsen", "Nunez", "Obi", "Ozturk", "Pajari",
    "Pereira", "Petit", "Quiroga", "Rana", "Reiss", "Rojas", "Sahin", "Salazar", "Sandoval", "Sharma", "Soto",
    "Strom", "Suzuki", "Tadesse", "Teixeira", "Torres", "Valdez", "Vogel", "Wolff", "Yadav", "Zhou", "Zubiri",
};
static const char *const handle_a[] = {
    "Sky", "Iron", "Drift", "Storm", "Ember", "Frost", "Night", "Sun", "Star", "Void", "Ash", "Glass", "Wild", "Swift",
    "Steel", "Moss", "Rust", "Ghost", "Silver", "Thorn", "Quick", "Deep", "Pale", "Red", "Blue", "Gold", "Shade",
    "Tide", "Stone", "Echo", "Nova", "Flint", "Wolf", "Raven", "Hawk", "Fox", "Lynx", "Moth", "Owl", "Crow", "Viper",
    "Bolt", "Spark", "Cinder", "Gale", "Dusk", "Dawn", "Rune", "Zero", "Lone", "Far", "High", "Long", "Last",
    "Cold", "Bright", "Dark", "Half", "Grim", "Vast", "Rift", "Arc", "Prism", "Orbit", "Comet", "Lumen", "Pulse",
    "Haze", "Mire", "Crag",
};
static const char *const handle_b[] = {
    "reach", "wing", "moth", "runner", "fall", "blade", "strider", "seeker", "walker", "rider", "song", "heart",
    "fang", "claw", "shot", "light", "shade", "born", "breaker", "maker", "hunter", "scout", "warden", "keeper",
    "drifter", "glider", "spark", "storm", "fire", "frost", "stone", "steel", "wind", "tide", "star", "dust",
    "bloom", "thorn", "watch", "guard", "path", "trail", "jack", "kid", "fox", "hawk", "wolf", "rook", "fern",
    "pike", "lance", "bolt", "arc", "line", "core", "byte", "nova", "veil", "crest", "vale", "ridge", "horn", "mark",
    "song", "flare", "gate", "ward", "loop", "dash", "leap",
};
// The game's own cast and other well-known names (handles that spell a famous hero, Nintendo characters): never made
// (compared case-blind against each word of a name, numbers after a handle ignored).
static const char *const reserved[] = {
    "Elma", "Lin", "Lao", "Doug", "Irina", "Gwin", "Lye", "Mia", "Phog", "Celica", "Nagi", "Alexa", "Hope", "Frye",
    "Yelv", "Boze", "Marnie", "Tatsu", "Vandham", "Cross", "Murderess", "Dagahn", "Ryyz", "Goetia", "Luxaar",
    "Zelda", "Link", "Samus", "Kirby", "Fox", "Shulk", "Rex", "Pyra", "Mythra", "Noah", "Mio", "Nightwing", "Starfire",
    "Ironheart", "Darkstar", "Nightcrawler", "Ironfist", "Silverhawk", "Nightshade", "Firestar", "Starlight", "Raven",
    "Ghostrider", "Blackwolf", "Wolfsbane",
};
#define COUNT(a) (sizeof a / sizeof *a)

typedef struct {
    char name[40];
    uint8_t division;
    uint8_t sex_hint;   // 0 the name could be anyone's, 1 a male first name, 2 a female one
    float habit;    // how likely this one is to be around compared to others (0.6..1.4)
    float credit;   // part of a count done toward the squad task
    int8_t target;  // the target slot they work on (-1: none yet)
    uint64_t task;  // the task that target belongs to
} Member;

static Member pool[POOL];
static uint64_t seed;
static int ready;

static uint64_t mix(uint64_t x) {   // splitmix64
    x += 0x9E3779B97F4A7C15ull;
    x = (x ^ (x >> 30)) * 0xBF58476D1CE4E5B9ull, x = (x ^ (x >> 27)) * 0x94D049BB133111EBull;
    return x ^ (x >> 31);
}
static double unit(uint64_t x) { return (double)(mix(x) >> 11) / 9007199254740992.0; }

// When the roster was made (unix seconds), kept beside the seed: the pool's levels grow with the days since
// (sim_build.c). A roster file without the line gets one now.
static uint64_t roster_made;

static void load_or_make_seed(void) {
    const RtConfig *cfg = rt_config();
    char dir[1200], file[1300];
    const char *fixed = TEST_HOOKS_ON() ? test_key("XCX_SIM_SEED") : NULL;   // test key: this seed (hex), not saved, so a test knows the codes
    if (fixed && *fixed) seed = strtoull(fixed, NULL, 16);
    if (!seed && cfg && cfg->profile) {
        snprintf(dir, sizeof dir, "%s/sim-online", cfg->profile);
        snprintf(file, sizeof file, "%s/roster.txt", dir);
        uint64_t n = 0;
        char *t = (char *)plat_file_read(file, &n);
        if (t) {
            unsigned long long s = 0, m = 0;
            const char *sp = strstr(t, "seed ");   // found like "made ": a byte order mark or a line before it is fine
            if (sp && sscanf(sp, "seed %llx", &s) == 1) seed = s;
            const char *mp = strstr(t, "made ");
            if (mp && sscanf(mp, "made %llu", &m) == 1) roster_made = m;
            free(t);
        }
        if (!seed || !roster_made) {
            if (!seed) plat_random(&seed, sizeof seed);
            if (!seed) seed = (uint64_t)time(NULL) * 2654435761u;
            if (!roster_made) roster_made = (uint64_t)time(NULL);
            char line[96];
            int w = snprintf(line, sizeof line, "seed %016llx\nmade %llu\n", (unsigned long long)seed,
                             (unsigned long long)roster_made);
            plat_file_mkdir_p(dir);
            if (!plat_file_write_atomic(file, line, (size_t)w))
                rt_log("sim online: %s could not be written; the pool is this run's only", file);
        }
    }
    if (!seed) seed = 0x5eed;
    if (!roster_made) roster_made = (uint64_t)time(NULL);   // a fixed test seed or no profile: from this start
}

// Days since the roster was made (fractional). Test key XCX_SIM_DAYS=<days>: add that many, to see the pool
// later in its life without waiting.
static void make_pool(void);
double sim_roster_days(void) {
    make_pool();
    uint64_t now = (uint64_t)time(NULL);
    double d = now > roster_made ? (double)(now - roster_made) / 86400.0 : 0;
    const char *e = TEST_HOOKS_ON() ? test_key("XCX_SIM_DAYS") : NULL;
    if (e && *e) {
        double add = atof(e);
        if (isfinite(add)) d += add;
    }
    if (!(d >= 0)) d = 0;
    return d;
}

#define SIM_NAME_MAX 15   // the longest name made (to check against the game's avatar name limit)

static int reserved_word(const char *n) {
    char w[40], joined[40];
    size_t j = 0;
    for (const char *p = n; *p && j + 1 < sizeof joined; p++)   // "Night_wing" is still Nightwing
        if (*p != '_' && *p != '.') joined[j++] = *p;
    joined[j] = 0;
    while (j && joined[j - 1] >= '0' && joined[j - 1] <= '9') joined[--j] = 0;
    for (size_t r = 0; r < COUNT(reserved); r++)
        if (!strcasecmp(joined, reserved[r])) return 1;
    for (const char *p = n; *p;) {
        size_t l = strcspn(p, " _.");
        snprintf(w, sizeof w, "%.*s", (int)l, p);
        for (size_t e = strlen(w); e && w[e - 1] >= '0' && w[e - 1] <= '9';) w[--e] = 0;
        for (size_t r = 0; r < COUNT(reserved); r++)
            if (!strcasecmp(w, reserved[r])) return 1;
        p += l;
        while (*p == ' ' || *p == '_' || *p == '.') p++;
    }
    return 0;
}

// What a first name suggests for the body type: 2 a clearly female name, 1 a clearly male one, 0 neither.
static int name_hint(const char *f) {
    for (size_t j = 0; j < COUNT(female_names); j++)
        if (!strcmp(f, female_names[j])) return 2;
    for (size_t j = 0; j < COUNT(male_names); j++)
        if (!strcmp(f, male_names[j])) return 1;
    return 0;
}

static void lower(char *s) {
    for (; *s; s++)
        if (*s >= 'A' && *s <= 'Z') *s = (char)(*s - 'A' + 'a');
}

// A number people put after a handle: mostly two digits, a third of them a birth year (88..05), now and then a whole
// year or a long one.
static void handle_number(char *out, size_t cap, uint64_t k) {
    double u = unit(k);
    if (u < 0.08) snprintf(out, cap, "%u", 1985 + (unsigned)(mix(k + 1) % 23));
    else if (u < 0.11) snprintf(out, cap, "%s", (const char *[]){"777", "1337", "404", "999"}[mix(k + 1) % 4]);
    else if (u < 0.40) snprintf(out, cap, "%02u", (88 + (unsigned)(mix(k + 1) % 18)) % 100);
    else snprintf(out, cap, "%u", 1 + (unsigned)(mix(k + 1) % 99));
}

// Two word parts in a typing style: 0 one word (Ashwalker), 1 CamelCase, 2 lowercase, 3 underscore (half of them
// lowercase), 4 a dot (lowercase).
static void word_handle(char *out, size_t cap, const char *a, const char *b, int style, uint64_t k) {
    char bb[24];
    snprintf(bb, sizeof bb, "%s", b);
    if (style == 1 || (style == 3 && unit(k) < 0.5)) bb[0] = (char)(bb[0] - 'a' + 'A');
    snprintf(out, cap, "%s%s%s", a, style == 3 ? "_" : style == 4 ? "." : "", bb);
    if (style == 2 || style == 4 || (style == 3 && bb[0] >= 'a')) lower(out);
}

// Each first name is used once across all its forms (Kyra, Kyra Delacroix, Kyra_M, KyraPlays: only one of them).
// An initial and a surname doesn't count.
static uint8_t first_used[COUNT(first_names)];
static uint8_t last_used[COUNT(last_names)];   // a surname at most twice (full names and initials)

// full: this member's chance of a first name and surname (make_pool weighs it by profile line and level).
static int make_name(char *out, size_t cap, uint64_t k, int i, double full) {
    // the style is drawn once (a taken or too long name draws new parts in the same style, so the shares hold)
    const uint64_t k0 = k;
    const int is_full = unit(k0 + 6) < full;
    const double u0 = unit(k0 + 7) * 86;   // the other styles' shares out of the 86% left
    const int st = (int)(mix(k0 + 13) % 4);
    for (int tries = 0; tries < 64; tries++, k = mix(k + 0x51)) {
        size_t fi = mix(k + 1) % COUNT(first_names);
        size_t li = mix(k + 2) % COUNT(last_names);
        const char *f = first_names[fi], *l = last_names[li];
        const char *a = handle_a[mix(k + 3) % COUNT(handle_a)], *b = handle_b[mix(k + 4) % COUNT(handle_b)];
        int hint = 0;
        char num[8];
        // first names run short near the end of the pool (each is used once): after 40 tries, a one-word handle
        int late = tries >= 40 && (is_full || u0 < 40 || (u0 >= 44 && u0 < 49));
        double u = late ? 55 : u0;
        if (is_full && !late) snprintf(out, cap, "%s %s", f, l), hint = name_hint(f);
        else {
            if (u < 40) snprintf(out, cap, "%s", f), hint = name_hint(f);
            else if (u < 44) snprintf(out, cap, "%c. %s", f[0], l);   // an initial says nothing about the name
            else if (u < 49) {   // a first name with a tag
                double v = unit(k + 10);
                static const char *const tags[] = {"Plays", "GG", "Main", "Go", "TV", "XD"};
                if (v < 0.4) snprintf(out, cap, "%s_%c", f, l[0]);
                else if (v < 0.7) snprintf(out, cap, "%s%s", f, tags[mix(k + 11) % COUNT(tags)]);
                else snprintf(out, cap, "%s.%c", f, l[0]), lower(out);
                hint = name_hint(f);
            } else if (u < 61) word_handle(out, cap, a, b, 0, k + 12);
            else if (u < 69) word_handle(out, cap, a, b, 1, k + 12);
            else if (u < 76) word_handle(out, cap, a, b, 2, k + 12);
            else if (u < 81) word_handle(out, cap, a, b, 3, k + 12);
            else if (u < 82) word_handle(out, cap, a, b, 4, k + 12);
            else {   // with a number: one word, CamelCase, lowercase or an underscore before it
                word_handle(out, cap, a, b, st == 3 ? (int)(mix(k + 14) % 3) : st, k + 12);
                handle_number(num, sizeof num, k + 15);
                size_t n = strlen(out);
                snprintf(out + n, cap - n, "%s%s", st == 3 ? "_" : "", num);
            }
        }
        int uses_first = (is_full && !late) || u < 40 || (u >= 44 && u < 49);
        int uses_last = (is_full && !late) || (!is_full && u >= 40 && u < 44);
        int word = !(is_full && !late) && u >= 49;   // a handle of two word parts
        if (word && !strcasecmp(a, b)) continue;   // never one word twice ("Frostfrost")
        if (strlen(out) > SIM_NAME_MAX || reserved_word(out) || (uses_first && first_used[fi]) || (uses_last && last_used[li] >= 2))
            continue;
        int used = 0;
        for (int j = 0; j < i && !used; j++) used = !strcasecmp(pool[j].name, out);
        if (used) continue;
        if (uses_first) first_used[fi] = 1;
        if (uses_last) last_used[li]++;
        return hint;
    }
    snprintf(out, cap, "BLADE %d", i + 1);   // never in practice: 64 draws all taken
    return 0;
}

static void make_pool(void) {
    if (ready) return;
    ready = 1;
    load_or_make_seed();
    // a full name's weight: a quoted profile line 2 (else 0.6), times 0.5 + the level headed for / 99; then scaled so
    // the pool's share stays 14%
    static double w[POOL];
    double sum = 0;
    for (int i = 0; i < POOL; i++) {
        unsigned lv;
        int quote;
        sim_build_name_traits(i, &lv, &quote);
        w[i] = (quote ? 2.0 : 0.6) * (0.5 + lv / 99.0);
        sum += w[i];
    }
    for (int i = 0; i < POOL; i++) {
        Member *m = &pool[i];
        uint64_t k = seed ^ ((uint64_t)i * 0x100000001B3ull);
        double full = 0.14 * w[i] * POOL / sum;
        m->sex_hint = (uint8_t)make_name(m->name, sizeof m->name, k, i, full > 0.5 ? 0.5 : full);
        m->division = (uint8_t)(i / PER_DIV);
        m->habit = (float)(0.6 + 0.8 * unit(k + 5));
        m->credit = 0, m->target = -1, m->task = 0;
    }
    rt_log("sim online: pool of %d BLADEs, %d per division (seed %016llx)", POOL, PER_DIV, (unsigned long long)seed);
}

// ---- squad size: from the overnight floor to the evening peak of the Squad activity setting

typedef struct { float floor, peak; } Activity;

static Activity activity(void) {
    const char *e = cfg_get("XCX_SIM_ACTIVITY");   // the Squad activity row: quiet | steady (default) | lively
    if (e && !strcmp(e, "quiet")) return (Activity){3, 14};
    if (e && !strcmp(e, "lively")) return (Activity){12, 40};   // past 32: full on most evenings
    return (Activity){7, 24};
}

// The day's shape, 0 at the quietest hour and 1 at the evening peak (an evening-heavy curve, smoothed over the hour's
// neighbors).
static double shape(int hour) {
    static const float by_hour[24] = {0.10f, 0.07f, 0.05f, 0.04f, 0.04f, 0.05f, 0.07f, 0.10f, 0.12f, 0.13f, 0.14f, 0.15f,
                                      0.17f, 0.17f, 0.16f, 0.17f, 0.19f, 0.22f, 0.27f, 0.31f, 0.33f, 0.31f, 0.25f, 0.16f};
    static double s[24];
    static int done;
    if (!done) {
        double lo = 1, hi = 0, sm[24];
        for (int h = 0; h < 24; h++) {
            sm[h] = (by_hour[(h + 23) % 24] + 2 * by_hour[h] + by_hour[(h + 1) % 24]) / 4;
            if (sm[h] < lo) lo = sm[h];
            if (sm[h] > hi) hi = sm[h];
        }
        for (int h = 0; h < 24; h++) s[h] = (sm[h] - lo) / (hi - lo);
        done = 1;
    }
    return s[((hour % 24) + 24) % 24];
}

static void local_now(time_t t, int *hour, int *wday) {
    struct tm tm;
    if (!plat_localtime((int64_t)t, &tm)) memset(&tm, 0, sizeof tm);   // out of the clock's range: midnight, Sunday
    *hour = tm.tm_hour, *wday = tm.tm_wday;
    const char *e = TEST_HOOKS_ON() ? test_key("XCX_SIM_HOUR") : NULL;   // test key: pretend the local hour is this
    if (e && *e) *hour = atoi(e) % 24;
}

static int squad_size(time_t t) {
    int hour, wday;
    local_now(t, &hour, &wday);
    Activity a = activity();
    double day = wday == 0 || wday == 6 ? 1.0 : wday == 5 && hour >= 17 ? 0.9 : 0.8;
    double n = a.floor + (a.peak * day - a.floor) * shape(hour);
    // a quarter hour's own wobble of about one either way, so the count isn't the same every day
    n += (unit(seed ^ (uint64_t)(t / 900) * 0xA24BAED4963EE407ull) - 0.5) * 2;
    int k = (int)(n + 0.5);
    return k < 1 ? 1 : k > SQUAD_MAX ? SQUAD_MAX : k;
}

// The squad this quarter hour: up to SQUAD_MAX pool indexes in in[], highest key first, their count returned: a draw
// weighted by habit, divisions mixed as in the DE (the pool has 64 of each). Latecomers not on Mira yet are left out.
static int squad_now(time_t t, int in[SQUAD_MAX]) {
    make_pool();
    uint64_t block = (uint64_t)(t / 900);
    int size = squad_size(t), n = 0;
    double key[POOL];
    unsigned char open[POOL];   // 1: on Mira and not in the squad yet
    for (int i = 0; i < POOL; i++) {
        key[i] = unit(seed ^ ((uint64_t)i << 32) ^ block * 0xD6E8FEB86659FD93ull) * pool[i].habit;
        open[i] = (unsigned char)sim_build_arrived(i);
    }
    while (n < size) {   // the highest keys not yet in (the first index on a tie)
        int best = -1;
        for (int i = 0; i < POOL; i++)
            if (open[i] && (best < 0 || key[i] > key[best])) best = i;
        if (best < 0) break;
        open[best] = 0, in[n++] = best;
    }
    return n;
}

// The squad as it is now, for the Player List (sim_online.c): names, divisions (0..7) and pool indexes, up to cap.
int sim_roster_squad(const char **names, int *divs, int *ids, int cap) {
    int in[SQUAD_MAX], n = squad_now(time(NULL), in);
    if (n > cap) n = cap;
    for (int k = 0; k < n; k++) names[k] = pool[in[k]].name, divs[k] = pool[in[k]].division, ids[k] = in[k];
    return n;
}

// A BLADE's look (sim_looks.c): a key from the pool seed, fixed per BLADE, and what the name suggests.
void sim_roster_look_key(int id, uint64_t *key, int *sex_hint) {
    make_pool();
    *key = mix(seed ^ 0x100C5ull ^ ((uint64_t)id << 20));
    *sex_hint = id >= 0 && id < POOL ? pool[id].sex_hint : 0;
}

// How fast a member of division d works on a target of kind (0 enemies, 1 collectibles), relative to 1.
static double focus(int d, int kind) {
    switch (d) {
    case 1: case 2: return kind == 0 ? 1.6 : 0.6;           // Interceptors, Harriers: hunts
    case 3: case 4: case 5: return kind == 1 ? 1.6 : 0.6;   // Reclaimers, Curators, Prospectors: gathering
    default: return 1.0;                                    // Pathfinders, Outfitters, Mediators: a bit of everything
    }
}

// How many take a target on: its per-target ticket amount says how tough it is (10 easy .. 40 tough). Harriers
// (division 2) like it the other way around.
static double appeal(int d, unsigned tough) {
    double t = tough <= 10 ? 0 : tough >= 40 ? 1 : (tough - 10) / 30.0;   // 0 easy .. 1 tough
    return d == 2 ? 0.5 + 1.0 * t : 1.0 - 0.75 * t;
}

static int pick_target(const Member *m, const unsigned left[5], const unsigned add[5], const int kind[5],
                       const unsigned tough[5], uint64_t r) {
    double w[5], sum = 0;
    for (int s = 0; s < 5; s++)
        sum += w[s] = left[s] > add[s] ? focus(m->division, kind[s]) * appeal(m->division, tough[s]) : 0;
    if (sum <= 0) return -1;
    double x = unit(r) * sum;
    for (int s = 0; s < 5; s++) {
        if (w[s] <= 0) continue;
        if (x < w[s]) return s;
        x -= w[s];
    }
    for (int s = 4; s >= 0; s--)
        if (w[s] > 0) return s;
    return -1;
}

// Squad mates' part of task `task` (an id that changes with each new task) over the last dt seconds: adds to add[0..4]
// what they did, for targets with left[i] > 0, kind[i] 0 enemies / 1 collectibles, tough[i] the target's ticket amount.
// Returns the number added; logs each count and each new pick.
int sim_roster_contribute(double dt, uint64_t task, const unsigned left[5], const int kind[5], const unsigned tough[5],
                          unsigned add[5]) {
    make_pool();
    // counts per squad mate a minute: ~1.8 an hour, so Steady's average squad fills about half a usual task's 42
    double rate = 1.83 / 60;
    const char *e = TEST_HOOKS_ON() ? test_key("XCX_SIM_RATE") : NULL;   // test key: speed up for short tests
    if (e && *e) rate *= atof(e);
    time_t t = time(NULL);
    int in[SQUAD_MAX], n = squad_now(t, in), added = 0;
    char here[POOL] = {0};
    for (int s = 0; s < 5; s++) add[s] = 0;
    for (int k = 0; k < n; k++) here[in[k]] = 1;
    for (int i = 0; i < POOL; i++)   // gone offline: they drop what they were doing
        if (!here[i]) pool[i].target = -1, pool[i].credit = 0;
    for (int k = 0; k < n; k++) {
        Member *m = &pool[in[k]];
        m->credit += (float)(rate * dt / 60.0);
        while (m->credit >= 1.0f) {
            if (m->task != task || m->target < 0 || left[m->target] <= add[m->target]) {
                uint64_t r = seed ^ task ^ ((uint64_t)in[k] << 32) ^ (uint64_t)t * 0x632BE59BD9B4E019ull ^ (uint64_t)added;
                int s = pick_target(m, left, add, kind, tough, r);
                if (s < 0) {
                    m->credit = 0;
                    break;
                }
                if (m->task != task || m->target != s)
                    rt_log("sim online: %s %s takes on task %d", division_names[m->division], m->name, s + 1);
                m->target = (int8_t)s, m->task = task;
            }
            m->credit -= 1.0f;
            add[m->target]++, added++;
            rt_log("sim online: %s %s: +1 for task %d", division_names[m->division], m->name, m->target + 1);
        }
    }
    return added;
}
