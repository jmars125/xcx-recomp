// The game's tables (game_tables.h): bdat/common.bdat and the text file of the game's language, bdat/<folder>/common_ms.bdat.
// They are the files the game has read at its start (romfs_mods_table_read).
//
// - An art (BTL_ArtsList): its words are rows of BTL_ArtsList_ms; UI is a row of MNU_IconList, whose index less one is the cell of its picture.
//   Its power and recharge by level are in BTL_PcArtsInfo, five columns each.
// - A class (CHR_ClassInfo): UI is a row of MNU_IconList too, there the index is the cell. A character's name is in DEF_PcList.
// - A hairstyle (ITM_AvatarHairList): IconID is a row of MNU_AvrIconHairList, IconNo there the cell. Its color is a row of CLR_List.
// Names of tables and columns are murmur3 hashes, as in every file of this format (version 4). A file: "BDAT", version, count, size, the
// tables' places. A table: "BDAT", 0x3004, columns, rows, the first row's id, ..., +24 the columns, +32 the rows, +36 a row's length, +40 the
// strings; the table's name is at strings + 1; a column is 3 bytes: its type and where its name is in the strings.
#include "game_tables.h"
#include "bdat_merge.h"
#include "fs.h"
#include "game_party.h"
#include "host.h"
#include "platform/platform.h"
#include "romfs_mods.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { CLASSES = 64, HAIRS = 256, COLORS = 2048, WEAPONS = 8192, ART_CELLS = 156, CLASS_CELLS = 18, FACE_CELLS = 144, TEXTS = GAME_ARTS * 3 + CLASSES + GAME_PCS };
#define T_ARTS 0xED8A5CFCu
#define T_ARTS_MS 0x7AF5D23Du
#define T_ARTS_INFO 0x579E882Du
#define T_ICONS 0xA8F92B3Cu
#define T_CLASS 0x7CFF813Bu
#define T_CLASS_MS 0xFB8ED214u
#define T_PC 0xB9F05EBBu
#define T_PC_MS 0xA7C89DCFu
#define T_WEAPONS 0x6820913Cu
#define T_HAIR 0xB81DF083u
#define T_HAIR_ICONS 0x10524A4Du
#define T_COLORS 0xAB60F3B1u

typedef struct { const uint8_t *t; size_t len; uint32_t rows, base, co, cc, ro, rl, so; } Table;
typedef struct { int at; uint8_t type; } Column;   // at -1: the table has none

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static int size_of(uint8_t type) {
    static const uint8_t size[14] = {0, 1, 2, 4, 1, 2, 4, 4, 4, 4, 1, 4, 1, 2};
    return type < 14 ? size[type] : 0;
}

static Table table(const uint8_t *f, size_t n, uint32_t name) {   // no rows: not there
    const uint32_t count = f && n >= 16 && !memcmp(f, "BDAT", 4) ? rd32(f + 8) : 0;
    for (uint32_t i = 0; i < count && 16 + 4ull * i + 4 <= n; i++) {
        const uint32_t start = rd32(f + 16 + 4ull * i);
        const uint8_t *t = f + start;
        if (start > n || n - start < 48 || memcmp(t, "BDAT", 4) || rd32(t + 4) != 0x3004) continue;
        const Table x = {t, n - start, rd32(t + 12), rd32(t + 16), rd32(t + 24), rd32(t + 8), rd32(t + 32), rd32(t + 36), rd32(t + 40)};
        if ((uint64_t)x.so + 5 <= x.len && !t[x.so] && rd32(t + x.so + 1) == name) return x;
    }
    return (Table){0};
}

static Column column(const Table *x, uint32_t name) {
    uint64_t at = 0;
    for (uint32_t c = 0; x->rows && c < x->cc && x->co + 3ull * c + 3 <= x->len; c++) {
        const uint8_t *d = x->t + x->co + 3ull * c;
        const uint64_t word = (uint64_t)x->so + (d[1] | d[2] << 8);
        const int size = size_of(d[0]);
        if (!size || at + (unsigned)size > x->rl) break;
        if (word + 4 <= x->len && rd32(x->t + word) == name) return (Column){(int)at, d[0]};
        at += (unsigned)size;
    }
    return (Column){-1, 0};
}

