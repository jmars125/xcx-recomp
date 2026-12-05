// runtime/region_sets.c on its own, for tests/region_sets_test.py. The mod files are the ones have() lists, and the game's
// table lookup is played as the game does it: compare each row's region id with the wanted one, with the two hooks at
// the load of the id. Prints "ok <checks>" or a FAIL line per check that fails.
#include <stdarg.h>
#include "../runtime/region_sets.c"

static int checks, failed, logged;
#define CHECK(x) do { checks++; if (!(x)) { failed++; printf("FAIL line %d: %s\n", __LINE__, #x); } } while (0)

void rt_log(const char *fmt, ...) { (void)fmt; logged++; }

static const char *have[4];   // the files the enabled mods have
int romfs_mod_file(const char *path, char *out, size_t cap) {
    (void)out; (void)cap;
    for (int i = 0; i < 4; i++)
        if (have[i] && !strcmp(have[i], path)) return 1;
    return 0;
}

// The game's lookup (as in main+0x36c6b0 and main+0x36d320) over a table of two rows, regions 1 and 2.
static uint8_t table[2 * ROW_SIZE];
static uint64_t lookup(uint32_t want) {
    uint64_t base = (uint64_t)(uintptr_t)table;
    for (uint32_t i = 0; i < 2; i++) {
        uint64_t id = LD32(table + i * ROW_SIZE);
        id = region_set_id(want, id);
        base = region_set_row(want, base);
        if ((uint32_t)id == want) return base + i * ROW_SIZE;
    }
    return 0;
}

int main(void) {
    static uint8_t mgr[SLOTS_AT + 8];
    static Cpu cpu;
    uint32_t one = 1, two = 2, id;
    memcpy(table, &one, 4);
    memcpy(table + ROW_SIZE, &two, 4);
    uint64_t game2 = (uint64_t)(uintptr_t)(table + ROW_SIZE);

    // no set: the game's answers
    CHECK(region_set_of(24) == 24 && region_set_of(2) == 2 && region_set_of(5001) == 5001);
    CHECK(lookup(2) == game2 && lookup(24) == 0);

    // region 24 and its water, 25, share a set; 30 has one of its own; the game's zone numbers are refused
    have[0] = "gimmick/20024/arrangement_itempopdata.gimk";
    region_set_add(24, 20024);
    region_set_add(25, 20024);
    region_set_add(30, 20030);   // no file: the log says so
    CHECK(logged == 3 && region_set_of(25) == 25);   // nothing answers before the sets are published
    region_sets_publish();
    int before = logged;
    region_set_add(31, 1501);
    region_set_add(32, 0);
    region_set_add(33, 70000);
    CHECK(logged == before + 3);
    region_set_add(0, 20001);
    region_set_add(256, 20001);
    CHECK(region_set_of(24) == 24 && region_set_of(25) == 24 && region_set_of(30) == 30);
    CHECK(region_set_of(31) == 31 && region_set_of(0) == 0 && region_set_of(256) == 256);
    cpu.x[0] = 25;
    cpu.x[1] = 25;
    region_set_current(&cpu);
    CHECK(cpu.x[0] == 24 && cpu.x[1] == 25);
    region_set_enter(&cpu);
    CHECK(cpu.x[0] == 24 && cpu.x[1] == 24);

    // a set's row is its own, outside the table, whatever the table holds; game regions and 25 (never asked for) as before
    uint64_t row = lookup(24);
    CHECK(row && (row < (uint64_t)(uintptr_t)table || row >= (uint64_t)(uintptr_t)(table + sizeof table)));
    memcpy(&id, (void *)(uintptr_t)row, 4);
    CHECK(id == 24);
    CHECK(lookup(1) == (uint64_t)(uintptr_t)table && lookup(2) == game2);
    CHECK(lookup(25) == 0 && lookup(31) == 0);
    CHECK(lookup(30) && lookup(30) != row);

    // the row of an object's region: ours for 24, the game's own answer for the others
    cpu.x[0] = 0;
    region_set_found(&cpu, 24);
    CHECK(cpu.x[0] == row);
    cpu.x[0] = game2;
    region_set_found(&cpu, 2);
    CHECK(cpu.x[0] == game2);
    cpu.x[0] = 0;
    region_set_found(&cpu, 31);
    CHECK(cpu.x[0] == 0);

    // the row names the files the mods have, and only those
    CHECK(!strcmp((char *)(uintptr_t)row + 132, have[0]));
    CHECK(!LD8(row + 212) && !LD8(row + 340) && !LD8(row + 468) && !LD8(row + 4));
    float range[4];
    memcpy(range, (void *)(uintptr_t)(row + 0xc4), sizeof range);
    CHECK(range[0] == 200 && range[3] == 250);

    // a file that comes or goes counts from the next load, never while the set is loaded
    have[1] = "gimmick/20024/arrangement_tboxpopdata.gimk";
    uint32_t in = 24;
    memcpy(mgr + SLOTS_AT + 4, &in, 4);
    CHECK(region_set_load((uint64_t)(uintptr_t)mgr, 24, 7) == row && !LD8(row + 468));
    memset(mgr + SLOTS_AT, 0, 8);
    CHECK(region_set_load((uint64_t)(uintptr_t)mgr, 24, 7) == row && !strcmp((char *)(uintptr_t)row + 468, have[1]));
    have[0] = NULL;
    CHECK(region_set_load((uint64_t)(uintptr_t)mgr, 24, 7) == row && !LD8(row + 132));
    CHECK(region_set_load((uint64_t)(uintptr_t)mgr, 2, 7) == 7);

    if (!failed) printf("ok %d\n", checks);
    return failed != 0;
}
