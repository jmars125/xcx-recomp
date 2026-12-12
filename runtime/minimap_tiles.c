// Minimap and map screen pictures for mods (docs/regions.md, "The minimap's picture"): the field minimap and the field
// map screen draw a mod's own tiles, past the game's world map too. The minimap_* names (and the profile's
// minimap-tiles folder) cover both grids.
//
// The field minimap (MNU_MapInfo row 4, level_name "minimap01"; on foot, in a Skell and in flight alike) draws 256 x
// 256 pixel tiles of 2 m: the tile under a spot is column (x + 9984) / 512, row (z + 9984) / 512, from a fixed corner
// whatever the grid's size, and its picture is ui/image/minimap01_<col><row>.wilay ("%02d%02d"). ui/seg/minimap01.seg
// says which cells have a picture (the game's grid is 39 x 39, with 512 of them); the game asks for a cell's file only
// when the cell is inside that grid and flagged, so a spot past the game's world map gets an empty minimap. The field
// map screen (Y; row 1, "map01") is the same kind of grid: tiles of 4.866 m a pixel (1245.7 m a tile) from the fixed
// corner (-14948, -13703), 24 x 22 cells, all flagged. Its scrolling stops at the grid's edge, so a wider grid lets it
// reach the land past Mira; an unflagged cell is drawn as an empty background.
//
// A mod ships its tiles as BC7 DDS files with all their mips, outside its RomFS (the game never reads them):
//   <mod>/minimap/<col>_<row>.dds      (decimal column and row of the minimap's grid; 256 x 256, as the game's tiles)
//   <mod>/mapscreen/<col>_<row>.dds    (the same for the map screen's grid)
// Each grid is served on its own. When an enabled mod has tiles for it, this serves the grid grown to the largest
// column and row a tile needs (the game's cells keep their flags at their own column and row; a mod tile's cell is
// flagged) and, for each such cell, a picture file built from a game tile's header with the mod's blocks as its
// texture: nothing of the game's is shipped, and nothing is encoded here. A cell two mods ship belongs to the higher
// mod (romfs-enabled.txt, the top line first); a mod tile over a game cell replaces the game's picture. Without mod
// tiles nothing is claimed and the game reads its own files. A cell a served grid flagged always has a file (the game
// stops on a flagged cell with none): when its tile can't be built, or the mods changed after the game read the grid,
// it gets a blank tile (Grid.flagged).
//
// Limits: rows stay under 100 and columns under 1000 (a name of more digits on both would be two cells' name), so the
// minimap's grid reaches about 41 km south of Mira's center and about 500 km east of it, the map screen's about 110 km
// south and 1200 km east; nothing covers the north edge (z below -9984 on the minimap, -13703 on the map screen: a row
// can't be negative) or the west edge.
#include "minimap_tiles.h"
#include "nvn_tex.h"
#ifndef MINIMAP_TILES_CORE_ONLY
#include "tex.h"
#else   // the core alone (tests/minimap_tiles_check.c) without the Vulkan headers tex.h brings
int nvn_swizzle(const nvn_texdesc *d, unsigned level, unsigned layer, const void *src_linear, size_t src_pitch,
                void *dst_storage);
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

#define PAGE 0x1000u
#define FMT_BC7 77
#define SEG_HEAD 32u
#define MAX_SIDE 4096u
#define MAX_MIPS 13u

static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static size_t pad4(size_t n) { return (n + 3) & ~(size_t)3; }

int minimap_seg_parse(const uint8_t *d, size_t n, MinimapSeg *s) {
    memset(s, 0, sizeof *s);
    size_t at = 0;
    for (int k = 0; at < n; k++) {
        if (k == MINIMAP_SEG_LAYERS || n < SEG_HEAD || at > n - SEG_HEAD) return -1;
        uint32_t tw = rd32(d + at), th = rd32(d + at + 4), cols = rd32(d + at + 8), rows = rd32(d + at + 12);
        if (!tw || !th || !cols || !rows || cols > 4096 || rows > 4096) return -1;
        if (k && (cols != s->cols || rows != s->rows)) return -1;
        s->tw = tw, s->th = th, s->cols = cols, s->rows = rows;
        s->layer[k] = at;
        s->layers = k + 1;
        at = pad4(at + SEG_HEAD + (size_t)cols * rows);
    }
    return s->layers && at == n ? 0 : -1;
}