static int has(const Table *x, uint32_t id, Column c) {   // the row is in the table, and in the file
    return c.at >= 0 && id >= x->base && id - x->base < x->rows && x->ro + (uint64_t)(id - x->base) * x->rl + x->rl <= x->len;
}

static uint32_t cell(const Table *x, uint32_t id, Column c) {   // 0 for a row or a column there is none of
    if (!has(x, id, c)) return 0;
    const uint8_t *p = x->t + x->ro + (uint64_t)(id - x->base) * x->rl + c.at;
    return size_of(c.type) == 1 ? p[0] : size_of(c.type) == 2 ? (uint32_t)(p[0] | p[1] << 8) : rd32(p);
}

static const char *texts[TEXTS];
static int ntexts, too_long;
static const char *text(const Table *ms, uint32_t id) {   // of the column "name" of a text table, a copy; NULL: none, or an empty one
    enum { LONGEST = 600 };
    const Column c = column(ms, 0xDBAF43F0u);
    const uint64_t at = (uint64_t)ms->so + cell(ms, id, c);
    if (c.type != 7 || id < ms->base || id - ms->base >= ms->rows || at >= ms->len || ntexts == TEXTS) return NULL;
    const char *s = (const char *)ms->t + at;
    const size_t n = strnlen(s, ms->len - at > LONGEST ? LONGEST + 1 : (size_t)(ms->len - at));
    too_long += n > LONGEST;
    char *copy = n && n <= LONGEST ? malloc(n + 1) : NULL;
    if (copy) memcpy(copy, s, n), copy[n] = 0, texts[ntexts++] = copy;
    return copy;
}

static GameArt arts[GAME_ARTS];
static GameClass classes[CLASSES];
static const char *pcs[GAME_PCS];
static uint8_t weapons[WEAPONS], colors[COLORS][4];
static int16_t faces[HAIRS];   // cell + 1, 0 none

static uint32_t within(uint32_t end, const Table *x) { const uint64_t e = (uint64_t)x->base + x->rows; return e < end ? (uint32_t)e : end; }

static int read_arts(const uint8_t *f, size_t n, const Table *ms) {
    static const uint32_t power[5] = {0x4EABBEFEu, 0x90D4C259u, 0xE43D4373u, 0xC4A9730Du, 0xC0AC5880u},
                          recharge[5] = {0x7562AD88u, 0x9993216Fu, 0xBD2FC53Bu, 0x0A50365Du, 0x02162C02u};
    const Table a = table(f, n, T_ARTS), info = table(f, n, T_ARTS_INFO), icons = table(f, n, T_ICONS);
    const Column index = column(&icons, 0x077F34F0u), ui = column(&a, 0x41A318B6u), weapon = column(&a, 0x83E79816u), name = column(&a, 0x25EFA387u),
                 about = column(&a, 0x26F3523Bu), range = column(&a, 0x00CF3E60u), kind = column(&a, 0xFF8C8E73u), buff = column(&a, 0x853465F4u),
                 element = column(&a, 0x1221C4EDu), tp = column(&a, 0x226EA079u);
    int got = 0;
    for (uint32_t id = a.base ? a.base : 1; id < within(GAME_ARTS, &a); id++) {
        GameArt *to = &arts[id];
        const uint32_t w = cell(&a, id, weapon), at = cell(&icons, cell(&a, id, ui), index);
        to->weapon = (uint8_t)(w < 256 ? w : 0);
        to->ring = (w >= 1 && w <= 6) || w == 13 ? 1 : w >= 7 && w <= 12 ? 0 : 2;
        to->cell = (int16_t)(at >= 1 && at <= ART_CELLS ? (int)at - 1 : -1);
        to->kind = (uint8_t)cell(&a, id, kind), to->element = (uint8_t)cell(&a, id, element), to->buff = (uint16_t)cell(&a, id, buff);
        to->tp_cost = (int)cell(&a, id, tp);
        for (int l = 0; l < 5; l++) to->power[l] = (int)cell(&info, id, column(&info, power[l])), to->recharge[l] = (int)cell(&info, id, column(&info, recharge[l]));
        if (!to->weapon) continue;   // an empty row
        to->name = text(ms, cell(&a, id, name)), to->about = text(ms, cell(&a, id, about)), to->range = text(ms, cell(&a, id, range));
        got++;
    }
    return got;
}

