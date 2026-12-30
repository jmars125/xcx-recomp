// Collectibles of mods in the item box (docs/mod-state.md, "Collectibles").
//
// The game keeps collectibles (item type 27, ITM_CollectList rows) in one list of the inventory: 300 entries of 12
// bytes inside the game data (+0x6FF60), one entry per kind held. The game's own 300 kinds fill it, so a player who
// holds one of each has no room for a mod's collectible. The inventory finds each item list through a 40-byte record
// (main+0x13b6c8, main+0x13c210): begin and end pointers, a flag, a counter pointer, then the capacity, the entry
// size and the stack limit. So the list can be longer than the game data's block: this file points the collectible
// list at an array of its own with room for the enabled mods' collectibles, and keeps both stores the game and the
// mods have in step with it every present:
// - the game data's block gets the entries of rows no enabled mod names (the game's, and any a mod's mod.json leaves
//   out), each in its own slot: the save the game writes holds the same entries it would without mods;
// - the mod state gets each named mod row held, by its name (MOD_COLLECT_HELD "<name>" = the count, MOD_COLLECT_HELD_B
//   and _C "<name>" = the entry's other two words), under its mod's values: the save stays the game's, the mod's
//   items travel beside it.
// When the game sets the list back to its block (a load or a New Game does), or the block changes under the array
// (a load into the game data while the list pointed elsewhere), the array is made again from the block and the mod
// state. Mods switched on or off while the game runs change it at the next load (at once while it has no room for
// mods yet: the switch is a change of the mod state, as a load is). Nothing happens while no enabled mod names a
// collectible row.
//
// Entries: word 0 = id (bits 0-12) | item type (13-18) | count (19-26) | two marks (27-28), kept
// with the count here; words 1 and 2 are kept as the game wrote them.
// A mod row's entry is made again from its count and words 1 and 2: bits 29-31 of word 0 are not kept for it.
//
// This runs on the thread that presents frames (runtime/boot.c rt_frame_presented), while the game thread owns the
// list. Its writes are a change of the record's begin, end and capacity right after a load (the game is not adding
// items then), and, in a frame an item changed, the block's changed entries, each only while the block still holds
// what this file last wrote there (a load writing the block stops it). A save the game writes in the frame an item
// changes holds the block of the frame before; the next save holds the change.
#include "mod_state.h"
#include "cpu.h"
#include "host.h"
#include "platform/platform.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define MAIN_BASE 0x7000000000ull
#define INVENTORY_SLOT (MAIN_BASE + 0x1d55b58ull)   // *(this) + 0x10 = the inventory (fld.addItem, main+0x13f594)
#define GAMEDATA_PTR (MAIN_BASE + 0x1DC1408ull)     // the game data object (null until a save is loaded)
#define INV_RECORDS 8u                              // the inventory's item list records start here, 40 bytes each
#define LIST_COLLECT 9u                             // type 27 -> list 9 (the type table at main+0x17efaf8)
#define REC_BEGIN 0x00u
#define REC_END 0x08u
#define REC_CAP 0x20u                               // u16 capacity, then u16 entry size, u32 stack limit
#define GD_COLLECT 0x6FF60u                         // the game data's block of the list
#define GAME_SLOTS 300u
#define ENTRY 12u
#define MAX_MOD 2048u                               // mod collectibles the array has room for
#define MAX_ROW 0x1fffu                             // the highest row an entry's id bits hold
#define MAX_COUNT 0xffu                             // the most an entry's count holds; bits 27 and 28 are marks
#define ITEM_TYPE 27u
#define LOAD_WAIT_MS 10000u                         // how long a load may take to put the game's list back
#define HELD_LOGS 64u                               // log lines of held counts

static uint8_t *arr;                      // the longer list (guest-visible: guest addresses are host addresses)
static uint32_t arr_n;                    // its entries in use as the list's capacity
static uint8_t shadow[GAME_SLOTS * ENTRY];   // the block as this file last left it
static int made;                          // the list was pointed at the array (and not seen reset since)
static uint64_t built_gd;
static uint32_t built_loads, built_switches;
static uint64_t load_wait_ms;             // when the wait for the game's list after a load began (0: no wait)
static ModCollectRow *rows;               // MAX_MOD, made at the first rebuild a mod names collectibles in
static int nrows;
static uint32_t (*last)[3];               // per row: count, word 1, word 2 as last put in the mod state
static int16_t *row_index;                // MAX_ROW + 1: a row's index in rows, -1 for none
static uint32_t held_logs;