uint8_t *minimap_seg_grow(const uint8_t *src, size_t n, uint32_t cols, uint32_t rows, const uint32_t *cols_rows,
                          int ncells, size_t *out_n) {
    MinimapSeg s;
    if (minimap_seg_parse(src, n, &s)) return NULL;
    if (cols < s.cols) cols = s.cols;
    if (rows < s.rows) rows = s.rows;
    size_t lay = pad4(SEG_HEAD + (size_t)cols * rows), on = (size_t)s.layers * lay;
    uint8_t *o = calloc(1, on);
    if (!o) return NULL;
    for (int k = 0; k < s.layers; k++) {
        uint8_t *l = o + (size_t)k * lay;
        const uint8_t *f = src + s.layer[k];
        memcpy(l, f, SEG_HEAD);
        wr32(l + 8, cols);
        wr32(l + 12, rows);
        for (uint32_t r = 0; r < s.rows; r++)
            memcpy(l + SEG_HEAD + (size_t)r * cols, f + SEG_HEAD + (size_t)r * s.cols, s.cols);
    }
    for (int i = 0; i < ncells; i++) {
        uint32_t c = cols_rows[2 * i], r = cols_rows[2 * i + 1];
        if (c >= cols || r >= rows) {
            free(o);
            return NULL;
        }
        o[SEG_HEAD + (size_t)r * cols + c] = 1;
    }
    *out_n = on;
    return o;
}

static size_t mip_bytes(uint32_t w, uint32_t h, uint32_t m) {
    uint32_t mw = w >> m ? w >> m : 1, mh = h >> m ? h >> m : 1;
    return (size_t)((mw + 3) / 4) * ((mh + 3) / 4) * 16;
}

int minimap_tile_dds(const uint8_t *d, size_t n, uint32_t w, uint32_t h, uint32_t mips, const uint8_t **mip) {
    if (n < 128 || memcmp(d, "DDS ", 4)) return -1;
    if (rd32(d + 12) != h || rd32(d + 16) != w) return -2;
    uint32_t has = rd32(d + 28), off = 128;
    if (!has) has = 1;
    if (!memcmp(d + 84, "DX10", 4)) {
        if (n < 148) return -1;
        uint32_t g = rd32(d + 128);
        if (g != 98 && g != 99) return -3;   // DXGI_FORMAT_BC7_UNORM(_SRGB)
        off = 148;
    } else if (memcmp(d + 84, "BC7U", 4)) {
        return -3;
    }
    if (has < mips) return -4;
    size_t at = off;
    for (uint32_t m = 0; m < mips; m++) {
        size_t sz = mip_bytes(w, h, m);
        if (at + sz > n) return -4;
        if (mip) mip[m] = d + at;
        at += sz;
    }
    return 0;
}

int minimap_tile_info(const uint8_t *t, size_t n, uint32_t *w, uint32_t *h, uint32_t *mips) {
    if (n < 3 * PAGE || n % PAGE || memcmp(t, "LAHD", 4) || memcmp(t + n - 4, "LBIM", 4)) return 0;
    const uint8_t *f = t + n - 40;
    *w = rd32(f + 8), *h = rd32(f + 12), *mips = rd32(f + 28);
    return rd32(f + 24) == FMT_BC7 && *w && *h && *w <= MAX_SIDE && *h <= MAX_SIDE && *mips && *mips <= MAX_MIPS;
}

static nvn_texdesc desc_of(uint32_t w, uint32_t h, uint32_t mips) {
    nvn_texdesc t;
    memset(&t, 0, sizeof t);
    t.target = 1;
    t.format = FMT_BC7;
    t.width = w;
    t.height = h;
    t.depth = 1;
    t.levels = mips;
    return t;
}