static int read_classes(const uint8_t *f, size_t n, const Table *ms) {
    const Table c = table(f, n, T_CLASS), icons = table(f, n, T_ICONS);
    const Column index = column(&icons, 0x077F34F0u), ui = column(&c, 0x41A318B6u), name = column(&c, 0x25EFA387u), top = column(&c, 0xD94A52F4u),
                 ranged = column(&c, 0x8D8631DDu), melee = column(&c, 0x66CA49D3u);
    int got = 0;
    for (uint32_t id = c.base ? c.base : 1; id < within(CLASSES, &c); id++) {
        GameClass *to = &classes[id];
        const uint32_t icon = cell(&c, id, ui), at = cell(&icons, icon, index);
        to->name = text(ms, cell(&c, id, name));
        to->cell = (int16_t)(icon && has(&icons, icon, index) && at < CLASS_CELLS ? (int)at : -1);
        to->top_rank = (uint8_t)cell(&c, id, top), to->weapon[0] = (uint8_t)cell(&c, id, ranged), to->weapon[1] = (uint8_t)cell(&c, id, melee);
        got += to->there = to->name != NULL;
    }
    return got;
}

static void read_the_rest(const uint8_t *f, size_t n, const Table *pc_ms) {
    const Table pc = table(f, n, T_PC), w = table(f, n, T_WEAPONS), hair = table(f, n, T_HAIR), icons = table(f, n, T_HAIR_ICONS), c = table(f, n, T_COLORS);
    const Column name = column(&pc, 0x25EFA387u), type = column(&w, 0x56553282u), icon = column(&hair, 0x5CCE0715u), no = column(&icons, 0xFC719450u);
    const Column part[4] = {column(&c, 0xD6D7782Bu), column(&c, 0xADE175DCu), column(&c, 0xB5E8EBFDu), column(&c, 0x7FC7E87Du)};
    for (uint32_t id = pc.base; id < within(GAME_PCS, &pc); id++) pcs[id] = text(pc_ms, cell(&pc, id, name));
    for (uint32_t id = w.base; id < within(WEAPONS, &w); id++) weapons[id] = (uint8_t)cell(&w, id, type);
    for (uint32_t id = hair.base; id < within(HAIRS, &hair); id++) {
        const uint32_t at = cell(&hair, id, icon), face = cell(&icons, at, no);
        if (at && has(&icons, at, no) && face < FACE_CELLS) faces[id] = (int16_t)(face + 1);
    }
    for (uint32_t id = c.base; id < within(COLORS, &c); id++)
        for (int k = 0; k < 4; k++) colors[id][k] = (uint8_t)cell(&c, id, part[k]);
}

// The file the game has read at its start: from, the one a mod or the merge gave it, else the archive's own.
static uint8_t *file_of(const char *mount, const char *key, const char *from, size_t *n, char *why, size_t cap) {
    if (*from) {
        uint64_t got = 0;
        uint8_t *p = plat_file_read(from, &got);
        if (p && got >= 16 && !memcmp(p, "BDAT", 4)) return *n = (size_t)got, p;
        free(p);
        rt_log("game tables: the mods' copy of %s can't be read; the game's own is used", key);
    }
    return bdat_game_copy(mount, key, n, why, cap);
}

