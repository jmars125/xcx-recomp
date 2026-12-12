// Numbers handed out to content mods (runtime/mod_ids.c, docs/mod-ids.md): a mod's mod.json names the region ids, mod
// flags, survey reward indices and new rows it adds; the recomp gives each name a number no other enabled mod has, keeps
// it across starts in <profile>/mod-ids.txt, and the data table merge (runtime/bdat_merge.c) and the mod state
// (runtime/mod_state.c) use the numbers given.
#pragma once
#include "bdat_merge.h"
#include <stddef.h>
#include <stdint.h>

#define MOD_ID_NAME 96     // a name's bytes, with its NUL
#define MOD_ID_SPOT 160    // a region's "after"/"before" value's bytes, with its NUL ("<mod id>/<name>" at most)
#define MOD_ID_REFS 8      // (table, column) pairs a row may name
#define MOD_ID_DECLS 4096  // entries one mod.json may declare (the rest are left out, logged)

// FrontierNav site numbers handed out: a site's number is its FnetVeinList row, and the game's FrontierNav manager
// holds 144 sites (rows 0-143; the game's own are 0-109).
#define MOD_SITE_FIRST 110u
#define MOD_SITE_LAST 143u
// The highest site row a mod's own copy may use (its local number, moved to a handed-out one): the site table's
// link columns are a byte.
#define MOD_SITE_LOCAL_LAST 255u

// One thing a mod.json names (kind: BDAT_ID_*).
typedef struct {
    uint8_t kind, has_local;
    char name[MOD_ID_NAME];
    uint32_t local;            // the number the mod's own files use for it
    uint32_t type;             // a flag's type (the game's flag test's first argument)
    uint32_t table;            // a row: its table's name hash
    uint32_t refs[2 * MOD_ID_REFS];
    int nrefs;
} ModIdDecl;

// A region's place in the map's lists (runtime/region_order.c): one per region of a mod.json, in its order.
typedef struct {
    char name[MOD_ID_NAME];    // the region's name (its ModIdDecl's; "#<id>" for a bare number)
    char spot[MOD_ID_SPOT];    // the neighbor its "after" or "before" names ("" none)
    uint32_t fixed;            // a region under 24 (ModManifest.fixed): its id; else UINT32_MAX (a number handed out)
    uint8_t before;            // 1: "before" it
} ModIdPlace;

#define MOD_MANIFEST_FEATURES 8   // features a mod.json may name (mod_state_feature)
#define MOD_MANIFEST_REGIONS 16   // regions a mod.json may name

typedef struct {
    char id[64], version[32];
    char features[MOD_MANIFEST_FEATURES][64];
    int nfeatures;
    ModIdDecl *decls;          // malloc'd
    int n;
    // regions under 24 (rows of the game's region list a mod takes, docs/regions.md): used as they are, never
    // handed out
    uint32_t fixed[MOD_MANIFEST_REGIONS];
    int nfixed;
    ModIdPlace *places;        // malloc'd (MOD_MANIFEST_REGIONS of them) once the file has a region; NULL none
    int nplaces;
} ModManifest;

// runtime/mod_state.c: mods/<folder>/mod.json read (the one reader of that file). 1 read, 0 the mod has none, -1 it
// breaks a rule (logged; nothing of it is used). Free with mod_manifest_free.
int mod_manifest_read(const char *folder, ModManifest *m);
void mod_manifest_free(ModManifest *m);

// The hand-out for the enabled mods as romfs_mods.c lists them now (made again when its generation changes).
// The number the entry (kind, name; a region, flag or reward: rows and sites are the merge's) of the mod whose mod.json
// "id" is mod was given: 1, or 0 when it has none (not declared, or no number was free).
int mod_ids_number(const char *mod, int kind, const char *name, uint32_t *out);
// Makes the hand-out now if the mods changed since the last one: callers that hold a lock others wait on (the mod
// state's) call it first, so the reads and the records file's write happen outside that lock. mod_ids_number makes
// one only when there is none yet (the mod state's first start, which may come from a flag call under its lock: once
// per run, a few milliseconds); a later change is picked up by the caller's next refresh.
void mod_ids_refresh(void);
// The romfs_mods generation the hand-out is for (0 before the first): the mod state reloads its manifests when the
// numbers it read were for another one.
uint32_t mod_ids_generation(void);