// A tile: the LAHD header, whose word 9 (0x24) is the texture section and the section's +0x1c the distance from it to
// the texture (the next 4 KB page), then the texture, which runs to the end of the file: its last 40 bytes are the
// LBIM footer (data size, alignment, width, height, depth, view, format, mips, version, 'LBIM'), inside the texture's
// last page.
uint8_t *minimap_tile_build(const uint8_t *t, size_t n, const uint8_t *const *mip, size_t *out_n, const char **why) {
    uint32_t w, h, mips;
    *why = "the game's tile isn't a BC7 picture file";
    if (!minimap_tile_info(t, n, &w, &h, &mips)) return NULL;
    uint32_t sec = rd32(t + 0x24);
    *why = "the game's tile has no texture section this can read";
    if (sec < 0x28 || (uint64_t)sec + 0x24 > n) return NULL;
    uint64_t base = (uint64_t)sec + rd32(t + sec + 0x1c);
    if (base % PAGE || base < PAGE || base >= n - PAGE) return NULL;
    nvn_texdesc d = desc_of(w, h, mips);
    nvn_texlayout L;
    nvn_tex_layout(&d, &L);
    *why = "the texture doesn't fit the game's tile";
    if (base + L.size > n - 40) return NULL;
    *why = "out of memory";
    uint8_t *o = malloc(n);
    if (!o) return NULL;
    memcpy(o, t, (size_t)base);
    memset(o + base, 0, (size_t)(n - 40 - base));
    memcpy(o + n - 40, t + n - 40, 40);
    for (uint32_t m = 0; m < mips; m++) {
        uint32_t mw = w >> m ? w >> m : 1;
        if (nvn_swizzle(&d, m, 0, mip[m], (size_t)((mw + 3) / 4) * 16, o + base)) {
            *why = "the texture can't be laid out";
            free(o);
            return NULL;
        }
    }
    *out_n = n;
    *why = NULL;
    return o;
}

int minimap_tile_file_cell(const char *name, uint32_t *col, uint32_t *row) {
    size_t n = strlen(name);
    if (n < 4 || (name[n - 4] != '.' || tolower((unsigned char)name[n - 3]) != 'd' ||
                  tolower((unsigned char)name[n - 2]) != 'd' || tolower((unsigned char)name[n - 1]) != 's'))
        return 0;
    uint32_t v[2] = {0, 0};
    size_t i = 0;
    for (int k = 0; k < 2; k++) {
        size_t start = i;
        while (i < n - 4 && name[i] >= '0' && name[i] <= '9' && i - start < 3)
            v[k] = v[k] * 10 + (uint32_t)(name[i++] - '0');
        if (i == start || (k == 0 && (i >= n - 4 || name[i++] != '_'))) return -1;
    }
    if (i != n - 4 || v[0] >= MINIMAP_COLS || v[1] >= MINIMAP_ROWS) return -1;
    *col = v[0], *row = v[1];
    return 1;
}

int minimap_tile_name_cell(const char *d, size_t n, uint32_t *col, uint32_t *row) {
    if (n < 4 || n > 5) return 0;
    uint32_t v[5];
    for (size_t i = 0; i < n; i++) {
        if (d[i] < '0' || d[i] > '9') return 0;
        v[i] = (uint32_t)(d[i] - '0');
    }
    if (n == 5 && !v[0]) return 0;   // "%02d" writes a column below 100 in two digits
    *row = v[n - 2] * 10 + v[n - 1];
    *col = n == 5 ? v[0] * 100 + v[1] * 10 + v[2] : v[0] * 10 + v[1];
    return 1;
}

#ifndef MINIMAP_TILES_CORE_ONLY
#include "cfg.h"
#include "host.h"
#include "platform/platform.h"
#include "rom_archive.h"
#include "romfs_mods.h"

#define MAX_TILES 8192
#define DDS_HEAD 128u   // "DDS " and the header
#define DX10_HEAD 20u   // the DX10 header after it
#define MIPS_BYTES 87408u   // 256 x 256 BC7 down to 1 x 1: 65536 + 16384 + ... + 16
#define CELLS (MINIMAP_COLS * MINIMAP_ROWS)

typedef struct {
    uint16_t col, row;
    int8_t state;   // 0 not built yet, 1 built (its file under the profile), -1 can't be built
    int16_t mod;    // which of the plan's mods ships it (the top one is 0)
    char file[1100];   // the mod's DDS
} Tile;

