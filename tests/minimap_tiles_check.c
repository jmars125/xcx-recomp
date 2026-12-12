// runtime/minimap_tiles.c's core on files made here (no game data): a grid shaped as the game's (39 x 39, two layers,
// padding after an odd cell count) and a tile shaped as the game's (LAHD header, texture from the second 4 KB page to
// the LBIM footer in the file's last 40 bytes; 256 x 256 BC7, 9 mips). Checks that the grid grown to its own size is
// the same bytes, that a grown grid keeps every cell at its column and row in both layers and flags the mods' cells,
// that a cell outside is refused, the DDS checks, a mod's tile file names, that a built tile holds the DDS's blocks in
// every mip and the game tile's header and footer, and that the blank tile (every block zero) keeps them too. Grids of
// one layer, as the game's small ones (3 x 3 and 2 x 2), grown to their own size are the same bytes; a grid of four
// layers, as the map screen's (24 x 22), grown keeps each layer's flags; one of five layers is refused. With a path
// argument (the game's ui/seg/minimap01.seg, extracted by hand), it also grows that file to its own size and checks the
// bytes are the same. The block-linear copies are a small reference of this file's own (GOBs of 64 bytes x 8 rows,
// block heights from runtime/nvn_tex.c); the runtime's own tiler (tex_deswizzle.c) needs the Vulkan headers. Prints
// "ok" and exits 0.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "minimap_tiles.h"
#include "nvn_tex.h"

const char *cfg_get(const char *k) { (void)k; return NULL; }

static uint64_t gob_addr(uint32_t xb, uint32_t y, uint32_t wg, uint32_t bh) {
    uint32_t bhr = 8 * bh;
    return (uint64_t)(y / bhr) * wg * 512 * bh + (uint64_t)(xb / 64) * 512 * bh + ((y % bhr) / 8) * 512 +
           ((xb % 64) / 32) * 256 + ((y % 8) / 2) * 64 + ((xb % 32) / 16) * 32 + (y % 2) * 16 + (xb % 16);
}
static int copy(const nvn_texdesc *d, unsigned level, uint8_t *storage, uint8_t *lin, size_t pitch, int to_lin) {
    uint32_t mw = d->width >> level ? d->width >> level : 1, mh = d->height >> level ? d->height >> level : 1;
    uint32_t rb = (mw + 3) / 4 * 16, rows = (mh + 3) / 4, wg = (rb + 63) / 64;
    unsigned th, td;
    nvn_tex_level_tiles(d, level, &th, &td);
    uint8_t *base = storage + nvn_tex_level_offset(d, level);
    for (uint32_t y = 0; y < rows; y++)
        for (uint32_t x = 0; x < rb; x++) {
            uint8_t *t = base + gob_addr(x, y, wg, 1u << th);
            if (to_lin) lin[(size_t)y * pitch + x] = *t;
            else *t = lin[(size_t)y * pitch + x];
        }
    return 0;
}
static int deswizzle(const nvn_texdesc *d, unsigned level, const void *src, void *dst, size_t pitch) {
    return copy(d, level, (uint8_t *)src, dst, pitch, 1);
}
int nvn_swizzle(const nvn_texdesc *d, unsigned level, unsigned layer, const void *src, size_t pitch, void *dst) {
    (void)layer;
    return copy(d, level, dst, (uint8_t *)src, pitch, 0);
}

#define FAIL(...) do { printf(__VA_ARGS__); printf("\n"); return 1; } while (0)
static void wr32(uint8_t *p, uint32_t v) { memcpy(p, &v, 4); }
static uint32_t rd32(const uint8_t *p) { uint32_t v; memcpy(&v, p, 4); return v; }
static uint32_t seed = 12345;
static uint8_t rnd(void) { seed = seed * 1103515245u + 12345u; return (uint8_t)(seed >> 16); }

// A grid of cols x rows in layers layers, flags from rnd (1 in 3 set), words 4..7 of each header 0.
static uint8_t *make_seg(uint32_t cols, uint32_t rows, int layers, size_t *n) {
    size_t cells = (size_t)cols * rows, lay = (32 + cells + 3) & ~(size_t)3;
    uint8_t *d = calloc(1, layers * lay);
    for (int k = 0; k < layers; k++) {
        uint8_t *l = d + k * lay;
        wr32(l, 256), wr32(l + 4, 256), wr32(l + 8, cols), wr32(l + 12, rows);
        for (size_t i = 0; i < cells; i++) l[32 + i] = rnd() % 3 == 0;
    }
    *n = layers * lay;
    return d;
}