static uint64_t record(void) {
    uint64_t obj = LD64(INVENTORY_SLOT);
    return obj ? obj + 0x10 + INV_RECORDS + LIST_COLLECT * 40 : 0;
}

static int row_cmp(const void *a, const void *b) {
    const ModCollectRow *x = a, *y = b;
    int c = strcmp(x->owner, y->owner);
    return c ? c : strcmp(x->name, y->name);
}

// Mods switched on or off while the game runs: a mod switched back on brings back the values it had when it went off,
// so last[] takes the mod state's values again and the next sync writes the box's own where they differ. A mod still
// off keeps its last[] (its values are not written while it is off).
static void refresh_last(void) {
    ModCollectRow *now = malloc(MAX_MOD * sizeof *now);
    if (!now) return;
    int n = mod_collect_rows(now, (int)MAX_MOD);
    for (int r = 0; r < nrows; r++) {
        const ModCollectRow *f = n ? bsearch(&rows[r], now, (size_t)n, sizeof *now, row_cmp) : NULL;
        if (f && rows[r].row <= MAX_ROW) memcpy(last[r], f->held, sizeof last[r]);
    }
    free(now);
}

static void held_name(char *out, size_t cap, int r, int k) {
    static const char *const prefix[3] = {MOD_COLLECT_HELD, MOD_COLLECT_HELD_B, MOD_COLLECT_HELD_C};
    snprintf(out, cap, "%s%s", prefix[k], rows[r].name);
}