// One grid this serves, each on its own: the field minimap's and the map screen's. Under its lock: the plan for the
// mods of generation gen, the grown grid, the game tile the pictures are built on. Each grid has a lock of its own, so
// the map screen's plan or tile builds never hold up the minimap's lookups, nor the other way round.
typedef struct {
    PlatMutex lock;
    const char *name;     // MNU_MapInfo level_name: ui/seg/<name>.seg and ui/image/<name>_<col><row>.wilay
    const char *folder;   // a mod's tiles: <mod>/<folder>/<col>_<row>.dds
    const char *what;     // the grid in the log
    char seg_key[32], tile_key[32];   // ui/seg/<name>.seg, ui/image/<name>_ (minimap_tiles_init)
    size_t tile_key_n;
    int ready;
    uint32_t gen;
    Tile *tiles;
    int n, cap;
    uint16_t *at;    // per cell (col + row * MINIMAP_COLS): 1 + the index of its tile in this plan, 0 none
    int seg_state;   // 1 served (seg_name under dir), -1 nothing to serve
    char seg_name[32];
    uint8_t *tmpl;
    size_t tmpl_n;
    int tmpl_tried;
    uint8_t *game_cell;   // the game's grid's first layer per cell (1 = the game has that tile); with the template
    // Every cell a grid served this run flagged where the game has no tile. The game keeps the grid it read until it
    // reads it again (a field load), so after the mods change it can still ask for such a cell; its file then is the
    // tile of the plan when it has one, a mod's own whole copy, or else the blank tile (the template with every block
    // zero, which BC7 decodes as transparent), so a flagged cell always has a file.
    uint8_t *flagged;
    int blank;   // the blank tile is written (<name>_blank.wilay under dir)
    uint64_t build_ns_max;
    uint64_t plan_ns;               // the last plan's time, counted in the grid's log line (make_seg)
    char ids[ROMFS_MODS_MAX][65];   // the enabled mods, read by plan: per grid, since each plan runs under its own lock
} Grid;

static Grid grids[] = {
    {.lock = PLAT_MUTEX_INIT, .name = "minimap01", .folder = "minimap", .what = "minimap"},   // MNU_MapInfo row 4
    {.lock = PLAT_MUTEX_INIT, .name = "map01", .folder = "mapscreen", .what = "map screen"},  // row 1: Y
};
#define NGRIDS ((int)(sizeof grids / sizeof grids[0]))

static int off;   // region_tables 0: nothing is served (read once a boot, minimap_tiles_init)
// <profile>/minimap-tiles, every grid's files, named after the grid; set by the run's first plan, which first clears
// the files the runs before left (under dir_lock: before either grid writes a file). Read-only once set: every grid
// plans, taking dir_lock, before it writes or names a file, and the profile is set at start-up (runtime/main.c), so
// the first plan sets it.
static PlatMutex dir_lock = PLAT_MUTEX_INIT;
static char dir[1100];
static int cleared;

static uint8_t *game_copy(const char *key, size_t *n) { return rom_archive_file(key, n); }

static int path_of(const char *name, char *out, size_t cap) {
    return snprintf(out, cap, "%s/%s", dir, name) < (int)cap;
}

// Written without a flush: every run builds its files before it serves them, so a torn one from a crash is never read.
// Each generation's files have their own names (gen in the name), so a file the game may still hold open is never
// written over.
static int write_file(const char *name, const uint8_t *d, size_t n) {
    char path[1100];
    if (!dir[0] || !path_of(name, path, sizeof path)) return 0;
    plat_file_mkdir_p(dir);
    return plat_file_write(path, d, n);
}

typedef struct { Grid *g; const char *dir, *id; int mod, skipped, clashed; } ListCtx;

// A mod's tile file, checked from its header and size (the game asks for a flagged cell's file, so a cell is planned
// only for a file this can build); why says what is wrong.
static int tile_header_ok(const char *path, const char **what) {
    PlatFile *f = plat_file_open(path);
    uint8_t h[DDS_HEAD + DX10_HEAD];
    PlatFileId id;
    int64_t got = f ? plat_file_pread(f, h, sizeof h, 0) : -1;
    int ok = f && got >= DDS_HEAD && plat_file_id(f, &id);
    if (f) plat_file_close(f);
    *what = "not a DDS file it can read";
    if (!ok) return 0;
    int r = minimap_tile_dds(h, (size_t)got, 256, 256, 0, NULL);
    if (!r && rd32(h + 28) < 9) r = -4;
    uint64_t head = DDS_HEAD + (memcmp(h + 84, "DX10", 4) ? 0 : DX10_HEAD);
    if (!r && id.size < head + MIPS_BYTES) r = -4;
    if (!r && id.size > head + 2 * MIPS_BYTES) r = -5;   // room for more than a tile's mips, never a big file read
    *what = r == -2 ? "not 256 x 256" : r == -3 ? "not BC7" : r == -4 ? "fewer than its 9 mips" :
            r == -5 ? "larger than a tile" : "not a DDS file it can read";
    return !r;
}

// A tile left out, with a log line for the first 8 of each kind a mod has (plan logs how many more).
static int leave(ListCtx *x, const char *name, const char *why, int clash) {
    if ((clash ? x->clashed++ : x->skipped++) < 8) rt_log("%s: %s: %s left out: %s", x->g->what, x->id, name, why);
    return 1;
}