static int check_same(const uint8_t *d, size_t n, const char *what) {
    MinimapSeg s;
    if (minimap_seg_parse(d, n, &s)) FAIL("%s: not parsed", what);
    size_t on = 0;
    uint8_t *o = minimap_seg_grow(d, n, s.cols, s.rows, NULL, 0, &on);
    if (!o || on != n || memcmp(o, d, n)) FAIL("%s: grown to its own size, not the same bytes", what);
    free(o);
    return 0;
}

int main(int argc, char **argv) {
    // the grid
    size_t n;
    uint8_t *g = make_seg(39, 39, 2, &n);
    if (n != 3112) FAIL("made grid %zu bytes, not the game's 3112", n);
    if (check_same(g, n, "made grid")) return 1;
    uint32_t cells[] = {99, 12, 117, 38, 3, 40, 12, 30};   // two past the columns, one past the rows, one game cell
    size_t on = 0;
    uint8_t *o = minimap_seg_grow(g, n, 118, 41, cells, 4, &on);
    MinimapSeg a, b;
    if (!o || minimap_seg_parse(o, on, &b) || minimap_seg_parse(g, n, &a)) FAIL("grown grid not parsed");
    if (b.cols != 118 || b.rows != 41 || b.tw != 256 || b.th != 256) FAIL("grown grid %ux%u", b.cols, b.rows);
    if (b.layers != 2) FAIL("grown grid has %d layers", b.layers);
    for (int k = 0; k < 2; k++) {
        if (memcmp(o + b.layer[k] + 16, g + a.layer[k] + 16, 16)) FAIL("layer %d: header words 4..7 changed", k);
        for (uint32_t r = 0; r < b.rows; r++)
            for (uint32_t c = 0; c < b.cols; c++) {
                int was = r < 39 && c < 39 ? g[a.layer[k] + 32 + r * 39 + c] : 0, mod = 0;
                for (int i = 0; i < 4; i++) mod |= !k && cells[2 * i] == c && cells[2 * i + 1] == r;
                if (o[b.layer[k] + 32 + (size_t)r * b.cols + c] != (mod ? 1 : was))
                    FAIL("layer %d cell %u,%u: %u, wanted %u", k, c, r, o[b.layer[k] + 32 + (size_t)r * b.cols + c],
                         mod ? 1 : was);
            }
    }
    free(o);
    // never smaller than the source; a cell outside is refused
    if (!(o = minimap_seg_grow(g, n, 10, 10, NULL, 0, &on)) || on != n || memcmp(o, g, n)) FAIL("shrunk grid");
    free(o);
    uint32_t out[] = {50, 50};
    if (minimap_seg_grow(g, n, 50, 50, out, 1, &on)) FAIL("a cell outside the grid was taken");
    if (!minimap_seg_parse(g, n - 4, &a)) FAIL("a short grid parsed");
    // one layer, as the game's small grids (3 x 3: 41 bytes and padding)
    if (minimap_seg_parse(g, 44, &a) == 0) FAIL("a 39 x 39 layer cut short parsed");
    wr32(g + 8, 3), wr32(g + 12, 3);
    memset(g + 41, 0, 3);
    if (minimap_seg_parse(g, 44, &a) || a.layers != 1) FAIL("a one-layer grid not parsed");
    if (check_same(g, 44, "one-layer grid")) return 1;
    wr32(g + 8, 2), wr32(g + 12, 2);   // 2 x 2: 36 bytes
    memset(g + 36, 0, 8);
    if (minimap_seg_parse(g, 36, &a) || a.layers != 1 || a.cols != 2) FAIL("a 2 x 2 grid not parsed");
    if (check_same(g, 36, "2 x 2 grid")) return 1;
    free(g);
    // four layers, as the map screen's grid (24 x 22: 2240 bytes), grown past its columns and rows: every layer keeps
    // its flags, only the first gets the mods' cells; a fifth layer is past what a grid may have
    g = make_seg(24, 22, 4, &n);
    if (n != 2240) FAIL("made map grid %zu bytes, not the game's 2240", n);
    if (check_same(g, n, "map grid")) return 1;
    uint32_t mcells[] = {44, 7, 50, 29, 3, 25};
    if (!(o = minimap_seg_grow(g, n, 51, 30, mcells, 3, &on)) || minimap_seg_parse(o, on, &b) ||
        minimap_seg_parse(g, n, &a) || b.layers != 4 || b.cols != 51 || b.rows != 30)
        FAIL("grown map grid not parsed");
    for (int k = 0; k < 4; k++)
        for (uint32_t r = 0; r < 30; r++)
            for (uint32_t c = 0; c < 51; c++) {
                int want = c < 24 && r < 22 ? g[a.layer[k] + 32 + r * 24 + c] : 0;
                for (int i = 0; i < 3; i++) want |= !k && mcells[2 * i] == c && mcells[2 * i + 1] == r;
                if (o[b.layer[k] + 32 + (size_t)r * 51 + c] != want) FAIL("map layer %d cell %u,%u", k, c, r);
            }
    free(o);
    free(g);
    g = make_seg(24, 22, 5, &n);
    if (!minimap_seg_parse(g, n, &a)) FAIL("a five-layer grid parsed");
    free(g);

    // tile names: "%02d%02d" of column and row, rows below 100
    struct { const char *d; int ok; uint32_t c, r; } names[] = {
        {"0105", 1, 1, 5}, {"1005", 1, 10, 5}, {"10005", 1, 100, 5}, {"9912", 1, 99, 12}, {"99940", 1, 999, 40},
        {"99999", 1, 999, 99},
        {"01005", 0, 0, 0}, {"105", 0, 0, 0}, {"123456", 0, 0, 0}, {"12a4", 0, 0, 0}};
    for (size_t i = 0; i < sizeof names / sizeof *names; i++) {
        uint32_t c = 7, r = 7;
        int ok = minimap_tile_name_cell(names[i].d, strlen(names[i].d), &c, &r);
        if (ok != names[i].ok || (ok && (c != names[i].c || r != names[i].r)))
            FAIL("name %s: %d %u,%u", names[i].d, ok, c, r);
        if (ok) {
            char back[16];
            snprintf(back, sizeof back, "%02u%02u", c, r);
            if (strcmp(back, names[i].d)) FAIL("name %s reads as %s", names[i].d, back);
        }
    }

    // a mod's tile file names: "<col>_<row>.dds", column below 1000, row below 100
    struct { const char *f; int ok; uint32_t c, r; } files[] = {
        {"12_30.dds", 1, 12, 30}, {"999_99.DDS", 1, 999, 99}, {"0_0.Dds", 1, 0, 0}, {"012_03.dds", 1, 12, 3},
        {"12_30.png", 0, 0, 0}, {"dds", 0, 0, 0}, {"12_30.dds.txt", 0, 0, 0}, {"1000_3.dds", -1, 0, 0},
        {"3_100.dds", -1, 0, 0}, {"+12_3.dds", -1, 0, 0}, {"12_+3.dds", -1, 0, 0}, {"12_ 3.dds", -1, 0, 0},
        {"12-30.dds", -1, 0, 0}, {"12_30_old.dds", -1, 0, 0}, {"12_30.dds.dds", -1, 0, 0}, {"_3.dds", -1, 0, 0},
        {"12_.dds", -1, 0, 0}, {"4294967308_3.dds", -1, 0, 0}, {".dds", -1, 0, 0}};
    for (size_t i = 0; i < sizeof files / sizeof *files; i++) {
        uint32_t c = 7, r = 7;
        int ok = minimap_tile_file_cell(files[i].f, &c, &r);
        if (ok != files[i].ok || (ok > 0 && (c != files[i].c || r != files[i].r)))
            FAIL("file %s: %d %u,%u", files[i].f, ok, c, r);
    }

    // the DDS checks
    size_t dn = 148;
    for (uint32_t m = 0; m < 9; m++) {
        uint32_t s = 256 >> m;
        dn += (size_t)((s + 3) / 4) * ((s + 3) / 4) * 16;
    }
    uint8_t *dds = calloc(1, dn);
    memcpy(dds, "DDS ", 4);
    wr32(dds + 12, 256), wr32(dds + 16, 256), wr32(dds + 28, 9);
    memcpy(dds + 84, "DX10", 4);
    wr32(dds + 128, 98);
    for (size_t i = 148; i < dn; i++) dds[i] = rnd();
    const uint8_t *mip[9];
    if (minimap_tile_dds(dds, dn, 256, 256, 9, mip)) FAIL("good DDS refused");
    if (minimap_tile_dds(dds, dn, 128, 256, 9, mip) != -2) FAIL("wrong size taken");
    if (minimap_tile_dds(dds, dn - 16, 256, 256, 9, mip) != -4) FAIL("missing last mip taken");
    wr32(dds + 128, 71);
    if (minimap_tile_dds(dds, dn, 256, 256, 9, mip) != -3) FAIL("BC1 taken");
    wr32(dds + 128, 98);
    minimap_tile_dds(dds, dn, 256, 256, 9, mip);

    // the tile
    size_t tn = 0x17000;
    uint8_t *t = calloc(1, tn);
    memcpy(t, "LAHD", 4);
    for (size_t i = 4; i < 0x1e8; i++) t[i] = rnd();
    wr32(t + 0x24, 0x1e8);
    wr32(t + 0x1e8 + 0x1c, 0x1000 - 0x1e8);
    wr32(t + 0x1e8 + 0x20, 0x16000);
    for (size_t i = 0x1000; i < tn - 40; i++) t[i] = rnd();   // the game's texture: must all be replaced
    uint8_t *f = t + tn - 40;
    wr32(f, 0x16000), wr32(f + 4, 0x1000), wr32(f + 8, 256), wr32(f + 12, 256), wr32(f + 16, 1), wr32(f + 20, 4);
    wr32(f + 24, 77), wr32(f + 28, 9), wr32(f + 32, 10001);
    memcpy(t + tn - 4, "LBIM", 4);
    const char *why = NULL;
    size_t bn = 0;
    uint8_t *built = minimap_tile_build(t, tn, mip, &bn, &why);
    if (!built) FAIL("tile not built: %s", why ? why : "?");
    if (bn != tn || memcmp(built, t, 0x1000) || memcmp(built + tn - 40, t + tn - 40, 40))
        FAIL("tile header or footer changed");
    nvn_texdesc d;
    memset(&d, 0, sizeof d);
    d.target = 1, d.format = 77, d.width = 256, d.height = 256, d.depth = 1, d.levels = 9;
    nvn_texlayout L;
    nvn_tex_layout(&d, &L);
    for (uint32_t i = (uint32_t)L.size; i < tn - 40 - 0x1000; i++)
        if (built[0x1000 + i]) FAIL("texture tail byte %u not cleared", i);
    uint8_t lin[256 / 4 * 16 * 256 / 4];
    for (uint32_t m = 0; m < 9; m++) {
        uint32_t s = 256 >> m, rb = (s + 3) / 4 * 16, rows = (s + 3) / 4;
        deswizzle(&d, m, built + 0x1000, lin, rb);
        if (memcmp(lin, mip[m], (size_t)rb * rows)) FAIL("mip %u: the tile's blocks aren't the DDS's", m);
    }
    free(built);
    // the blank tile: every block zero (BC7 decodes a zero block as transparent)
    uint8_t *zero = calloc(1, dn);
    const uint8_t *zmip[9];
    for (uint32_t m = 0; m < 9; m++) zmip[m] = zero + (mip[m] - dds);
    if (!(built = minimap_tile_build(t, tn, zmip, &bn, &why))) FAIL("blank tile not built: %s", why ? why : "?");
    for (size_t i = 0x1000; i < tn - 40; i++)
        if (built[i]) FAIL("blank tile byte %zx not zero", i);
    free(built);
    free(zero);
    wr32(f + 24, 71);
    if (minimap_tile_build(t, tn, mip, &bn, &why)) FAIL("a BC1 game tile was filled");
    free(t);
    free(dds);

    // the game's own grid, when given
    if (argc > 1) {
        FILE *fp = fopen(argv[1], "rb");
        if (!fp) FAIL("can't open %s", argv[1]);
        fseek(fp, 0, SEEK_END);
        size_t gn = (size_t)ftell(fp);
        fseek(fp, 0, SEEK_SET);
        uint8_t *gd = malloc(gn);
        if (fread(gd, 1, gn, fp) != gn) FAIL("can't read %s", argv[1]);
        fclose(fp);
        if (check_same(gd, gn, argv[1])) return 1;
        printf("game grid: %u x %u, same bytes\n", rd32(gd + 8), rd32(gd + 12));
        free(gd);
    }
    printf("ok\n");
    return 0;
}
