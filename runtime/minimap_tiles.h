// Minimap and map screen pictures for mods (runtime/minimap_tiles.c, docs/regions.md "The minimap's picture"): the
// field minimap's and the field map screen's tile grids grown and the mods' tiles served, built from DDS files a mod
// ships outside its RomFS.
#pragma once
#include <stddef.h>
#include <stdint.h>

// The field minimap's grid (MNU_MapInfo row 4, "minimap01"): 256-pixel tiles of 2 m from the corner (-9984, -9984).
#define MINIMAP_TILE_M 512
#define MINIMAP_ORIGIN_M 9984
// A tile's name is "%02d%02d" of column and row: columns stay below MINIMAP_COLS and rows below MINIMAP_ROWS, so no two
// cells share a name.
#define MINIMAP_COLS 1000
#define MINIMAP_ROWS 100

// A .seg file: layers (minimap01 has two, the map screen's map01 four, the game's small grids one), each a 32-byte
// header (tile width, tile height, columns, rows, four words) and a flag byte per cell in rows, padded to 4 bytes. The
// first layer's flag says the cell has a picture; what the other layers mean isn't known (map01's three flag three
// cells each), so they are kept as the game has them. MINIMAP_SEG_LAYERS is map01's count: a grid of more isn't grown.
#define MINIMAP_SEG_LAYERS 4
typedef struct { uint32_t tw, th, cols, rows; int layers; size_t layer[MINIMAP_SEG_LAYERS]; } MinimapSeg;
int minimap_seg_parse(const uint8_t *d, size_t n, MinimapSeg *s);
// The grid made at least cols x rows (never smaller than the source's), each layer's flags at their own column and row,
// new cells 0, then the first layer's flag set for each of the n cells (cols_rows[2 * i], cols_rows[2 * i + 1]).
// malloc'd; NULL when src isn't a .seg file or a cell is outside the grown grid.
uint8_t *minimap_seg_grow(const uint8_t *src, size_t n, uint32_t cols, uint32_t rows, const uint32_t *cols_rows,
                          int ncells, size_t *out_n);

// A mod's tile: a BC7 DDS of the tile's size with its mips. 0 and the mips in mip[] (pointers into d), else
// -1 not a DDS file, -2 not the tile's size, -3 not BC7, -4 fewer mips than the tile has.
int minimap_tile_dds(const uint8_t *d, size_t n, uint32_t w, uint32_t h, uint32_t mips, const uint8_t **mip);
// The cell a mod's tile file names: "<col>_<row>.dds" (any case of ".dds"; decimal, at most 3 digits each, column below
// MINIMAP_COLS, row below MINIMAP_ROWS). 1 and the cell; 0 not a .dds file; -1 a .dds file of another name.
int minimap_tile_file_cell(const char *name, uint32_t *col, uint32_t *row);
// The tile's picture file (mip[] holds the game tile's mip count of pointers, 9 for the minimap's): the game tile tmpl
// (a .wilay: LAHD header, the texture, the LBIM footer) with its texture made of the mips (block-linear, as the game
// stores it). malloc'd, the size of tmpl; NULL when tmpl isn't a tile this can fill (why says what).
uint8_t *minimap_tile_build(const uint8_t *tmpl, size_t n, const uint8_t *const *mip, size_t *out_n, const char **why);
// The size and mip count a game tile has (0 when tmpl isn't one).
int minimap_tile_info(const uint8_t *tmpl, size_t n, uint32_t *w, uint32_t *h, uint32_t *mips);
// The cell a tile's name names: its digits (n of them, after "minimap01_"), "%02d%02d" of column and row; 0 when
// they aren't a name that format writes.
int minimap_tile_name_cell(const char *digits, size_t n, uint32_t *col, uint32_t *row);

#ifndef MINIMAP_TILES_CORE_ONLY
// The minimap or map screen file a RomFS path names when this serves it (the grown ui/seg/minimap01.seg or
// ui/seg/map01.seg, a mod's ui/image/minimap01_<col><row>.wilay or map01_<col><row>.wilay): 1 and the host file in out
// (may be NULL); 0 otherwise. Built on first ask.
int minimap_tiles_file(const char *path, char *out, size_t cap);
// Registers the claims on the archive's lookups (romfs_mods_claim_also); at boot.
void minimap_tiles_init(void);
#endif