static int add_tile(const char *name, void *vctx) {
    ListCtx *x = vctx;
    Grid *g = x->g;
    uint32_t c, r;
    int named = minimap_tile_file_cell(name, &c, &r);
    if (!named) return 1;   // not a .dds file
    if (named < 0) return leave(x, name, "not named <column>_<row>.dds (column below 1000, row below 100)", 0);
    if (g->at && g->at[c + r * MINIMAP_COLS]) {
        const Tile *o = &g->tiles[g->at[c + r * MINIMAP_COLS] - 1];
        if (o->mod != x->mod) return leave(x, name, "a higher mod has that tile", 1);
        char same[96];
        snprintf(same, sizeof same, "the same cell as %s", strrchr(o->file, '/') + 1);
        return leave(x, name, same, 0);
    }
    if (g->n >= MAX_TILES) return leave(x, name, "more than 8192 mod tiles", 0);
    // checked before anything is allocated: a mod whose files are all refused costs nothing
    char file[1100];
    if (snprintf(file, sizeof file, "%s/%s", x->dir, name) >= (int)sizeof file)
        return leave(x, name, "its path is too long", 0);
    const char *what;
    if (!tile_header_ok(file, &what)) return leave(x, name, what, 0);
    if (g->n == g->cap) {
        int cap = g->cap ? g->cap * 2 : 64;
        Tile *t = realloc(g->tiles, sizeof(Tile) * (size_t)cap);
        if (!t) return leave(x, name, "out of memory", 0);
        g->tiles = t, g->cap = cap;
    }
    if (!g->at && !(g->at = calloc(CELLS, sizeof *g->at))) return leave(x, name, "out of memory", 0);
    Tile *t = &g->tiles[g->n];
    memset(t, 0, sizeof *t);
    memcpy(t->file, file, sizeof file);
    t->col = (uint16_t)c, t->row = (uint16_t)r, t->mod = (int16_t)x->mod;
    g->at[c + r * MINIMAP_COLS] = (uint16_t)(++g->n);
    return 1;
}

// The files the runs before left (this run's are made anew before they are served).
static int clear_one(const char *name, void *ctx) {
    char path[1100];
    (void)ctx;
    if (path_of(name, path, sizeof path)) plat_file_delete(path);
    return 1;
}

static void plan(Grid *g, uint32_t gen) {
    g->plan_ns = 0;
    for (int i = 0; i < g->n; i++) g->at[g->tiles[i].col + g->tiles[i].row * MINIMAP_COLS] = 0;
    g->n = 0;
    __atomic_store_n(&g->seg_state, 0, __ATOMIC_RELAXED);   // also read without the lock (minimap_tiles_file)
    __atomic_store_n(&g->gen, gen, __ATOMIC_RELAXED);
    __atomic_store_n(&g->ready, 1, __ATOMIC_RELEASE);
    plat_mutex_lock(&dir_lock);
    const RtConfig *cfg = rt_config();
    if (!cleared && cfg && cfg->profile) {   // once a run, before either grid has written a file
        cleared = 1;
        if (snprintf(dir, sizeof dir, "%s/minimap-tiles", cfg->profile) < (int)sizeof dir) {
            plat_file_list(dir, ".wilay", clear_one, NULL);
            plat_file_list(dir, ".seg", clear_one, NULL);
        } else {
            dir[0] = 0;   // nothing is written (write_file), so nothing is served
        }
    }
    plat_mutex_unlock(&dir_lock);
    uint64_t t0 = plat_now_ns();   // the listing and checking of the mods' tiles, counted in the grid's log line
    const char *mods = romfs_mods_dir();
    if (!mods) return;
    char (*ids)[65] = g->ids;
    int nm = romfs_mods_enabled(ids, ROMFS_MODS_MAX);   // the top (winning) mod first
    for (int i = 0; i < nm; i++) {
        char mdir[1100];
        if (snprintf(mdir, sizeof mdir, "%s/%s/%s", mods, ids[i], g->folder) >= (int)sizeof mdir) {
            rt_log("%s: %s: the mod's path is too long; its tiles are left out", g->what, ids[i]);
            continue;
        }
        if (!plat_dir_exists(mdir)) continue;
        ListCtx x = {g, mdir, ids[i], i, 0, 0};
        int before = g->n;
        plat_file_list(mdir, "", add_tile, &x);   // every name: the case of ".dds" is checked here, on every system
        if (x.skipped > 8 || x.clashed > 8)
            rt_log("%s: %s: %d more tile(s) left out", g->what, ids[i],
                   (x.skipped > 8 ? x.skipped - 8 : 0) + (x.clashed > 8 ? x.clashed - 8 : 0));
        rt_log("%s: %s: %d tile(s)", g->what, ids[i], g->n - before);
    }
    g->plan_ns = plat_now_ns() - t0;
}