// The array from the block and the mod state; the list pointed at it. The block's entries keep their slots. A named
// mod row the block holds (a save played before this file gave it room) moves to the mod state when the mod state
// holds none of it; otherwise the mod state's count stands and the block's entry goes.
static void rebuild(uint64_t gd, uint64_t rec) {
    int total = mod_collect_rows(NULL, 0);
    if (!total) {   // no mod names a collectible: the game's list stays as it is
        nrows = 0;
        return;
    }
    if (!rows) {
        rows = calloc(MAX_MOD, sizeof *rows);
        last = calloc(MAX_MOD, sizeof *last);
        row_index = malloc((MAX_ROW + 1) * sizeof *row_index);
        if (!rows || !last || !row_index) {
            rt_log("collect box: out of memory; mods' collectibles get no room in the item box");
            free(rows), free(last), free(row_index);
            rows = NULL, last = NULL, row_index = NULL;
            nrows = 0;
            return;
        }
        arr = mem_kernel_alloc((GAME_SLOTS + MAX_MOD) * ENTRY, 16);   // the kernel region's: made once, kept
    }
    static int said_many, said_high, said_moved;
    if (total > (int)MAX_MOD && !said_many++)
        rt_log("collect box: the enabled mods name %d collectibles; %u of them get room in the item box, the rest "
               "(past %u in the mods' order) are not kept", total, MAX_MOD, MAX_MOD);
    nrows = mod_collect_rows(rows, (int)MAX_MOD);
    if (!nrows) return;
    uint8_t *block = (uint8_t *)(uintptr_t)(gd + GD_COLLECT);
    arr_n = GAME_SLOTS + (uint32_t)nrows;
    memset(arr, 0, arr_n * ENTRY);
    memset(row_index, 0xff, (MAX_ROW + 1) * sizeof *row_index);
    for (int r = 0; r < nrows; r++) {
        memcpy(last[r], rows[r].held, sizeof last[r]);
        if (rows[r].row > MAX_ROW) {   // no entry can hold it: never in the box, its stored values left alone
            memset(last[r], 0, sizeof last[r]);
            if (!said_high++)
                rt_log("collect box: %s's collectible \"%s\" is row %u, past the %u an item entry holds: it gets no "
                       "room in the item box", rows[r].owner, rows[r].name, rows[r].row, MAX_ROW);
            continue;
        }
        if (row_index[rows[r].row] < 0) row_index[rows[r].row] = (int16_t)r;
    }
    // The block's entries keep their slots. A named row in it (play while the mod was off, or from before it named
    // the row) moves to the mod state now, added to what that holds, and leaves the block in the same step, so no
    // save holds it twice.
    for (uint32_t i = 0; i < GAME_SLOTS; i++) {
        uint8_t *e = block + i * ENTRY;
        uint32_t w = LD32(e), id = w & MAX_ROW;
        int r = w && id > MOD_COLLECT_GAME_ROWS ? row_index[id] : -1;
        if (r < 0) {
            memcpy(arr + i * ENTRY, e, ENTRY);
            continue;
        }
        uint32_t add = (w >> 19) & 0x3ff, *h = rows[r].held;
        // Two counts of up to 255 each: the sum ends at 255, so it never runs into the marks above it ("junk")
        const uint32_t sum = (h[0] & MAX_COUNT) + (add & MAX_COUNT);
        h[0] = (sum > MAX_COUNT ? MAX_COUNT : sum) | ((h[0] | add) & 0x3ff & ~MAX_COUNT);
        if (!h[1] && !h[2]) h[1] = LD32(e + 4), h[2] = LD32(e + 8);
        for (int k = 0; k < 3; k++) {
            char n[128];
            held_name(n, sizeof n, r, k);
            mod_state_set_value(rows[r].owner, n, h[k]);
        }
        memcpy(last[r], h, sizeof last[r]);
        memset(e, 0, ENTRY);
        if (said_moved++ < 8)
            rt_log("collect box: %s's collectible \"%s\": %u moved from the save's own list to the mod state (%u held)",
                   rows[r].owner, rows[r].name, add, h[0]);
    }
    memcpy(shadow, block, sizeof shadow);
    uint32_t slot = GAME_SLOTS, mods = 0;   // the mods' rows past the game's 300 slots: the game's stay below
    for (int r = 0; r < nrows; r++) {
        if (!rows[r].held[0] || rows[r].row > MAX_ROW) continue;
        if (slot >= arr_n) break;   // cannot happen: arr_n leaves a slot for each row
        uint8_t *e = arr + slot++ * ENTRY;
        ST32(e, rows[r].row | ITEM_TYPE << 13 | (rows[r].held[0] & 0x3ff) << 19);
        ST32(e + 4, rows[r].held[1]);
        ST32(e + 8, rows[r].held[2]);
        mods++;
    }
    ST64(rec + REC_BEGIN, (uint64_t)(uintptr_t)arr);
    ST64(rec + REC_END, (uint64_t)(uintptr_t)(arr + arr_n * ENTRY));
    ST16(rec + REC_CAP, arr_n);
    made = 1;
    built_gd = gd;
    built_loads = mod_state_loads();
    built_switches = mod_state_switches();
    load_wait_ms = 0;
    rt_log("collect box: the collectible list has room for %u (the game's %u + %d of mods), %u mod collectible(s) held",
           arr_n, GAME_SLOTS, nrows, mods);
}

