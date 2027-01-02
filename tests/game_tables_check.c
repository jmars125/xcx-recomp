// runtime/game_tables.c on the made-up files of tests/game_tables_test.py: argv[1] a folder with common.bdat and <language folder>.bdat,
// argv[2] the folder of the game's language. Says all it read, one line each, then reads damaged copies that end at a page nobody may touch.
#include "../runtime/game_tables.c"
#include <stdarg.h>
#ifdef _WIN32
#include <windows.h>
#else
#include <sys/mman.h>
#endif
#include "plat_mutex_check.h"

static const char *dir, *language, *mount = "";
static int reads, modded;
void rt_log(const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt), printf("log: "), vprintf(fmt, ap), puts(""), va_end(ap);
}
const char *romfs_mount_name(void) { return mount; }
uint64_t plat_now_ns(void) { return 0; }
static int opened;   // what the game has read of the two
int romfs_mods_table_read(const char *tail, char *key, size_t key_cap, char *from, size_t cap) {
    const int text = !strcmp(tail, "/common_ms.bdat");
    if (opened <= text) return 0;
    if (text) snprintf(key, key_cap, "bdat/%s/common_ms.bdat", language);
    else snprintf(key, key_cap, "%s", tail);
    snprintf(from, cap, "%s%s", modded && !text ? dir : "", modded && !text ? "/mod.bdat" : "");   // a mod's copy of common.bdat
    return 1;
}
uint8_t *plat_file_read(const char *path, uint64_t *size) {
    FILE *f = fopen(path, "rb");
    uint8_t *p = f ? malloc(1 << 20) : NULL;
    if (p) *size = fread(p, 1, 1 << 20, f);
    if (f) fclose(f);
    return p;
}
uint8_t *bdat_game_copy(const char *m, const char *key, size_t *n, char *why, size_t cap) {
    char path[512], folder[16] = "";
    uint64_t got = 0;
    reads++;
    if (sscanf(key, "bdat/%15[a-z]/common_ms.bdat", folder) != 1) snprintf(folder, sizeof folder, "common");
    snprintf(path, sizeof path, "%s/%s.bdat", dir, folder);
    uint8_t *p = strcmp(m, "rom") ? NULL : plat_file_read(path, &got);
    if (!p) snprintf(why, cap, "no %s", key);
    return *n = (size_t)got, p;
}

// n bytes that end where a page begins that can't be read
static uint8_t *at_the_edge(size_t n) {
    const size_t room = (n + 0xffff) & ~(size_t)0xffff;
#ifdef _WIN32
    DWORD old;
    uint8_t *p = VirtualAlloc(NULL, room + 0x10000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE);
    if (!p || !VirtualProtect(p + room, 0x10000, PAGE_NOACCESS, &old)) exit(3);
#else
    uint8_t *p = mmap(NULL, room + 0x10000, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
    if (p == MAP_FAILED || mprotect(p + room, 0x10000, PROT_NONE)) exit(3);
#endif
    return p + room - n;
}

static uint32_t rnd(void) { static uint32_t x = 2463534242u; return x ^= x << 13, x ^= x >> 17, x ^= x << 5; }
static const char *or_none(const char *s) { return s ? s : "-"; }

static void damaged(const char *name, int rounds) {
    char path[512];
    uint64_t n = 0;
    snprintf(path, sizeof path, "%s/%s", dir, name);
    uint8_t *whole = plat_file_read(path, &n), *p = at_the_edge((size_t)n);
    for (int i = 0; i < rounds; i++) {
        const size_t cut = i % 3 ? 0 : rnd() % n;   // a third of them short: moved so that they end at the edge too
        memcpy(p + cut, whole, n - cut);
        for (uint32_t k = rnd() % 6; k--;) {
            const size_t at = rnd() % (n - cut);
            if (rnd() & 1) p[cut + at] = (uint8_t)rnd();
            else if (at + 4 <= n - cut) { const uint32_t v = rnd() % 3 ? (uint32_t)n - rnd() % 64 : 0xffffffffu - rnd() % 64; memcpy(p + cut + at, &v, 4); }
        }
        const Table ms[3] = {table(p + cut, n - cut, T_ARTS_MS), table(p + cut, n - cut, T_CLASS_MS), table(p + cut, n - cut, T_PC_MS)};
        read_arts(p + cut, n - cut, &ms[0]), read_classes(p + cut, n - cut, &ms[1]), read_the_rest(p + cut, n - cut, &ms[2]);
        for (int t = 0; t < ntexts; t++) free((void *)texts[t]);
        ntexts = 0;
    }
    free(whole);
}

int main(int argc, char **argv) {
    setvbuf(stdout, NULL, _IONBF, 0);
    if (argc < 4) return 2;
    dir = argv[1], language = argv[2], modded = !strcmp(argv[3], "mod");
    if (!strcmp(argv[3], "damage")) return damaged("both.bdat", 20000), puts("damage done"), 0;
    // before the archive is there and the game has read both files nothing is read, and it is asked again
    for (opened = 0; opened < 3; opened++, mount = "rom") printf("early: %d %d %u\n", opened < 2 ? game_art(5) != NULL : 0, reads, game_tables_version());
    for (int i = -1; i < 300; i++) {
        const GameArt *a = game_art(i);
        if (!a) continue;
        printf("art %d: %s|%s|%s tp %d buff %d weapon %d kind %d element %d cell %d ring %d", i, or_none(a->name), or_none(a->about), or_none(a->range), a->tp_cost, a->buff, a->weapon,
               a->kind, a->element, a->cell, a->ring);
        for (int l = 0; l < 5; l++) printf(" %d/%d", a->power[l], a->recharge[l]);
        puts("");
    }
    for (int i = -1; i < 100; i++) {
        const GameClass *c = game_class(i);
        if (c) printf("class %d: %s cell %d rank %d weapons %d %d\n", i, c->name, c->cell, c->top_rank, c->weapon[0], c->weapon[1]);
    }
    for (int i = -1; i < 40; i++)
        if (game_pc_name(i)) printf("pc %d: %s\n", i, game_pc_name(i));
    for (int i = -1; i < 9000; i++)
        if (game_weapon_type(i)) printf("weapon %d: %d\n", i, game_weapon_type(i));
    for (int i = -1; i < 300; i++) {
        int at;
        uint8_t c[4], plain[4];
        if (game_face(i, 2, &at, c) && game_face(i, 9999, &at, plain)) printf("face %d: %d color %d %d %d %d, %d\n", i, at, c[0], c[1], c[2], c[3], plain[0]);
    }
    int n = 0;
    while (game_tables_text(n)) n++;
    printf("texts: %d, version %u, reads %d\n", n, game_tables_version(), reads);
    return 0;
}