static void load_template(Grid *g, const uint8_t *gd, const MinimapSeg *gs);

// The blank tile, once a run, before the grid is served: the template with every block zero.
static int make_blank(Grid *g) {
    if (g->blank) return 1;
    uint8_t *zero = calloc(1, MIPS_BYTES);
    const uint8_t *mip[9];
    const char *why = "out of memory";
    uint8_t *o = NULL;
    size_t on = 0;
    if (zero) {
        for (uint32_t m = 0, at = 0; m < 9; m++) {
            uint32_t s = (256u >> m) / 4 ? (256u >> m) / 4 : 1;
            mip[m] = zero + at;
            at += s * s * 16;
        }
        o = minimap_tile_build(g->tmpl, g->tmpl_n, mip, &on, &why);
    }
    free(zero);
    char name[64];
    snprintf(name, sizeof name, "%s_blank.wilay", g->name);
    g->blank = o && write_file(name, o, on);
    if (!g->blank)
        rt_log("%s: the blank tile can't be made (%s); the mods' tiles are left out", g->what,
               o ? "can't be written under the profile" : why);
    free(o);
    return g->blank;
}

// The grown grid, on the highest mod's own copy of the grid when one parses (a mod that drew the game's tiles anew),
// else the game's.
static void make_seg(Grid *g, const char *src) {
    __atomic_store_n(&g->seg_state, -1, __ATOMIC_RELAXED);
    if (!g->n) return;
    uint64_t t0 = plat_now_ns();
    size_t gn = 0;
    uint8_t *gd = game_copy(g->seg_key, &gn);
    MinimapSeg gs;
    if (gd && minimap_seg_parse(gd, gn, &gs)) {
        free(gd);
        gd = NULL;
    }
    // every flagged cell needs its picture: without a game tile to build them on, the game's grid stays
    if (!gd) {
        rt_log("%s: %s can't be read; the mods' tiles are left out", g->what, g->seg_key);
        return;
    }
    load_template(g, gd, &gs);
    if (!g->tmpl || !make_blank(g)) {
        if (!g->tmpl) rt_log("%s: no game tile to build the mods' tiles on; they are left out", g->what);
        free(gd);
        return;
    }
    uint8_t *d = NULL;
    size_t n = 0;
    MinimapSeg s;
    int from_mod = 0;
    if (*src) {
        uint64_t n64 = 0;
        d = plat_file_read(src, &n64);
        n = (size_t)n64;
        if (d && (minimap_seg_parse(d, n, &s) || s.cols > MINIMAP_COLS || s.rows > MINIMAP_ROWS)) {
            rt_log("%s: %s: a mod's copy isn't a grid this can grow (or is past %d columns or %d rows, where two "
                   "cells would share a name); the game's is used", g->what, g->seg_key, MINIMAP_COLS, MINIMAP_ROWS);
            free(d);
            d = NULL;
        }
        from_mod = d != NULL;
    }
    if (d) {
        free(gd);
    } else {
        d = gd, n = gn, s = gs;
    }
    uint32_t cols = 0, rows = 0;
    uint32_t *cr = malloc(sizeof(uint32_t) * 2 * (size_t)g->n);
    if (!cr || (!g->flagged && !(g->flagged = calloc(CELLS, 1)))) {
        rt_log("%s: out of memory; the mods' tiles are left out", g->what);
        free(cr);
        free(d);
        return;
    }
    for (int i = 0; i < g->n; i++) {
        cr[2 * i] = g->tiles[i].col, cr[2 * i + 1] = g->tiles[i].row;
        if (g->tiles[i].col + 1u > cols) cols = g->tiles[i].col + 1u;
        if (g->tiles[i].row + 1u > rows) rows = g->tiles[i].row + 1u;
    }
    size_t on = 0;
    uint8_t *o = minimap_seg_grow(d, n, cols, rows, cr, g->n, &on);
    free(cr);
    free(d);
    MinimapSeg os;
    char name[32];
    snprintf(name, sizeof name, "%s.g%u.seg", g->name, g->gen);
    if (!o || minimap_seg_parse(o, on, &os) || !write_file(name, o, on)) {
        rt_log("%s: the grid with the mods' tiles can't be made; the game's is used", g->what);
        free(o);
        return;
    }
    // the cells this grid flags where the game has no tile (a mod's own grid may flag cells it ships whole copies for)
    for (uint32_t r = 0; r < os.rows && r < MINIMAP_ROWS; r++)
        for (uint32_t c = 0; c < os.cols && c < MINIMAP_COLS; c++)
            if (o[os.layer[0] + SEG_HEAD + r * os.cols + c] &&
                !(c < gs.cols && r < gs.rows && g->game_cell[c + r * MINIMAP_COLS]))
                g->flagged[c + r * MINIMAP_COLS] = 1;
    free(o);
    snprintf(g->seg_name, sizeof g->seg_name, "%s", name);
    __atomic_store_n(&g->seg_state, 1, __ATOMIC_RELAXED);
    rt_log("%s: %d mod tile(s) on %s grid, %u x %u (%.2f ms, the mods' tiles listed and checked included)", g->what,
           g->n, from_mod ? "a mod's" : "the game's", cols > s.cols ? cols : s.cols, rows > s.rows ? rows : s.rows,
           (double)(plat_now_ns() - t0 + g->plan_ns) / 1e6);
}