// Every present while the list is the array: the game's rows (and rows no enabled mod names, as the game keeps them
// without this file) to the block, in their own slots while those are below 300 and else in the block's free ones;
// the mods' named rows to the mod state. Only the block's entries that changed are written, and only while the block
// is as this file left it: a load writing the block stops it, and the next present makes the array again.
static void sync(uint64_t gd) {
    uint8_t img[GAME_SLOTS * ENTRY];
    uint32_t seen[MAX_MOD / 32] = {0}, free_slot = 0;
    static int said_full;
    memset(img, 0, sizeof img);
    for (int pass = 0; pass < 2; pass++)   // the slots below 300 first, so the entries there keep them
        for (uint32_t i = pass ? GAME_SLOTS : 0; i < (pass ? arr_n : GAME_SLOTS); i++) {
            const uint8_t *e = arr + i * ENTRY;
            uint32_t w = LD32(e), id = w & MAX_ROW;
            if (!w) continue;
            int r = id > MOD_COLLECT_GAME_ROWS ? row_index[id] : -1;
            if (r < 0) {
                if (!pass) {
                    memcpy(img + i * ENTRY, e, ENTRY);
                    continue;
                }
                while (free_slot < GAME_SLOTS && LD32(img + free_slot * ENTRY)) free_slot++;
                if (free_slot < GAME_SLOTS) memcpy(img + free_slot++ * ENTRY, e, ENTRY);
                else if (!said_full++)   // only rows of mods past the game's 300 kinds: the game would hold none
                    rt_log("collect box: row %u has no room in the save's list (300 kinds held): not kept", id);
                continue;
            }
            seen[r / 32] |= 1u << (r % 32);
            uint32_t v[3] = {(w >> 19) & 0x3ff, LD32(e + 4), LD32(e + 8)};
            for (int k = 0; k < 3; k++)
                if (v[k] != last[r][k]) {
                    char n[128];
                    held_name(n, sizeof n, r, k);
                    mod_state_set_value(rows[r].owner, n, v[k]);
                    if (!k && held_logs++ < HELD_LOGS)   // a pickup, sale or use: rare
                        rt_log("collect box: %s %s: %u held (row %u)", rows[r].owner, n, v[0], id);
                    last[r][k] = v[k];
                }
        }
    for (int r = 0; r < nrows; r++)   // a mod row no longer held: sold, used, given
        if (!(seen[r / 32] & 1u << (r % 32)) && last[r][0]) {
            char n[128];
            held_name(n, sizeof n, r, 0);
            mod_state_set_value(rows[r].owner, n, 0);
            if (held_logs++ < HELD_LOGS) rt_log("collect box: %s %s: none held", rows[r].owner, n);
            last[r][0] = 0;
        }
    uint8_t *block = (uint8_t *)(uintptr_t)(gd + GD_COLLECT);
    for (uint32_t i = 0; i < GAME_SLOTS; i++) {
        uint8_t *b = block + i * ENTRY, *s = shadow + i * ENTRY;
        const uint8_t *m = img + i * ENTRY;
        if (!memcmp(b, m, ENTRY)) continue;
        if (memcmp(b, s, ENTRY)) return;   // the block changed under the array: made again at the next present
        memcpy(b, m, ENTRY);
        memcpy(s, m, ENTRY);
    }
}

void collect_box_update(void) {
    if (!mod_state_on()) return;
    uint64_t gd = LD64(GAMEDATA_PTR), rec = record();
    if (!gd || !rec) return;
    uint64_t begin = LD64(rec + REC_BEGIN), block = gd + GD_COLLECT;
    uint32_t loads = mod_state_loads();
    if (begin == block) {   // the game's own list: a load or a New Game set it
        // once per game data and mod state (they change with a load, a New Game, or mods switched on or off), and
        // whenever the game put its own list back after this file had made the array (a load of the same save
        // into the same game data changes neither)
        static uint64_t tried_gd;
        static uint32_t tried_loads;
        static int reset;
        if (made) reset = 1, made = 0;
        if ((!reset && gd == tried_gd && loads == tried_loads) || !mod_state_current()) return;
        tried_gd = gd, tried_loads = loads, reset = 0;
        rebuild(gd, rec);
        return;
    }
    if (!arr || begin != (uint64_t)(uintptr_t)arr) return;   // not a list this file made
    if (gd != built_gd || memcmp((const void *)(uintptr_t)block, shadow, sizeof shadow)) {
        if (mod_state_current()) rebuild(gd, rec);   // a load into the game data that left the record as it was
        return;
    }
    // The mod state changed while the game kept its list and block. Mods switched on or off while the game runs: the
    // box keeps its rows until the next load; a mod switched off keeps its values as they were, and one switched back
    // on gets the box's. A load: the state is already the next save's while the game has not yet put its own list
    // back, so nothing is written until it does (or the block changes); a load that does neither within LOAD_WAIT_MS
    // makes the array again.
    if (loads != built_loads) {
        uint32_t switches = mod_state_switches();
        if (loads - built_loads != switches - built_switches) {   // a load among them (each switch bumps both)
            uint64_t now = plat_now_ms();
            if (!load_wait_ms) load_wait_ms = now ? now : 1;
            if (now - load_wait_ms >= LOAD_WAIT_MS && mod_state_current()) rebuild(gd, rec);
            return;
        }
        built_loads = loads, built_switches = switches, load_wait_ms = 0;
        refresh_last();
    }
    sync(gd);
}
