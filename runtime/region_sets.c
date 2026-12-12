// A mod region's own set of field objects (docs/regions.md "Region sets").
//
// The field object manager (*(main+0x1d55668)) keeps a row per region from gimmick/world_info.bin: the region id, then
// a file name for each kind of object (64 bytes each, lower case). On a region change it looks the new region up by id,
// loads that row's files into one of two slots (manager+0xd4dc, +0xd4e0: the region ids loaded) and stamps every object
// with the row's region id. Collection points spawn while the current region is the one they are stamped with. A region
// without a row loads nothing and keeps the last two sets.
// Every far region but 80, 90 and 100 (rows of the game's own) is without one.
//
// The manager holds 32 rows and the game fills 31; its loader has no bounds check. So a mod region's row never goes
// into the table: it is kept here. The functions that load and free a set (main+0x36c6b0, main+0x36d320) are told that
// their first row matches and where the row is; the field object code's calls of the row lookup (main+0x36ca00) get it
// from region_set_found. That lookup's other callers (the field's script, effects, sounds) are not told of it.
#include "region_sets.h"
#include "bdat_merge.h"
#include "host.h"
#include "mod_ids.h"
#include "romfs_mods.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define ROW_SIZE 0x654u                  // the table's row
#define ROW_PATH 64u
#define SLOTS_AT 0xd4dcu                 // the manager's two loaded region ids
#define ITEM_RANGES 0xc4u                // after the collection points' name: four distances, the continents' values
#define SET_FIRST MOD_SET_FIRST          // set numbers the game's own zones never use
#define SET_LAST MOD_SET_LAST

// The kinds a mod's set can hold and where a row names their file. Enemies need tables of their own and pools sized
// from the game's rows (main+0x37f530), so they are not among them.
// magic: its label section's, for the empty base a mod's JSON records go on when no mod ships the file whole.
static const struct { uint16_t at; const char *file; char magic[5]; } KINDS[] = {
    {132, "arrangement_itempopdata.gimk", "GMIP"},
    {212, "arrangement_locationdata.gimk", "GMLD"},
    {340, "arrangement_sepopdata.gimk", "SEPO"},
    {468, "arrangement_tboxpopdata.gimk", "TBOX"},
};

static uint16_t set_number[256];         // region id -> its set's number, 0: none
static uint8_t set_region[256];          // region id -> the set's first region
static uint8_t *set_row[256];            // a set's first region -> its row
static int any_set;

// How many files the row names.
static int row_fill(uint32_t id) {
    uint8_t *row = set_row[id];
    int files = 0;
    const float ranges[4] = {200, 200, 250, 250};
    for (size_t k = 0; k < sizeof KINDS / sizeof *KINDS; k++) {
        char path[ROW_PATH] = "";
        snprintf(path, sizeof path, "gimmick/%u/%s", set_number[id], KINDS[k].file);
        if (romfs_mod_file(path, NULL, 0)) files++;
        else memset(path, 0, sizeof path);
        memcpy(row + KINDS[k].at, path, sizeof path);
    }
    memcpy(row + ITEM_RANGES, ranges, sizeof ranges);
    return files;
}

void region_set_add(uint32_t id, uint32_t set, const char *name) {
    if (!id || id > 255 || set_number[id]) return;
    if (set < SET_FIRST || set > SET_LAST) {
        rt_log("regions: FLD_RegionSet%u names set %u; a set's number is from %u to %u: not used", id, set, SET_FIRST,
               SET_LAST);
        return;
    }
    char mod[65], its[MOD_ID_NAME];
    if (!name && mod_ids_set_of(set, mod, sizeof mod, its, sizeof its)) {   // no mod has files in gimmick/<set>/
        rt_log("regions: FLD_RegionSet%u names set %u, which was given to %s's set \"%s\": not used (name the region's "
               "set in mod.json)", id, set, mod, its);
        return;
    }
    uint32_t first = id;
    for (uint32_t i = 1; i < 256 && first == id; i++)
        if (set_number[i] == set) first = set_region[i];
    if (first == id) {
        uint8_t *row = calloc(1, ROW_SIZE);
        if (!row) {
            rt_log("regions: no memory for region %u's field objects: not used", id);
            return;
        }
        memcpy(row, &id, sizeof id);
        set_row[id] = row;
    }
    set_region[id] = (uint8_t)first;
    set_number[id] = (uint16_t)set;
    char at[140];   // the folder its mod has them in
    if (name) snprintf(at, sizeof at, "gimmick/@%s (set %u)", name, set);
    else snprintf(at, sizeof at, "gimmick/%u", set);
    if (first == id && !row_fill(id)) rt_log("regions: no enabled mod has a file for region %u in %s", id, at);
    else if (first == id) rt_log("regions: region %u has its own field objects, %s", id, at);
    else rt_log("regions: region %u shares region %u's field objects, %s", id, first, at);
}

// The empty base of a set's placement file (gimmick/<set>/arrangement_<kind>.gimk, a set some region names, one of the
// kinds above): the game has no copy, so a mod's JSON records for it are combined onto this
// (bdat_merge_add_gimk_base). NULL for any other key.
uint8_t *region_sets_gimk_base(const char *key, size_t *n) {
    if (!key || !__atomic_load_n(&any_set, __ATOMIC_ACQUIRE)) return NULL;
    const char *p;
    uint32_t set = mod_set_of_key(key, &p);
    if (!set) return NULL;
    int named = 0;
    for (uint32_t i = 1; i < 256 && !named; i++) named = set_number[i] == set;
    for (size_t k = 0; named && k < sizeof KINDS / sizeof *KINDS; k++)
        if (!strcmp(p + 1, KINDS[k].file)) return bdat_gimk_empty(KINDS[k].magic, n);
    return NULL;
}

void region_sets_publish(void) {
    int any = 0;
    for (uint32_t i = 1; i < 256; i++) any |= set_row[i] != NULL;
    __atomic_store_n(&any_set, any, __ATOMIC_RELEASE);
    if (any) bdat_merge_add_gimk_base(region_sets_gimk_base);
}

uint32_t region_set_of(uint32_t id) {
    if (!__atomic_load_n(&any_set, __ATOMIC_ACQUIRE) || id > 255 || !set_region[id]) return id;
    return set_region[id];
}

static uint8_t *row_of(uint64_t want) {
    uint32_t id = (uint32_t)want;
    return __atomic_load_n(&any_set, __ATOMIC_ACQUIRE) && id < 256 ? set_row[id] : NULL;
}

void region_set_enter(Cpu *c) { c->x[1] = region_set_of((uint32_t)c->x[1]); }
void region_set_current(Cpu *c) { c->x[0] = region_set_of((uint32_t)c->x[0]); }

void region_set_found(Cpu *c, uint64_t region) {
    uint8_t *row = row_of(region);
    if (row) c->x[0] = (uint64_t)(uintptr_t)row;
}

uint64_t region_set_id(uint64_t want, uint64_t row_id) { return row_of(want) ? (uint32_t)want : row_id; }

uint64_t region_set_row(uint64_t want, uint64_t base) {
    uint8_t *row = row_of(want);
    return row ? (uint64_t)(uintptr_t)row : base;
}

uint64_t region_set_load(uint64_t mgr, uint64_t want, uint64_t base) {
    uint8_t *row = row_of(want);
    if (!row) return base;
    uint32_t id = (uint32_t)want;
    if (LD32(mgr + SLOTS_AT) != id && LD32(mgr + SLOTS_AT + 4) != id) row_fill(id);
    return (uint64_t)(uintptr_t)row;
}