// A game tile to build on: the first flagged cell of the game's grid gd; and which cells the game has. Tried once a
// run.
static void load_template(Grid *g, const uint8_t *gd, const MinimapSeg *gs) {
    if (g->tmpl_tried) return;
    g->tmpl_tried = 1;
    if (!(g->game_cell = calloc(CELLS, 1))) return;
    for (uint32_t i = 0; i < gs->cols * gs->rows; i++)
        if (gd[gs->layer[0] + SEG_HEAD + i] && i % gs->cols < MINIMAP_COLS && i / gs->cols < MINIMAP_ROWS)
            g->game_cell[i % gs->cols + i / gs->cols * MINIMAP_COLS] = 1;
    for (uint32_t i = 0; i < gs->cols * gs->rows && !g->tmpl; i++) {
        if (!gd[gs->layer[0] + SEG_HEAD + i]) continue;
        char key[64];
        snprintf(key, sizeof key, "%s%02u%02u.wilay", g->tile_key, i % gs->cols, i / gs->cols);
        uint32_t w = 0, h = 0, m = 0;
        g->tmpl = game_copy(key, &g->tmpl_n);
        if (g->tmpl && (!minimap_tile_info(g->tmpl, g->tmpl_n, &w, &h, &m) || w != 256 || h != 256 || m != 9)) {
            rt_log("%s: the game's %s isn't the tile this expects (%ux%u, %u mips)", g->what, key, w, h, m);
            free(g->tmpl);
            g->tmpl = NULL;
            break;
        }
    }
}

static void make_tile(Grid *g, Tile *t) {
    t->state = -1;
    if (!g->tmpl) return;   // make_seg loaded it before any cell was flagged
    uint64_t t0 = plat_now_ns();
    // its size first: a file changed since the plan is never read whole when it is larger than a tile
    PlatFile *pf = plat_file_open(t->file);
    PlatFileId id;
    uint8_t *f = NULL;
    size_t n = 0;
    if (pf && plat_file_id(pf, &id) && id.size <= DDS_HEAD + DX10_HEAD + 2 * MIPS_BYTES && (f = malloc(id.size + 1))) {
        int64_t got = plat_file_pread(pf, f, id.size, 0);
        n = got > 0 ? (size_t)got : 0;
    }
    if (pf) plat_file_close(pf);
    const uint8_t *mip[9];
    const char *why = "not a tile it can read";
    uint8_t *o = NULL;
    size_t on = 0;
    if (f && !minimap_tile_dds(f, n, 256, 256, 9, mip)) o = minimap_tile_build(g->tmpl, g->tmpl_n, mip, &on, &why);
    free(f);
    char name[64];
    snprintf(name, sizeof name, "%s_%02u%02u.g%u.wilay", g->name, t->col, t->row, g->gen);
    if (!o || !write_file(name, o, on)) {
        rt_log("%s: %s: %s; the %s tile is drawn there", g->what, t->file,
               o ? "can't be written under the profile" : why,
               g->game_cell && g->game_cell[t->col + t->row * MINIMAP_COLS] ? "game's own" : "blank");
        free(o);
        return;
    }
    free(o);
    t->state = 1;
    uint64_t ns = plat_now_ns() - t0;
    if (ns > g->build_ns_max) {
        g->build_ns_max = ns;
        rt_log("%s: tile %u_%u built in %.2f ms (the slowest yet)", g->what, t->col, t->row, (double)ns / 1e6);
    }
}