// Everything the mod in folder mod (its id in romfs-enabled.txt) was given, as the data table merge takes it: one
// malloc'd block (free it), NULL when none (*n = 0).
BdatId *mod_ids_of(const char *mod, int *n);
// 1 when one of the numbers of the mod in folder mod, of the kinds in the mask kinds (1 << BDAT_ID_*; MOD_IDS_ANY for
// all), is not the one its own files use: its data tables (any kind) or its world raster (regions) must be rewritten
// even when it is the only mod that has them.
#define MOD_IDS_ANY 0xFFFFFFFFu
int mod_ids_moved(const char *mod, uint32_t kinds);
// The regions of the mods' mod.json files that have a number (one handed out, or their own under 24), in Mod priority
// order (highest first), each mod's in its mod.json order: up to cap of them into out; how many. The strings are
// copied under the hand-out's lock, so a hand-out on another thread can't change them under the caller.
typedef struct {
    uint32_t number;
    char mod[64];              // the mod's id (mod.json's, ModManifest.id)
    char name[MOD_ID_NAME];    // the region's name
    char spot[MOD_ID_SPOT];    // its "after"/"before" value ("" none)
    int before;
} ModIdRegion;
int mod_ids_regions(ModIdRegion *out, int cap);
// The folder (its name in romfs-enabled.txt) of the enabled mod whose mod.json id is mod, into out: 1, or 0 and "" when
// no enabled mod.json has that id (or the folder doesn't fit cap).
int mod_ids_folder(const char *mod, char *out, size_t cap);
// Line i (from 0) of what the hand-out did, for the Mods tab; 0 past the
// last: first a line per mod ("ashen-shoal: regions 24, 25; 46 flag(s), ...; 0 moved from its own number(s)"), then
// one per number moved or name that got none. *kind: 0 nothing moved, 1 moved, 2 a name that got none.
int mod_ids_status(int i, char *out, size_t cap, int *kind);

// ---- the rules alone (tests/mod_state_test.py drives them through tests/mod_state_check.c)
typedef struct {
    char mod[64];
    uint8_t kind;
    uint32_t table;
    char name[MOD_ID_NAME];
    uint32_t number;
    char other[16];   // kind 0xFF: a kind this build doesn't know, its word; the record is written back as it was
} ModIdRecord;

typedef void (*ModIdLog)(void *ctx, int kind, const char *line);
// The hand-out: mods[0..n) highest priority first with their declarations; recs (the file's records, *nrecs of them,
// room for cap) updated in place: a name with a record keeps its number while no one else holds it, the rest get their
// own number when free, else the first free one of their kind; when a kind runs out, the oldest records of mods that
// are off give theirs back. numbers[i][d] gets the number of mods[i].decls[d] (UINT32_MAX: none). 0 when out of room.
int mod_ids_assign(const ModManifest *mods, int n, ModIdRecord *recs, int *nrecs, int cap, uint32_t **numbers,
                   ModIdLog log, void *ctx);
// The labels of the mods' locations (bdat_label_of): taken[i][d] = 1 for an entry whose label's key (its 32-bit hash,
// what the game finds a location by) an entry before it has, in priority order, each with a line; every "@label:" of it
// is refused, so the later location is left out rather than shown with the other's name. 0 when out of memory (taken
// is then as it was). An entry without a number (numbers, as mod_ids_assign gives them) has no label: it takes none.
int mod_ids_labels(const ModManifest *mods, int n, uint32_t *const *numbers, uint8_t **taken, ModIdLog log, void *ctx);
// The records file: one line per record ("<kind> <table hex or -> <number> <mod> <name>"), # comments.
// *bad: the lines that are not comments and don't read as a record.
int mod_ids_parse(const char *text, size_t len, ModIdRecord *recs, int cap, int *bad);
char *mod_ids_format(const ModIdRecord *recs, int n);   // malloc'd text