enum { NOT_YET, READ, NONE };
static int state;
static PlatMutex lock = PLAT_MUTEX_INIT;

typedef struct { char key[64], from[ROMFS_MOD_PATH_CAP]; } Source;

static void read_all(const char *mount, const Source *tables, const Source *words) {
    char why[200] = "";
    size_t n = 0, tn = 0;
    const uint64_t t0 = plat_now_ns();
    uint8_t *f = file_of(mount, tables->key, tables->from, &n, why, sizeof why), *t = f ? file_of(mount, words->key, words->from, &tn, why, sizeof why) : NULL;
    const Table arts_ms = table(t, tn, T_ARTS_MS), class_ms = table(t, tn, T_CLASS_MS), pc_ms = table(t, tn, T_PC_MS);
    const int a = f ? read_arts(f, n, &arts_ms) : 0, c = f ? read_classes(f, n, &class_ms) : 0;
    if (f) read_the_rest(f, n, &pc_ms);
    if (f && !t) rt_log("game tables: no texts (%s): no classes, and arts and characters have no names", *why ? why : "no file of texts");
    if (too_long) rt_log("game tables: %d texts of more than 600 bytes left out", too_long);
    free(f), free(t);
    __atomic_store_n(&state, a ? READ : NONE, __ATOMIC_RELEASE);
    if (a) rt_log("game tables: %d arts, %d classes and %d texts from %s in %.1f ms", a, c, ntexts, words->key, (double)(plat_now_ns() - t0) / 1e6);
    else rt_log("game tables: not read (%s): mods get no facts of arts and classes", *why ? why : "no table of arts");
}

static int ready(void) {
    int s = __atomic_load_n(&state, __ATOMIC_ACQUIRE);
    if (s != NOT_YET) return s == READ;
    plat_mutex_lock(&lock);
    // From the files the game itself has read, in its language: a mod turned on or off since then counts from the next start for both. Before
    // that, in a mod's init, there is nothing to say yet; it is asked again.
    static Source tables, words;
    static int told;
    const char *mount = romfs_mount_name();
    if (state == NOT_YET && mount && *mount && romfs_mods_table_read("bdat/common.bdat", tables.key, sizeof tables.key, tables.from, sizeof tables.from) &&
        romfs_mods_table_read("/common_ms.bdat", words.key, sizeof words.key, words.from, sizeof words.from))
        read_all(mount, &tables, &words);
    else if (state == NOT_YET && !told) told = 1, rt_log("game tables: asked for before the game has read them: no facts of arts and classes until then");
    s = state;
    plat_mutex_unlock(&lock);
    return s == READ;
}

const GameArt *game_art(int art) { return art > 0 && art < GAME_ARTS && ready() && arts[art].weapon ? &arts[art] : NULL; }
const GameClass *game_class(int cls) { return cls > 0 && cls < CLASSES && ready() && classes[cls].there ? &classes[cls] : NULL; }
const char *game_pc_name(int pc) { return pc >= 0 && pc < GAME_PCS && ready() ? pcs[pc] : NULL; }
int game_weapon_type(int weapon) { return weapon > 0 && weapon < WEAPONS && ready() ? weapons[weapon] : 0; }

int game_face(int hair, int color, int *at, uint8_t rgba[4]) {
    if (hair <= 0 || hair >= HAIRS || !ready() || !faces[hair]) return 0;
    *at = faces[hair] - 1;
    if (color > 0 && color < COLORS) memcpy(rgba, colors[color], 4);
    else memset(rgba, 128, 4);
    return 1;
}

const char *game_tables_text(int i) { return __atomic_load_n(&state, __ATOMIC_ACQUIRE) == READ && i >= 0 && i < ntexts ? texts[i] : NULL; }
uint32_t game_tables_version(void) { return __atomic_load_n(&state, __ATOMIC_ACQUIRE) == READ; }