int minimap_tiles_file(const char *path, char *out, size_t cap) {
    if (!path || off) return 0;
    const char *p = strchr(path, ':');
    p = p ? p + 1 : path;
    while (*p == '/' || *p == '\\') p++;
    char key[64];
    size_t kn = strlen(p);
    if (kn >= sizeof key) return 0;
    for (size_t i = 0; i <= kn; i++) key[i] = p[i] == '\\' ? '/' : (char)tolower((unsigned char)p[i]);
    Grid *g = NULL;
    int seg = 0;
    uint32_t col = 0, row = 0;
    for (int i = 0; i < NGRIDS && !g; i++) {
        Grid *c = &grids[i];
        size_t tn = c->tile_key_n;
        if (!tn) continue;   // minimap_tiles_init not run
        if (!strcmp(key, c->seg_key)) g = c, seg = 1;
        else if (!strncmp(key, c->tile_key, tn) && kn >= tn + 4 + 6 && !strcmp(key + kn - 6, ".wilay") &&
                 minimap_tile_name_cell(key + tn, kn - 6 - tn, &col, &row))
            g = c;
    }
    if (!g) return 0;
    uint32_t gen = romfs_mods_generation();
    // a mod's own copy of the grid, looked up before the lock (the mods' file map has a lock of its own), and only
    // while this generation's grid isn't made yet
    char src[1100] = "";
    int settled = __atomic_load_n(&g->ready, __ATOMIC_ACQUIRE) && __atomic_load_n(&g->gen, __ATOMIC_RELAXED) == gen &&
                  __atomic_load_n(&g->seg_state, __ATOMIC_RELAXED);
    if (!settled && !romfs_mod_file(g->seg_key, src, sizeof src)) src[0] = 0;
    int ok = 0, blank = 0;
    char name[64] = "";
    plat_mutex_lock(&g->lock);
    // A caller that read an older generation before another planned a newer one keeps the newer plan: only a newer
    // generation plans again (the mods' list only moves forward).
    if (!g->ready || (int32_t)(gen - g->gen) > 0) plan(g, gen);
    if (!g->seg_state) make_seg(g, src);
    if (seg) {
        if (g->seg_state > 0) snprintf(name, sizeof name, "%s", g->seg_name);
    } else {
        uint32_t c = col + row * MINIMAP_COLS;
        Tile *t = g->seg_state > 0 && g->at && g->at[c] ? &g->tiles[g->at[c] - 1] : NULL;
        if (t && !t->state) make_tile(g, t);
        if (t && t->state > 0) snprintf(name, sizeof name, "%s_%02u%02u.g%u.wilay", g->name, t->col, t->row, g->gen);
        // a cell a served grid flagged with no tile of this plan for it: the blank, unless a mod has a whole copy (the
        // claim on the archive's lookups is asked only when none has; the open asks here first)
        else if (g->flagged && g->flagged[c] && g->blank)
            snprintf(name, sizeof name, "%s_blank.wilay", g->name), blank = 1;
    }
    if (*name) ok = !out || path_of(name, out, cap);
    plat_mutex_unlock(&g->lock);
    if (ok && out && blank && romfs_mod_file(path, NULL, 0)) ok = 0;
    return ok;
}

static int claims(const char *key) { return minimap_tiles_file(key, NULL, 0); }
void minimap_tiles_init(void) {
    for (int i = 0; i < NGRIDS; i++) {
        snprintf(grids[i].seg_key, sizeof grids[i].seg_key, "ui/seg/%s.seg", grids[i].name);
        snprintf(grids[i].tile_key, sizeof grids[i].tile_key, "ui/image/%s_", grids[i].name);
        grids[i].tile_key_n = strlen(grids[i].tile_key);
    }
    const char *v = cfg_get("XCX_REGION_TABLES");
    off = v && !strcmp(v, "0");   // region_tables (docs/regions.md, "Setting"): off, the game's own files alone
    if (!off) romfs_mods_claim_also(claims);
}
#endif
